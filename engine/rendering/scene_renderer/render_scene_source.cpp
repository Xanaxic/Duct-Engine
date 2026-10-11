#include "engine/rendering/scene_renderer/render_scene_source.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/core/math/geometry.h"
#include "engine/ecs/scheduler.h"
#include "engine/ecs/system.h"
#include "engine/ecs/world.h"
#include "engine/rendering/scene_renderer/culling_system.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/rendering/scene_renderer/render_environment_system.h"
#include "engine/rendering/scene_renderer/render_lighting_system.h"
#include "engine/rendering/scene_renderer/scene_renderer.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/scene_visibility.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"

#include <algorithm>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::scene_renderer {

namespace {

[[nodiscard]] auto ToRenderViewData(const scene::CameraView& view) noexcept -> RenderViewData {
    RenderViewData viewData;
    viewData.hasActiveCamera = view.hasActiveCamera;
    viewData.viewMatrix = view.viewMatrix;
    viewData.projectionMatrix = view.projectionMatrix;
    viewData.viewProjectionMatrix = view.viewProjectionMatrix;
    viewData.cameraPosition = view.cameraPosition;
    return viewData;
}

[[nodiscard]] auto AspectFromExtent(const render::Extent2D& extent) noexcept -> float {
    return static_cast<float>(extent.width) / static_cast<float>(extent.height);
}

} // namespace

struct RenderSceneSource::Impl {
    ecs::World* world = nullptr;
    scene::World* sceneWorld = nullptr;
    scene::ComputeWorldTransforms* computeWorldTransforms = nullptr;
    ecs::System* cameraSystem = nullptr;
    jobs::JobSystem* jobSystem = nullptr;
    io::VFS* vfs = nullptr;
    resource::AssetRegistry* assetRegistry = nullptr;
    resource::Registry* resourceRegistry = nullptr;
    RenderSceneCameraMode cameraMode = RenderSceneCameraMode::EcsWorldCamera;

    std::unique_ptr<ecs::Scheduler> scheduler;
    std::unique_ptr<RenderLightingSystem> renderLightingSystem;
    std::unique_ptr<RenderEnvironmentSystem> renderEnvironmentSystem;
    std::unique_ptr<CullingSystem> cullingSystem;
    std::unique_ptr<SceneRenderer> sceneRenderer;

    struct EnvironmentLease {
        resource::Registry& registry;
        core::AssetId assetId;
        resource::Handle<resource::EnvironmentResource> handle;

        EnvironmentLease(resource::Registry& owner, core::AssetId id,
                         resource::Handle<resource::EnvironmentResource> resource)
            : registry(owner), assetId(id), handle(resource) {}
        EnvironmentLease(const EnvironmentLease&) = delete;
        auto operator=(const EnvironmentLease&) -> EnvironmentLease& = delete;
        ~EnvironmentLease() {
            if (registry.IsValid(handle)) {
                auto released = registry.Unload(handle);
                if (released.IsErr()) {
                    DUCT_LOG_ERROR(log::Category{"RenderSceneSource"},
                                   "Fallback environment release failed: %s",
                                   std::string(released.GetError().Message()).c_str());
                }
            }
        }
    };

    std::unordered_map<std::string, std::unique_ptr<EnvironmentLease>> fallbackLeases;
    std::vector<RenderSceneFrame> publishedFrames;
    struct ViewStorage {
        std::vector<RenderSceneCandidate> candidates;
        RenderItemBatch items;
    };
    std::unordered_map<std::string, ViewStorage> viewStorage;
    std::vector<CullingCandidate> cullingScratch;
    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> hiddenSceneIdScratch;

    [[nodiscard]] auto LoadEnvironmentAsset(core::AssetId assetId, std::string_view label,
                                            const EnvironmentLease* fallbackLease,
                                            std::unique_ptr<EnvironmentLease>& pendingLease)
        -> Result<resource::Handle<resource::EnvironmentResource>> {
        auto typeResult = assetRegistry->GetRegisteredTypeHash(assetId);
        if (typeResult.IsErr()) {
            return duct::PropagateError(std::move(typeResult).TakeError(),
                                        std::string(label) + " asset is not registered");
        }
        if (typeResult.Unwrap() != resource::Traits<resource::EnvironmentResource>::GetTypeHash()) {
            return Result<resource::Handle<resource::EnvironmentResource>>::Err(
                ErrorCode::ResourceTypeMismatch,
                std::string(label) + " asset is registered with the wrong type",
                duct::ErrorSubsystem::Rendering);
        }
        auto pathResult = assetRegistry->GetPath(assetId);
        if (pathResult.IsErr()) {
            return duct::PropagateError(std::move(pathResult).TakeError(),
                                        std::string(label) + " asset path lookup failed");
        }
        if (fallbackLease && fallbackLease->assetId == assetId &&
            resourceRegistry->IsValid(fallbackLease->handle)) {
            return Result<resource::Handle<resource::EnvironmentResource>>::Ok(
                fallbackLease->handle);
        }
        auto loadResult =
            resourceRegistry->Load<resource::EnvironmentResource>(pathResult.Unwrap());
        if (loadResult.IsErr()) {
            return duct::PropagateError(std::move(loadResult).TakeError(),
                                        std::string(label) + " resource load failed");
        }
        const auto handle = std::move(loadResult).Unwrap();
        pendingLease = std::make_unique<EnvironmentLease>(*resourceRegistry, assetId, handle);
        return Result<resource::Handle<resource::EnvironmentResource>>::Ok(handle);
    }

    auto CollectCandidates(std::vector<RenderSceneCandidate>& candidates, bool resolveBounds,
                           const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>&
                               hiddenSceneEntityIds) -> Result<void> {
        Result<void> gatherError = Result<void>::Ok();
        world->ForEachEntityWith<scene::MeshRenderer, scene::LocalToWorld>(
            [&](ecs::EntityHandle entity, const scene::MeshRenderer& meshRenderer,
                const scene::LocalToWorld& ltw) {
                if (gatherError.IsErr()) {
                    return;
                }
                RenderSceneCandidate candidate;
                const auto* sceneId = world->TryGetComponent<scene::SceneId>(entity);
                candidate.sourceSceneEntity =
                    sceneId != nullptr ? sceneId->value : core::SceneEntityId{};
                candidate.sourceRuntimeEntity = entity;
                candidate.worldFromLocal = ltw.matrix;
                candidate.meshRef = meshRenderer.meshRef;
                candidate.authoringVisible = scene::IsMeshVisible(
                    meshRenderer, candidate.sourceSceneEntity, &hiddenSceneEntityIds);
                if (!candidate.authoringVisible || !resolveBounds ||
                    meshRenderer.meshRef.IsNull()) {
                    candidates.push_back(std::move(candidate));
                    return;
                }
                auto meshResolve = FindLoadedResourceRef<resource::MeshResource>(
                    meshRenderer.meshRef, *assetRegistry, *resourceRegistry);
                if (meshResolve.IsErr()) {
                    if (IsOptionalResourceMissing(meshResolve.GetError().Code())) {
                        candidates.push_back(std::move(candidate));
                        return;
                    }
                    gatherError = Result<void>::Err(std::move(meshResolve).TakeError());
                    return;
                }
                auto meshGet = resourceRegistry->Get<resource::MeshResource>(meshResolve.Unwrap());
                if (meshGet.IsErr()) {
                    if (IsOptionalResourceMissing(meshGet.GetError().Code())) {
                        candidates.push_back(std::move(candidate));
                        return;
                    }
                    gatherError = Result<void>::Err(std::move(meshGet).TakeError());
                    return;
                }
                candidate.worldBounds =
                    math::TransformAABB(ltw.matrix, meshGet.Unwrap().get().GetBoundingBox());
                candidate.hasWorldBounds = true;
                candidates.push_back(std::move(candidate));
            });
        return gatherError;
    }

    auto ResolveEnvironment(const std::optional<RenderSceneEnvironmentFallback>& fallback,
                            const EnvironmentLease* fallbackLease,
                            std::unique_ptr<EnvironmentLease>& pendingLease)
        -> Result<RenderSceneEnvironmentState> {
        auto environmentDataResult = world->GetSingleton<RenderEnvironmentData>();
        if (environmentDataResult.IsErr()) {
            return Result<RenderSceneEnvironmentState>::Err(
                std::move(environmentDataResult).TakeError().Code(),
                "RenderSceneSource missing RenderEnvironmentData", duct::ErrorSubsystem::Rendering);
        }
        RenderSceneEnvironmentState state;
        state.scene = environmentDataResult.Unwrap().get();
        state.resolvedStatus = state.scene.status;

        if (state.scene.status == RenderEnvironmentStatus::MultipleActiveEnvironments) {
            return Result<RenderSceneEnvironmentState>::Err(
                ErrorCode::InvalidData,
                "RenderSceneSource has multiple active EnvironmentComponent instances",
                duct::ErrorSubsystem::Rendering);
        }
        if (state.scene.status == RenderEnvironmentStatus::NullEnvironmentRef) {
            return Result<RenderSceneEnvironmentState>::Err(
                ErrorCode::InvalidData,
                "RenderSceneSource has an active EnvironmentComponent with a null environment "
                "reference",
                duct::ErrorSubsystem::Rendering);
        }
        if (state.scene.hasEnvironment && state.scene.status == RenderEnvironmentStatus::Valid) {
            auto handleResult = FindLoadedResourceRef<resource::EnvironmentResource>(
                state.scene.environment, *assetRegistry, *resourceRegistry);
            if (handleResult.IsErr()) {
                return duct::PropagateError(std::move(handleResult).TakeError(),
                                            "RenderSceneSource environment resolve failed");
            }
            state.resolvedEnvironment = state.scene.environment;
            state.resolvedHandle = std::move(handleResult).Unwrap();
            state.drawSkybox = true;
            return Result<RenderSceneEnvironmentState>::Ok(std::move(state));
        }
        if (state.scene.status != RenderEnvironmentStatus::NoEnvironment) {
            return Result<RenderSceneEnvironmentState>::Err(
                ErrorCode::InvalidData,
                "RenderSceneSource environment state is inconsistent with the environment status",
                duct::ErrorSubsystem::Rendering);
        }

        if (fallback.has_value()) {
            if (fallback->environmentAssetId.IsNull()) {
                return Result<RenderSceneEnvironmentState>::Err(
                    ErrorCode::InvalidData,
                    "RenderSceneSource environment fallback requires a non-null environment asset "
                    "id",
                    duct::ErrorSubsystem::Rendering);
            }
            auto handleResult = LoadEnvironmentAsset(fallback->environmentAssetId,
                                                     "RenderSceneSource fallback "
                                                     "environment",
                                                     fallbackLease, pendingLease);
            if (handleResult.IsErr()) {
                return Result<RenderSceneEnvironmentState>::Err(
                    std::move(handleResult).TakeError());
            }
            state.resolvedEnvironment.assetId = fallback->environmentAssetId;
            state.resolvedHandle = std::move(handleResult).Unwrap();
            state.resolvedStatus = RenderEnvironmentStatus::Valid;
            state.drawSkybox = fallback->drawSkybox;
            state.usedFallback = true;
            return Result<RenderSceneEnvironmentState>::Ok(std::move(state));
        }

        return Result<RenderSceneEnvironmentState>::Ok(std::move(state));
    }
};

auto RenderSceneSource::Create(const RenderSceneSourceDesc& desc)
    -> Result<std::unique_ptr<RenderSceneSource>> {
    if (desc.world == nullptr || desc.sceneWorld == nullptr ||
        desc.computeWorldTransforms == nullptr) {
        return Result<std::unique_ptr<RenderSceneSource>>::Err(
            ErrorCode::InvalidData,
            "RenderSceneSource requires World, SceneWorld, and "
            "ComputeWorldTransforms",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.jobSystem == nullptr || desc.assetRegistry == nullptr ||
        desc.resourceRegistry == nullptr) {
        return Result<std::unique_ptr<RenderSceneSource>>::Err(
            ErrorCode::InvalidData,
            "RenderSceneSource requires JobSystem, AssetRegistry, and ResourceRegistry",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.cameraMode == RenderSceneCameraMode::EcsWorldCamera && desc.cameraSystem == nullptr) {
        return Result<std::unique_ptr<RenderSceneSource>>::Err(
            ErrorCode::InvalidData, "RenderSceneSource ECS camera mode requires CameraSystem",
            duct::ErrorSubsystem::Rendering);
    }

    auto impl = std::make_unique<Impl>();
    impl->world = desc.world;
    impl->sceneWorld = desc.sceneWorld;
    impl->computeWorldTransforms = desc.computeWorldTransforms;
    impl->cameraSystem = desc.cameraSystem;
    impl->jobSystem = desc.jobSystem;
    impl->vfs = desc.vfs;
    impl->assetRegistry = desc.assetRegistry;
    impl->resourceRegistry = desc.resourceRegistry;
    impl->cameraMode = desc.cameraMode;

    impl->renderLightingSystem = std::make_unique<RenderLightingSystem>(*impl->world);
    impl->renderEnvironmentSystem = std::make_unique<RenderEnvironmentSystem>(*impl->world);
    impl->cullingSystem = std::make_unique<CullingSystem>(*impl->jobSystem);
    impl->sceneRenderer = std::make_unique<SceneRenderer>(*impl->world, *impl->resourceRegistry,
                                                          *impl->assetRegistry);

    impl->scheduler = std::make_unique<ecs::Scheduler>(*impl->world);
    impl->scheduler->RegisterSystem(ecs::Stage::PostUpdate, *impl->computeWorldTransforms);
    impl->scheduler->RegisterSystem(ecs::Stage::PreRender, *impl->renderLightingSystem);
    impl->scheduler->RegisterSystem(ecs::Stage::PreRender, *impl->renderEnvironmentSystem);
    if (auto buildResult = impl->scheduler->Build(); buildResult.IsErr()) {
        return Result<std::unique_ptr<RenderSceneSource>>::Err(std::move(buildResult).TakeError());
    }

    return Result<std::unique_ptr<RenderSceneSource>>::Ok(
        std::unique_ptr<RenderSceneSource>(new RenderSceneSource(std::move(impl))));
}

RenderSceneSource::RenderSceneSource(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl)) {}

RenderSceneSource::~RenderSceneSource() = default;

auto RenderSceneSource::CameraMode() const noexcept -> RenderSceneCameraMode {
    return impl_->cameraMode;
}

auto RenderSceneSource::Capture(const std::vector<RenderSceneCaptureRequest>& requests)
    -> Result<void> {
    if (requests.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderSceneSource requires at least one view",
                                 duct::ErrorSubsystem::Rendering);
    }
    std::unordered_set<std::string> outputIds;
    for (const auto& request : requests) {
        if (request.serial != requests.front().serial ||
            !outputIds.insert(request.outputId.value).second) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "RenderSceneSource requires unique outputs in one serial",
                                     duct::ErrorSubsystem::Rendering);
        }
        const bool ecsRequest = std::holds_alternative<EcsCameraRequest>(request.camera);
        const bool externalRequest = std::holds_alternative<ExternalCameraRequest>(request.camera);
        if (impl_->cameraMode == RenderSceneCameraMode::EcsWorldCamera && !ecsRequest) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "RenderSceneSource ECS camera mode requires an ECS camera request",
                duct::ErrorSubsystem::Rendering);
        }
        if (impl_->cameraMode == RenderSceneCameraMode::ExternalSceneCameraView &&
            !externalRequest) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "RenderSceneSource external camera mode requires an external camera request",
                duct::ErrorSubsystem::Rendering);
        }
        if (request.extent.width == 0 || request.extent.height == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "RenderSceneSource capture requires a non-zero render extent",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (!render::IsValid(request.outputId)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "RenderSceneSource capture requires a valid output id",
                                     duct::ErrorSubsystem::Rendering);
        }
    }
    InvalidateFrame();
    std::erase_if(impl_->viewStorage,
                  [&](const auto& view) { return !outputIds.contains(view.first); });
    DUCT_TRY(impl_->scheduler->Execute(), "RenderSceneSource scheduler execute failed");
    std::vector<RenderSceneFrame> frames;
    std::vector<std::unique_ptr<Impl::EnvironmentLease>> pendingLeases;
    for (const auto& request : requests) {
        const auto lease = impl_->fallbackLeases.find(request.outputId.value);
        const auto* fallbackLease =
            lease != impl_->fallbackLeases.end() ? lease->second.get() : nullptr;
        auto& hiddenSceneIds = impl_->hiddenSceneIdScratch;
        hiddenSceneIds.clear();
        hiddenSceneIds.insert(request.hiddenSceneEntityIds.begin(),
                              request.hiddenSceneEntityIds.end());

        if (impl_->cameraMode == RenderSceneCameraMode::EcsWorldCamera) {
            impl_->world->SetSingleton<scene::Viewport>(
                scene::Viewport{AspectFromExtent(request.extent)});
        }

        if (impl_->cameraMode == RenderSceneCameraMode::EcsWorldCamera) {
            impl_->cameraSystem->OnUpdate();
            DUCT_TRY(impl_->cameraSystem->LastError(), "RenderSceneSource camera update failed");
        }
        RenderViewData viewData{};
        if (impl_->cameraMode == RenderSceneCameraMode::ExternalSceneCameraView) {
            viewData = ToRenderViewData(std::get<ExternalCameraRequest>(request.camera).view);
        } else {
            auto sceneViewResult = impl_->world->GetSingleton<scene::CameraView>();
            if (sceneViewResult.IsOk()) {
                viewData = ToRenderViewData(sceneViewResult.Unwrap().get());
            }
        }

        auto& storage = impl_->viewStorage[request.outputId.value];
        auto candidates = std::move(storage.candidates);
        auto collect =
            impl_->CollectCandidates(candidates, viewData.hasActiveCamera, hiddenSceneIds);
        if (collect.IsErr()) {
            return collect;
        }

        auto& cullingCandidates = impl_->cullingScratch;
        cullingCandidates.clear();
        cullingCandidates.reserve(candidates.size());
        for (const auto& candidate : candidates) {
            if (candidate.hasWorldBounds) {
                cullingCandidates.push_back(CullingCandidate{
                    .entity = candidate.sourceRuntimeEntity,
                    .worldBounds = candidate.worldBounds,
                });
            }
        }
        DUCT_TRY_ASSIGN(auto visibility, impl_->cullingSystem->Run(viewData, cullingCandidates));

        impl_->sceneRenderer->RecycleRenderItemBatch(std::move(storage.items));
        auto extract = impl_->sceneRenderer->OnUpdate(viewData, visibility, &hiddenSceneIds);
        const auto extractionMetrics = impl_->sceneRenderer->GetFrameMetrics();
        storage.items = impl_->sceneRenderer->TakeRenderItemBatch();
        if (extract.IsErr()) {
            return extract;
        }

        std::unique_ptr<Impl::EnvironmentLease> pendingLease;
        auto environment =
            impl_->ResolveEnvironment(request.environmentFallback, fallbackLease, pendingLease);
        if (environment.IsErr()) {
            return Result<void>::Err(std::move(environment).TakeError());
        }

        auto lightingResult = impl_->world->GetSingleton<RenderLightingData>();
        if (lightingResult.IsErr()) {
            return Result<void>::Err(std::move(lightingResult).TakeError().Code(),
                                     "RenderSceneSource missing RenderLightingData",
                                     duct::ErrorSubsystem::Rendering);
        }

        RenderSceneFrame frame;
        frame.serial = request.serial;
        frame.scene.candidates = std::move(candidates);
        frame.scene.lighting = lightingResult.Unwrap().get();
        frame.scene.environment = std::move(environment).Unwrap();
        frame.scene.extraction = extractionMetrics;
        frame.view.camera = viewData;
        frame.view.outputId = request.outputId;
        frame.view.extent = request.extent;
        frame.view.frameKind = request.frameKind;
        frame.visibility.culling = std::move(visibility);
        frame.visibility.items = std::move(storage.items);
        pendingLeases.push_back(std::move(pendingLease));
        frames.push_back(std::move(frame));
    }
    for (std::size_t i = 0; i < frames.size(); ++i) {
        const auto& id = frames[i].view.outputId.value;
        if (pendingLeases[i]) {
            impl_->fallbackLeases[id] = std::move(pendingLeases[i]);
        } else if (!frames[i].scene.environment.usedFallback) {
            impl_->fallbackLeases.erase(id);
        }
    }
    std::erase_if(impl_->fallbackLeases,
                  [&](const auto& lease) { return !outputIds.contains(lease.first); });
    impl_->publishedFrames = std::move(frames);
    return Result<void>::Ok();
}

auto RenderSceneSource::ReadFrame(render::FrameSerial serial,
                                  const render::OutputId& outputId) const
    -> Result<std::reference_wrapper<const RenderSceneFrame>> {
    for (const auto& frame : impl_->publishedFrames) {
        if (frame.serial == serial && frame.view.outputId == outputId) {
            return Result<std::reference_wrapper<const RenderSceneFrame>>::Ok(std::cref(frame));
        }
    }
    return Result<std::reference_wrapper<const RenderSceneFrame>>::Err(
        impl_->publishedFrames.empty() ? ErrorCode::InvalidState : ErrorCode::InvalidData,
        "RenderSceneSource has no published frame for this serial/output",
        duct::ErrorSubsystem::Rendering);
}

void RenderSceneSource::InvalidateFrame() noexcept {
    for (auto& frame : impl_->publishedFrames) {
        auto& storage = impl_->viewStorage.find(frame.view.outputId.value)->second;
        storage.candidates = std::move(frame.scene.candidates);
        storage.candidates.clear();
        storage.items = std::move(frame.visibility.items);
        storage.items.Clear();
    }
    impl_->publishedFrames.clear();
}

} // namespace duct::scene_renderer
