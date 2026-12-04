#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/core/profiler/profiler.h"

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
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/scene_visibility.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "render_ocean_system.h"

#include <algorithm>
#include <map>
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
    viewData.cameraEntity = view.cameraEntity;
    return viewData;
}

[[nodiscard]] auto AspectFromExtent(const render::Extent2D& extent) noexcept -> float {
    return static_cast<float>(extent.width) / static_cast<float>(extent.height);
}

} // namespace

struct RenderSceneSource::Impl {
    struct Services {
        jobs::JobSystem* jobSystem = nullptr;
        io::VFS* vfs = nullptr;
        resource::AssetRegistry* assetRegistry = nullptr;
        resource::Registry* resourceRegistry = nullptr;
    };
    struct WorldState;

    Services services;
    std::map<render::WorldId, std::unique_ptr<WorldState>> worlds;
    render::WorldId mainWorldId{};
    std::uint64_t nextWorldId = 1;
    std::vector<RenderSceneFrame> publishedFrames;
};

struct RenderSceneSource::Impl::WorldState {
    explicit WorldState(const Services& shared) : services(shared) {}

    const Services& services;
    ecs::World* world = nullptr;
    scene::World* sceneWorld = nullptr;
    scene::ComputeWorldTransforms* computeWorldTransforms = nullptr;
    ecs::System* cameraSystem = nullptr;

    std::unique_ptr<ecs::Scheduler> scheduler;
    std::unique_ptr<RenderLightingSystem> renderLightingSystem;
    std::unique_ptr<RenderEnvironmentSystem> renderEnvironmentSystem;
    std::unique_ptr<RenderOceanSystem> renderOceanSystem;
    std::unique_ptr<CullingSystem> cullingSystem;
    std::unique_ptr<SceneRenderer> sceneRenderer;

    struct EnvironmentLease {
        resource::Registry& registry;
        std::string path;
        resource::Handle<resource::EnvironmentResource> handle;

        EnvironmentLease(resource::Registry& owner, std::string_view path,
                         resource::Handle<resource::EnvironmentResource> resource)
            : registry(owner), path(path), handle(resource) {}
        EnvironmentLease(const EnvironmentLease&) = delete;
        auto operator=(const EnvironmentLease&) -> EnvironmentLease& = delete;
        auto Release() -> Result<void> {
            if (registry.IsValid(handle)) {
                DUCT_TRY(registry.Unload(handle));
            }
            handle = {};
            return Result<void>::Ok();
        }
        ~EnvironmentLease() {
            auto released = Release();
            if (released.IsErr()) {
                DUCT_LOG_ERROR_OBJECT(log::Category{"RenderSceneSource"}, released.GetError());
            }
        }
    };

    std::unordered_map<std::string, std::unique_ptr<EnvironmentLease>> environmentLeases;
    struct ViewStorage {
        std::vector<RenderSceneCandidate> candidates;
        RenderItemBatch items;
    };
    std::unordered_map<std::string, ViewStorage> viewStorage;
    std::vector<CullingCandidate> cullingScratch;
    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> hiddenSceneIdScratch;

    [[nodiscard]] auto LoadEnvironmentAsset(core::AssetId assetId, std::string_view label,
                                            const EnvironmentLease* previousLease,
                                            std::unique_ptr<EnvironmentLease>& pendingLease)
        -> Result<resource::Handle<resource::EnvironmentResource>> {
        auto typeResult = services.assetRegistry->GetRegisteredTypeHash(assetId);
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
        auto pathResult = services.assetRegistry->GetPath(assetId);
        if (pathResult.IsErr()) {
            return duct::PropagateError(std::move(pathResult).TakeError(),
                                        std::string(label) + " asset path lookup failed");
        }
        if (previousLease && previousLease->path == pathResult.Unwrap() &&
            services.resourceRegistry->IsValid(previousLease->handle)) {
            return Result<resource::Handle<resource::EnvironmentResource>>::Ok(
                previousLease->handle);
        }
        auto loadResult =
            services.resourceRegistry->Load<resource::EnvironmentResource>(pathResult.Unwrap());
        if (loadResult.IsErr()) {
            return duct::PropagateError(std::move(loadResult).TakeError(),
                                        std::string(label) + " resource load failed");
        }
        const auto handle = std::move(loadResult).Unwrap();
        pendingLease = std::make_unique<EnvironmentLease>(*services.resourceRegistry,
                                                          pathResult.Unwrap(), handle);
        return Result<resource::Handle<resource::EnvironmentResource>>::Ok(handle);
    }

    auto CollectCandidates(std::vector<RenderSceneCandidate>& candidates, bool resolveBounds,
                           const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>&
                               hiddenSceneEntityIds) -> Result<void> {
        DUCT_PROFILE_SCOPE("Collect candidates", duct::profiler::Owner::Scene);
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
                auto meshResolve = FindLoadedSceneMesh(
                    meshRenderer.meshRef, *services.assetRegistry, *services.resourceRegistry,
                    sceneWorld->GetLightmaps() != nullptr);
                if (meshResolve.IsErr()) {
                    if (IsOptionalResourceMissing(meshResolve.GetError().Code())) {
                        candidates.push_back(std::move(candidate));
                        return;
                    }
                    gatherError = Result<void>::Err(std::move(meshResolve).TakeError());
                    return;
                }
                auto meshGet = services.resourceRegistry->Get<resource::MeshResource>(
                    meshResolve.Unwrap().handle);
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

    auto ResolveEnvironment(
        const render::OutputId& output,
        const std::optional<RenderSceneEnvironmentFallback>& fallback,
        bool allowIncompleteAuthoring,
        const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>& hiddenSceneIds,
        const EnvironmentLease* previousLease, std::unique_ptr<EnvironmentLease>& pendingLease)
        -> Result<RenderSceneEnvironmentState> {
        auto environmentDataResult = world->GetSingleton<RenderEnvironmentData>();
        if (environmentDataResult.IsErr()) {
            return Result<RenderSceneEnvironmentState>::Err(
                std::move(environmentDataResult).TakeError().Code(),
                "RenderSceneSource missing RenderEnvironmentData", duct::ErrorSubsystem::Rendering);
        }
        RenderSceneEnvironmentState state;
        state.scene = environmentDataResult.Unwrap().get();
        if (!state.scene.sourceEntity.IsNull() && hiddenSceneIds.contains(state.scene.sourceEntity))
            return Result<RenderSceneEnvironmentState>::Ok({});
        state.resolvedStatus = state.scene.status;

        // Authoring may leave the slot empty or have conflicting active components. Neither
        // case enables the preview fallback: it would silently light an explicitly authored scene.
        if (allowIncompleteAuthoring &&
            (state.scene.status == RenderEnvironmentStatus::NullEnvironmentRef ||
             state.scene.status == RenderEnvironmentStatus::MultipleActiveEnvironments)) {
            state.resolvedStatus = RenderEnvironmentStatus::NoEnvironment;
            return Result<RenderSceneEnvironmentState>::Ok(std::move(state));
        }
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
            state.drawSkybox = true;
            if (state.Source() == RenderEnvironmentSource::PhysicalParameters)
                return Result<RenderSceneEnvironmentState>::Ok(std::move(state));
            // Extraction already owns preview environment leases. In an editing view it also
            // acquires the authored HDRI, including after undo, redo and catalog rebinding.
            auto handleResult =
                allowIncompleteAuthoring
                    ? LoadEnvironmentAsset(state.scene.environment.assetId, "Authored HDRI",
                                           previousLease, pendingLease)
                    : FindLoadedResourceRef<resource::EnvironmentResource>(
                          state.scene.environment, *services.assetRegistry,
                          *services.resourceRegistry);
            if (handleResult.IsErr()) {
                return duct::PropagateError(std::move(handleResult).TakeError(),
                                            "RenderSceneSource environment resolve failed");
            }
            state.resolvedEnvironment = state.scene.environment;
            state.resolvedHandle = std::move(handleResult).Unwrap();
            return Result<RenderSceneEnvironmentState>::Ok(std::move(state));
        }
        if (state.scene.status != RenderEnvironmentStatus::NoEnvironment) {
            return Result<RenderSceneEnvironmentState>::Err(
                ErrorCode::InvalidData,
                "RenderSceneSource environment state is inconsistent with the environment status",
                duct::ErrorSubsystem::Rendering);
        }

        // Preview lighting bootstraps an empty editor scene, not one whose
        // authored Environment has explicitly been turned off.
        if (fallback.has_value() &&
            !(allowIncompleteAuthoring && state.scene.hasAuthoredEnvironment)) {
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
                                                     previousLease, pendingLease);
            if (handleResult.IsErr()) {
                return Result<RenderSceneEnvironmentState>::Err(
                    std::move(handleResult)
                        .TakeError()
                        .WithContext(
                            "Preview environment asset resolution: output=" + output.value +
                            " asset=" + core::FormatGuid(fallback->environmentAssetId)));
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
    if (desc.jobSystem == nullptr || desc.assetRegistry == nullptr ||
        desc.resourceRegistry == nullptr) {
        return Result<std::unique_ptr<RenderSceneSource>>::Err(
            ErrorCode::InvalidData,
            "RenderSceneSource requires JobSystem, AssetRegistry, and ResourceRegistry",
            duct::ErrorSubsystem::Rendering);
    }
    auto impl = std::make_unique<Impl>();
    impl->services = {.jobSystem = desc.jobSystem,
                      .vfs = desc.vfs,
                      .assetRegistry = desc.assetRegistry,
                      .resourceRegistry = desc.resourceRegistry};
    auto source = std::unique_ptr<RenderSceneSource>(new RenderSceneSource(std::move(impl)));
    DUCT_TRY_ASSIGN(source->impl_->mainWorldId, source->AttachWorld(desc.mainWorld));
    return Result<std::unique_ptr<RenderSceneSource>>::Ok(std::move(source));
}

RenderSceneSource::RenderSceneSource(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl)) {}

RenderSceneSource::~RenderSceneSource() = default;

auto RenderSceneSource::MainWorldId() const noexcept -> render::WorldId {
    return impl_->mainWorldId;
}

auto RenderSceneSource::HasWorld(render::WorldId id) const noexcept -> bool {
    return impl_->worlds.contains(id);
}

auto RenderSceneSource::AttachWorld(const RenderSceneWorldDesc& desc) -> Result<render::WorldId> {
    if (!desc.world || !desc.sceneWorld || !desc.computeWorldTransforms ||
        &desc.sceneWorld->GetWorld() != desc.world) {
        return Result<render::WorldId>::Err(ErrorCode::InvalidData,
                                            "RenderSceneSource requires coherent world services",
                                            ErrorSubsystem::Rendering);
    }
    auto state = std::make_unique<Impl::WorldState>(impl_->services);
    state->world = desc.world;
    state->sceneWorld = desc.sceneWorld;
    state->computeWorldTransforms = desc.computeWorldTransforms;
    state->cameraSystem = desc.cameraSystem;
    state->renderLightingSystem = std::make_unique<RenderLightingSystem>(*desc.world);
    state->renderEnvironmentSystem = std::make_unique<RenderEnvironmentSystem>(*desc.world);
    state->renderOceanSystem = std::make_unique<RenderOceanSystem>(*desc.world);
    state->cullingSystem = std::make_unique<CullingSystem>(*impl_->services.jobSystem);
    state->sceneRenderer = std::make_unique<SceneRenderer>(
        *desc.world, *impl_->services.resourceRegistry, *impl_->services.assetRegistry);
    state->scheduler = std::make_unique<ecs::Scheduler>(*desc.world);
    state->scheduler->RegisterSystem(ecs::Stage::PostUpdate, *state->computeWorldTransforms);
    state->scheduler->RegisterSystem(ecs::Stage::PreRender, *state->renderLightingSystem);
    state->scheduler->RegisterSystem(ecs::Stage::PreRender, *state->renderEnvironmentSystem);
    state->scheduler->RegisterSystem(ecs::Stage::PreRender, *state->renderOceanSystem);
    DUCT_TRY(state->scheduler->Build());
    const render::WorldId id{impl_->nextWorldId++};
    impl_->worlds.emplace(id, std::move(state));
    return Result<render::WorldId>::Ok(id);
}

auto RenderSceneSource::DetachWorld(render::WorldId id) -> Result<void> {
    const auto found = impl_->worlds.find(id);
    if (found == impl_->worlds.end()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Render world is not attached",
                                 ErrorSubsystem::Rendering);
    }
    InvalidateFrame();
    for (auto& [outputId, lease] : found->second->environmentLeases) {
        DUCT_TRY(lease->Release(), "Releasing detached world environment");
    }
    impl_->worlds.erase(found);
    return Result<void>::Ok();
}

auto RenderSceneSource::Capture(const std::vector<RenderSceneCaptureRequest>& requests)
    -> Result<void> {
    DUCT_PROFILE_SCOPE("Capture scene", duct::profiler::Owner::Scene);
    if (requests.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderSceneSource requires at least one view",
                                 duct::ErrorSubsystem::Rendering);
    }
    std::unordered_set<std::string> outputIds;
    std::map<render::WorldId, std::unordered_set<std::string>> worldOutputs;
    for (const auto& request : requests) {
        if (request.serial != requests.front().serial ||
            !outputIds.insert(request.outputId.value).second) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "RenderSceneSource requires unique outputs in one serial",
                                     duct::ErrorSubsystem::Rendering);
        }
        const auto world = impl_->worlds.find(request.worldId);
        if (world == impl_->worlds.end()) {
            return Result<void>::Err(ErrorCode::InvalidData, "Render world is not attached",
                                     ErrorSubsystem::Rendering);
        }
        if (std::holds_alternative<EcsCameraRequest>(request.camera) &&
            !world->second->cameraSystem) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "RenderSceneSource ECS camera request requires CameraSystem",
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
        worldOutputs[request.worldId].insert(request.outputId.value);
    }
    InvalidateFrame();
    for (auto& [id, state] : impl_->worlds) {
        const auto outputs = worldOutputs.find(id);
        std::erase_if(state->viewStorage, [&](const auto& view) {
            return outputs == worldOutputs.end() || !outputs->second.contains(view.first);
        });
        if (outputs != worldOutputs.end()) {
            DUCT_TRY(state->scheduler->Execute(), "RenderSceneSource scheduler execute failed");
        }
    }
    std::vector<RenderSceneFrame> frames;
    std::vector<std::unique_ptr<Impl::WorldState::EnvironmentLease>> pendingLeases;
    for (const auto& request : requests) {
        auto& world = *impl_->worlds.at(request.worldId);
        const auto lease = world.environmentLeases.find(request.outputId.value);
        const auto* previousLease =
            lease != world.environmentLeases.end() ? lease->second.get() : nullptr;
        auto& hiddenSceneIds = world.hiddenSceneIdScratch;
        hiddenSceneIds.clear();
        hiddenSceneIds.insert(request.hiddenSceneEntityIds.begin(),
                              request.hiddenSceneEntityIds.end());

        if (std::holds_alternative<EcsCameraRequest>(request.camera)) {
            world.world->SetSingleton<scene::Viewport>(
                scene::Viewport{AspectFromExtent(request.extent)});
            world.cameraSystem->OnUpdate();
            DUCT_TRY(world.cameraSystem->LastError(), "RenderSceneSource camera update failed");
        }
        RenderViewData viewData{};
        if (std::holds_alternative<ExternalCameraRequest>(request.camera)) {
            viewData = ToRenderViewData(std::get<ExternalCameraRequest>(request.camera).view);
        } else {
            auto sceneViewResult = world.world->GetSingleton<scene::CameraView>();
            if (sceneViewResult.IsOk()) {
                viewData = ToRenderViewData(sceneViewResult.Unwrap().get());
            }
        }

        auto& storage = world.viewStorage[request.outputId.value];
        auto candidates = std::move(storage.candidates);
        auto collect =
            world.CollectCandidates(candidates, viewData.hasActiveCamera, hiddenSceneIds);
        if (collect.IsErr()) {
            return collect;
        }

        auto& cullingCandidates = world.cullingScratch;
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
        DUCT_TRY_ASSIGN(auto visibility, world.cullingSystem->Run(viewData, cullingCandidates));

        auto lightingResult = world.world->GetSingleton<RenderLightingData>();
        if (lightingResult.IsErr()) {
            return Result<void>::Err(std::move(lightingResult).TakeError().Code(),
                                     "RenderSceneSource missing RenderLightingData",
                                     duct::ErrorSubsystem::Rendering);
        }

        world.sceneRenderer->RecycleRenderItemBatch(std::move(storage.items));
        const auto* lightmaps = world.sceneWorld->GetLightmaps();
        auto lighting = lightingResult.Unwrap().get();
        if (!lighting.directionalEntity.IsNull() &&
            hiddenSceneIds.contains(lighting.directionalEntity)) {
            lighting.directionalLightHidden = true;
            lighting.hasDirectionalLight = false;
            lighting.castsShadow = false;
        }
        DUCT_TRY_ASSIGN(const auto ocean, world.world->GetSingleton<RenderOceanData>());
        const auto& oceanData = ocean.get();
        const bool oceanVisible =
            oceanData.sourceEntity.IsNull() || !hiddenSceneIds.contains(oceanData.sourceEntity);
        std::optional<math::AABB> contact;
        if (oceanVisible && oceanData.hasOcean && oceanData.settings.foamEnabled &&
            oceanData.settings.contactFoamWidth > 0 && !request.captureReflectionRadiance)
            contact = OceanContactVolume(viewData.cameraPosition, oceanData.seaLevel);
        const bool wantDirectionalCasters = lighting.hasDirectionalLight && lighting.castsShadow;
        const bool wantLocalCasters = lighting.hasLocalShadowLights;
        auto extract = world.sceneRenderer->OnUpdate(viewData, visibility, &hiddenSceneIds,
                                                     wantDirectionalCasters || wantLocalCasters,
                                                     lightmaps, contact ? &*contact : nullptr);
        const auto extractionMetrics = world.sceneRenderer->GetFrameMetrics();
        storage.items = world.sceneRenderer->TakeRenderItemBatch();
        if (extract.IsErr()) {
            return extract;
        }

        std::unique_ptr<Impl::WorldState::EnvironmentLease> pendingLease;
        const bool allowIncompleteAuthoring =
            request.frameKind == render::FrameKind::SceneWithUiComposite &&
            !request.captureReflectionRadiance;
        auto environment = world.ResolveEnvironment(request.outputId, request.environmentFallback,
                                                    allowIncompleteAuthoring, hiddenSceneIds,
                                                    previousLease, pendingLease);
        if (environment.IsErr()) {
            return Result<void>::Err(std::move(environment).TakeError());
        }

        RenderSceneFrame frame;
        frame.serial = request.serial;
        frame.scene.candidates = std::move(candidates);
        frame.scene.lighting = lighting;
        frame.scene.environment = std::move(environment).Unwrap();
        if (oceanVisible)
            frame.scene.ocean = oceanData;
        const auto exposureIssue = frame.scene.environment.scene.exposureIssue;
        if (!request.captureReflectionRadiance &&
            exposureIssue != scene::ExposureFieldIssue::None) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     scene::ExposureIssueMessage(exposureIssue),
                                     ErrorSubsystem::Rendering);
        }
        if (lightmaps && std::ranges::any_of(storage.items.GetItems(), [](const auto& item) {
                return item.lightmap.has_value();
            })) {
            frame.scene.lightmapAtlas = lightmaps->atlas;
        }
        frame.scene.extraction = extractionMetrics;
        if (!request.captureReflectionRadiance &&
            (request.reflectionPreview ||
             world.world->HasEntitiesWith<const scene::ReflectionProbe>())) {
            // One extraction joins author geometry/validity, explicit references and the offered
            // immutable version. Broken explicit references still fail before a preview can replace
            // them.
            DUCT_TRY_ASSIGN(
                frame.scene.reflectionProbes,
                ExtractReflectionProbes(
                    *world.world, *impl_->services.assetRegistry, *impl_->services.resourceRegistry,
                    request.reflectionProbePreviews,
                    request.reflectionPreview
                        ? std::span<const RenderReflectionProbe>{*request.reflectionPreview}
                        : std::span<const RenderReflectionProbe>{}));
            frame.scene.reflectionPreview =
                request.reflectionPreview; // Retains the offered snapshot lease.
            if (!frame.scene.reflectionProbes.empty())
                frame.view.reflectionProbes = SelectViewReflectionProbes(
                    frame.scene.reflectionProbes, viewData.cameraPosition);
        }
        if (!request.captureReflectionRadiance) {
            if (request.irradiancePreview) {
                // The bake owner offers one complete set, never individual in-progress members.
                frame.scene.irradianceVolume = *request.irradiancePreview;
            } else {
                auto set = std::make_shared<IrradianceVolumeSet>();
                auto resolvedVolume = Result<void>::Ok();
                world.world->ForEachEntityWith<const scene::IrradianceVolume>(
                    [&](ecs::EntityHandle entity, const scene::IrradianceVolume& component) {
                        if (resolvedVolume.IsErr())
                            return;
                        const auto* transform =
                            world.world->TryGetComponent<scene::LocalToWorld>(entity);
                        auto grid = scene::ComputeIrradianceGrid(
                            component, transform ? *transform : scene::LocalToWorld{});
                        if (grid.IsErr()) {
                            (void)std::move(grid).TakeError();
                            return;
                        }
                        IrradianceVolumeSet::Region region{
                            *world.sceneWorld->GetSceneId(entity), grid.Unwrap(), {}};
                        if (!component.irradiance.IsNull()) {
                            auto handle = FindLoadedResourceRef(component.irradiance,
                                                                *impl_->services.assetRegistry,
                                                                *impl_->services.resourceRegistry);
                            if (handle.IsErr()) {
                                if (!IsOptionalResourceMissing(handle.GetError().Code()))
                                    resolvedVolume =
                                        PropagateError(std::move(handle).TakeError(),
                                                       "Irradiance volume asset resolve failed");
                            } else
                                region.source = handle.Unwrap();
                        }
                        set->regions.push_back(std::move(region));
                    });
                DUCT_TRY(std::move(resolvedVolume));
                std::ranges::sort(set->regions, [](const auto& a, const auto& b) {
                    return render_assets::IrradianceRegionPrecedes(a.grid, a.volumeId, b.grid,
                                                                   b.volumeId);
                });
                if (std::ranges::any_of(
                        set->regions, [](const auto& region) { return region.source.has_value(); }))
                    frame.scene.irradianceVolume =
                        std::shared_ptr<const IrradianceVolumeSet>{std::move(set)};
            }
        }

        frame.view.camera = viewData;
        frame.view.exposureContext = request.exposureContext;
        auto& exposureKey = frame.view.exposureContext.key;
        exposureKey.world = request.worldId;
        if (std::holds_alternative<EcsCameraRequest>(request.camera)) {
            exposureKey.camera = render::ExposureCameraKind::Ecs;
            exposureKey.ecsCamera = viewData.cameraEntity;
        }
        frame.view.worldId = request.worldId;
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
        auto& world = *impl_->worlds.at(frames[i].view.worldId);
        if (pendingLeases[i]) {
            world.environmentLeases[id] = std::move(pendingLeases[i]);
        } else if (const auto previous = world.environmentLeases.find(id);
                   previous != world.environmentLeases.end() &&
                   previous->second->handle != frames[i].scene.environment.resolvedHandle) {
            world.environmentLeases.erase(previous);
        }
    }
    for (auto& [id, world] : impl_->worlds) {
        const auto outputs = worldOutputs.find(id);
        std::erase_if(world->environmentLeases, [&](const auto& lease) {
            return outputs == worldOutputs.end() || !outputs->second.contains(lease.first);
        });
    }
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
        auto& storage = impl_->worlds.at(frame.view.worldId)
                            ->viewStorage.find(frame.view.outputId.value)
                            ->second;
        storage.candidates = std::move(frame.scene.candidates);
        storage.candidates.clear();
        storage.items = std::move(frame.visibility.items);
        storage.items.Clear();
    }
    impl_->publishedFrames.clear();
}

} // namespace duct::scene_renderer
