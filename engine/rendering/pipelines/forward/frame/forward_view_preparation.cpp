#include "engine/rendering/pipelines/forward/forward_render_pipeline_internal.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/typed_guid.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_timestamp.h"
#include "engine/rendering/scene_renderer/render_item.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "engine/scene/components/environment.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace duct::render_pipeline_forward {

using detail::kLogCategory;

namespace {

auto AllowsTaa(const PipelineViewSettings& view, const scene_renderer::RenderSceneFrame& frame)
    -> bool {
    return view.enableDepthNormalPrepass && !view.captureReflectionRadiance &&
           std::holds_alternative<ViewLitShading>(view.shading) &&
           view.indirectLightingView == render::IndirectLightingView::Normal &&
           frame.view.extent.width >= 2 && frame.view.extent.height >= 2 &&
           frame.view.camera.hasActiveCamera;
}

auto CpuIrradianceVolumes(const scene_renderer::RenderIrradianceVolume* source,
                          const resource::Registry& resources)
    -> Result<std::vector<render_residency::IrradianceVolumeInput>> {
    std::vector<render_residency::IrradianceVolumeInput> result;
    const auto append = [&](const scene_renderer::RenderIrradianceVolume& input) -> Result<void> {
        const auto* handle =
            std::get_if<resource::Handle<resource::IrradianceVolumeResource>>(&input);
        if (!handle)
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "An authored irradiance set must contain resource versions",
                                     ErrorSubsystem::Rendering);
        DUCT_TRY_ASSIGN(auto resource, resources.Get(*handle));
        result.push_back({*handle, resource.get()});
        return Result<void>::Ok();
    };
    if (source) {
        if (const auto* set =
                std::get_if<std::shared_ptr<const scene_renderer::IrradianceVolumeSet>>(source)) {
            if (!*set || (*set)->regions.size() > render::kIrradianceVolumeSlots)
                return Result<decltype(result)>::Err(
                    ErrorCode::InvalidData, "Irradiance set exceeds the supported volume count",
                    ErrorSubsystem::Rendering);
            for (const auto& region : (*set)->regions)
                if (region.source)
                    DUCT_TRY(append(*region.source));
        } else if (std::holds_alternative<resource::Handle<resource::IrradianceVolumeResource>>(
                       *source))
            DUCT_TRY(append(*source));
    }
    std::ranges::sort(result, [](const auto& a, const auto& b) {
        const auto& x = a.volume.get().GetDesc();
        const auto& y = b.volume.get().GetDesc();
        return render_assets::IrradianceRegionPrecedes(x.grid, x.volumeId, y.grid, y.volumeId);
    });
    return Result<decltype(result)>::Ok(std::move(result));
}

} // namespace

auto PipelineInstance::EnsureGeometry(bool localReflections, bool clustered, bool lightmapped)
    -> Result<GeometryPass*> {
    auto& geometry = lightmapped ? lightmappedGeometry_[localReflections]
                     : clustered ? clusteredGeometry_[localReflections]
                                 : (localReflections ? localGeometry_ : geometry_);
    if (geometry)
        return Result<GeometryPass*>::Ok(geometry.get());
    const auto backend = device_.rhiDevice->GetBackend();
    const auto variants =
        SelectForwardShaderVariants(localReflections, clustered, lightmapped, false);
    DUCT_TRY_ASSIGN(auto vertex,
                    localShaderLibrary_->FindVariantStage({.shader = {"scene_renderer.forward"},
                                                           .variant = variants.vertex,
                                                           .entryPoint = {"main"}},
                                                          shader::Stage::Vertex, backend));
    DUCT_TRY_ASSIGN(auto fragment,
                    localShaderLibrary_->FindVariantStage({.shader = {"scene_renderer.forward"},
                                                           .variant = variants.fragment,
                                                           .entryPoint = {"main"}},
                                                          shader::Stage::Fragment, backend));
    auto reflection = vertex.reflection;
    MergeShaderReflection(reflection, fragment.reflection);
    const auto layout = shader::BuildPipelineLayoutDescriptor(reflection);
    auto frameLayout = materialBindings_->FrameLayout();
    if (clustered || lightmapped) {
        DUCT_TRY_ASSIGN(frameLayout,
                        materialBindings_->EnsureClusteredFrameLayout(layout, lightmapped));
    }
    if (localReflections)
        DUCT_TRY(environment_->EnsureLocalLayout(layout));
    DUCT_TRY_ASSIGN(geometry,
                    GeometryPass::Create(
                        *device_.rhiDevice, vertex, fragment, frameLayout,
                        materialBindings_->WireframeFrameLayout(),
                        localReflections ? environment_->LocalLayout() : environment_->Layout(),
                        targetConfig_.sceneColorFormat, targetConfig_.sceneDepthFormat,
                        layout.pushConstants, *localShaderLibrary_, indexedMaterialLayout_,
                        device_.gpuRuntime->IndexedSelectorBuffer(), localReflections, clustered,
                        lightmapped));
    return Result<GeometryPass*>::Ok(geometry.get());
}

struct PipelineInstance::PreparedViewLighting {
    const scene_renderer::RenderSceneFrame* frame = nullptr;
    const scene_renderer::RenderIrradianceVolume* volume = nullptr;
    std::vector<render_residency::IrradianceVolumeInput> cpu;
};

auto PipelineInstance::UploadLightingPreviews(render::FrameSerial serial,
                                              std::span<PreparedViewLighting> lighting,
                                              render_residency::UploadTransaction* activation)
    -> Result<void> {
    std::optional<render_residency::UploadTransaction> transaction;
    for (std::size_t i = 0; i < lighting.size(); ++i) {
        const auto& settings = frameSettings_->views[i];
        auto& prepared = lighting[i];
        DUCT_TRY_ASSIGN(auto published, sceneSource_->ReadFrame(serial, settings.outputId));
        prepared.frame = &published.get();
        const auto& scene = prepared.frame->scene;
        prepared.volume = settings.captureReflectionRadiance && settings.irradianceVolume
                              ? settings.irradianceVolume.get()
                              : (scene.irradianceVolume ? &*scene.irradianceVolume : nullptr);
        DUCT_TRY_ASSIGN(prepared.cpu,
                        CpuIrradianceVolumes(prepared.volume, *device_.resourceRegistry));
        const auto& cpu = prepared.cpu;
        const bool uploadReflections = scene.reflectionPreview && !scene.reflectionProbes.empty();
        if (!uploadReflections && cpu.empty())
            continue;
        if (activation == nullptr && !transaction) {
            DUCT_TRY_ASSIGN(auto opened, residency_->BeginUploadTransaction());
            transaction.emplace(std::move(opened));
        }
        auto* upload = activation != nullptr ? activation : &*transaction;
        auto queued = [&]() -> Result<void> {
            if (!cpu.empty()) {
                DUCT_TRY_ASSIGN(auto resident,
                                residency_->GetOrUploadIrradianceVolumes(cpu, upload));
                (void)resident;
            }
            if (uploadReflections)
                for (const auto& probe : scene.reflectionProbes) {
                    if (probe.status != scene_renderer::ReflectionProbeStatus::Ready)
                        continue;
                    DUCT_TRY_ASSIGN(auto source, device_.resourceRegistry->Get(probe.resource));
                    DUCT_TRY_ASSIGN(auto resident, residency_->GetOrUploadReflectionProbe(
                                                       probe.resource, source.get(), upload));
                    (void)resident;
                }
            return Result<void>::Ok();
        }();
        if (queued.IsErr()) {
            auto error = std::move(queued).TakeError();
            auto aborted = residency_->AbortUploadTransaction(*upload);
            if (aborted.IsErr())
                return Result<void>::Err(
                    std::move(error).WithRelated(std::move(aborted).TakeError()));
            frameDiagnostics_.lightingPreviewUploadFailed = error.Code() != ErrorCode::DeviceLost &&
                                                            !device_.rhiDevice->IsDeviceLost() &&
                                                            error.RelatedErrors().empty();
            return Result<void>::Err(std::move(error));
        }
    }
    if (!transaction)
        return Result<void>::Ok();
    // Complete snapshots are atomic independently of unrelated scene/material uploads.
    DUCT_TRY_ASSIGN(const auto footprint, residency_->MeasureUploadTransaction(*transaction));
    auto prepared = residency_->PrepareFrameUploadTransaction(*transaction, false);
    auto sealed = prepared.IsOk()
                      ? residency_->SealFrameUploadTransaction(*transaction, prepared.Unwrap())
                      : Result<void>::Err(std::move(prepared).TakeError());
    if (sealed.IsErr()) {
        auto error = std::move(sealed).TakeError();
        frameDiagnostics_.lightingPreviewUploadFailed = error.Code() != ErrorCode::DeviceLost &&
                                                        !device_.rhiDevice->IsDeviceLost() &&
                                                        error.RelatedErrors().empty();
        return Result<void>::Err(std::move(error));
    }
    previewUploads_ = std::move(transaction);
    previewUploadFootprint_ = footprint;
    return Result<void>::Ok();
}

auto PipelineInstance::PlanFrameLocalShadows(std::span<const PreparedViewLighting> prepared)
    -> Result<void> {
    struct WorldViews {
        std::span<const scene_renderer::RenderLocalLight> lights;
        std::vector<LocalShadowView> views;
    };
    std::map<render::WorldId, WorldViews> worlds;
    DUCT_ASSERT(localShadowWorlds_.empty(), "Retire previous local shadow resources first");
    std::erase_if(captureShadowPlans_,
                  [](const auto& entry) { return entry.second.capture.expired(); });
    for (std::size_t i = 0; i < prepared.size(); ++i) {
        const auto& frame = *prepared[i].frame;
        const auto& settings = frameSettings_->views[i];
        const bool reflectionOnly = settings.captureReflectionRadiance;
        if (const auto& capture = settings.reflectionShadows; reflectionOnly && capture) {
            const auto id = frame.view.worldId;
            if (localShadowWorlds_.contains(id))
                continue;
            auto saved = captureShadowPlans_.find(id);
            if (saved == captureShadowPlans_.end() || saved->second.capture.lock() != capture ||
                saved->second.probeIndex != capture->probeIndex ||
                saved->second.inputRevision != capture->inputRevision) {
                std::array<LocalShadowView, 6> views;
                for (std::size_t face = 0; face < views.size(); ++face) {
                    views[face] = {
                        .camera = {.hasActiveCamera = true,
                                   .projectionMatrix = capture->projection,
                                   .viewProjectionMatrix = capture->viewProjections[face],
                                   .cameraPosition = capture->position},
                        .extent = capture->extent};
                }
                const auto& lights = frame.scene.lighting.localLights;
                DUCT_TRY_ASSIGN(
                    auto plan,
                    PlanLocalShadows(lights ? std::span{*lights}
                                            : std::span<const scene_renderer::RenderLocalLight>{},
                                     views, {}));
                if (capture->strictBudget && !plan.rejected.empty()) {
                    frameDiagnostics_.reflectionShadowBudgetExceeded = true;
                    return Result<void>::Err(
                        ErrorCode::PoolExhausted,
                        "Reflection probe " + std::to_string(capture->probeIndex + 1) +
                            " exceeds the local shadow atlas budget (" +
                            std::to_string(plan.rejected.size()) + " lights rejected)",
                        ErrorSubsystem::Rendering);
                }
                saved = captureShadowPlans_
                            .insert_or_assign(id, CaptureShadowPlan{capture, capture->probeIndex,
                                                                    capture->inputRevision,
                                                                    std::move(plan)})
                            .first;
            }
            auto shadowFrame = std::make_shared<LocalShadowWorldFrame>();
            shadowFrame->capture = capture;
            shadowFrame->plan = saved->second.plan;
            localShadowWorlds_.emplace(id, std::move(shadowFrame));
            continue;
        }
        if (settings.captureReflectionRadiance || !frame.scene.lighting.hasLocalShadowLights)
            continue;
        auto& world = worlds[frame.view.worldId];
        if (frame.scene.lighting.localLights)
            world.lights = *frame.scene.lighting.localLights;
        world.views.push_back({frame.view.camera, frame.view.extent});
    }

    for (const auto& [id, world] : worlds) {
        const auto history = localShadowHistory_.find(id);
        auto frame = std::make_shared<LocalShadowWorldFrame>();
        DUCT_TRY_ASSIGN(
            frame->plan,
            PlanLocalShadows(world.lights, world.views,
                             history == localShadowHistory_.end()
                                 ? std::span<const LocalShadowGrant>{}
                                 : std::span<const LocalShadowGrant>{history->second.grants}),
            "Planning local shadow atlas for world " + std::to_string(id.value));
        localShadowWorlds_.emplace(id, std::move(frame));
    }
    return Result<void>::Ok();
}

void PipelineInstance::CommitLocalShadowHistory() {
    std::erase_if(localShadowHistory_,
                  [&](const auto& entry) { return !localShadowWorlds_.contains(entry.first); });
    for (const auto& [id, world] : localShadowWorlds_) {
        if (world->capture)
            continue;
        auto& history = localShadowHistory_[id];
        const auto& rejected = world->plan.rejected;
        const auto byKey = [](const auto& lhs, const auto& rhs) { return lhs.key == rhs.key; };
        if (!std::ranges::equal(history.rejected, rejected, byKey)) {
            std::string details;
            for (const auto& rejection : rejected) {
                const char* reason = "atlas full";
                if (rejection.reason == LocalShadowRejection::LightBudget)
                    reason = "light budget";
                else if (rejection.reason == LocalShadowRejection::FaceBudget)
                    reason = "face budget";
                details += " " + core::FormatGuid(rejection.key.id) + "/" +
                           std::to_string(static_cast<unsigned>(rejection.key.kind)) + " (" +
                           reason + ")";
            }
            if (!details.empty()) {
                DUCT_LOG_WARN(kLogCategory, "World %llu rejected local shadows:%s",
                              static_cast<unsigned long long>(id.value), details.c_str());
            }
        }
        history.grants = world->plan.grants;
        history.rejected = rejected;
    }
}

auto PipelineInstance::PrepareGpuFrame(render::FrameSerial serial) -> Result<void> {
    frameDiagnostics_ = {};
    previewUploadFootprint_ = 0;
    activeViews_.clear();
    objectMaskPass_->ClearPublishedBindings();
    if (!frameSettings_ || frameSettings_->serial != serial || frameSettings_->views.empty()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Forward requires this-frame view settings",
                                 duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(auto targetInfo, device_.rhiDevice->GetPresentationTargetInfo(
                                         device_.primaryPresentationTarget));
    // Capture batches replace their view IDs. Retire the completed batch before allocating
    // its replacement, not after both batches have consumed the descriptor budget.
    DUCT_TRY(RetireUnusedViews(false));
    if (physicalSky_.IsPrepared()) {
        for (auto& [id, view] : views_) {
            if (view->physicalSky.owned.lut.IsValid() &&
                !sceneSource_->HasWorld(view->physicalSky.world))
                DUCT_TRY(physicalSky_.RetireView(
                    view->physicalSky, view->lastSubmission.value_or(rhi::GpuRetirementToken{})));
        }
        DUCT_TRY(physicalSky_.RetireWorlds(*sceneSource_));
    }
    std::vector<PreparedViewLighting> preparedViews(frameSettings_->views.size());
    // The first scene has no prior preview to preserve. Measure its whole first-draw working set
    // together so an authored irradiance volume cannot mask an over-capacity cold activation.
    std::optional<render_residency::UploadTransaction> activation;
    const bool synchronousActivation =
        firstSceneActivation_ && device_.materialTextureReader == nullptr;
    if (synchronousActivation) {
        DUCT_TRY_ASSIGN(auto opened, residency_->BeginUploadTransaction());
        activation.emplace(std::move(opened));
    }
    DUCT_TRY(UploadLightingPreviews(serial, preparedViews, activation ? &*activation : nullptr));
    DUCT_TRY(PlanFrameLocalShadows(preparedViews));
    if (oceanPass_.IsPrepared()) {
        std::vector<render::WorldId> activeWorlds;
        std::vector<std::string_view> activeOutputs;
        for (std::size_t i = 0; i < preparedViews.size(); ++i) {
            const auto& view = *preparedViews[i].frame;
            const auto& settings = frameSettings_->views[i];
            if (std::holds_alternative<ViewLitShading>(settings.shading) &&
                settings.indirectLightingView != render::IndirectLightingView::AOOnly &&
                view.scene.ocean.hasOcean && view.view.camera.hasActiveCamera &&
                !settings.captureReflectionRadiance) {
                activeWorlds.push_back(view.view.worldId);
                activeOutputs.push_back(settings.outputId.value);
            }
        }
        DUCT_TRY(oceanPass_.Collect(activeWorlds, activeOutputs));
    }
    const auto& aa = frameSettings_->temporalAntiAliasing;
    const bool projectTaa = aa.antiAliasing == config::AntiAliasingMode::TAA;
    const auto taaForView = [&](std::size_t index) {
        return projectTaa && AllowsTaa(frameSettings_->views[index], *preparedViews[index].frame);
    };
    bool anyTaa = false;
    for (std::size_t i = 0; i < preparedViews.size() && !anyTaa; ++i)
        anyTaa = taaForView(i);
    DUCT_TRY(residency_->SetMaterialTextureMipLodBias(anyTaa ? aa.textureMipBias : 0.F));
    const auto frameBudget = render_residency::kLightmapUploadFrameBudgetBytes;
    const auto sceneBudget = std::min(frameBudget - std::min(frameBudget, previewUploadFootprint_),
                                      device_.gpuRuntime->AvailableFrameUploadBytes());
    const bool queueBatches = frameSettings_->queueBatches;
    const bool allowOversizeRow = !queueBatches && sceneBudget == frameBudget;
    if (!activation) {
        DUCT_TRY_ASSIGN(auto opened, residency_->BeginUploadTransaction(
                                         sceneBudget, allowOversizeRow, queueBatches));
        activation.emplace(std::move(opened));
    }
    auto& upload = *activation;
    struct AtlasRequest {
        render_residency::Manager::LightmapHandle atlas;
        const render_residency::LightmapAtlasRecord* complete = nullptr;
    };
    struct PendingSurface {
        ViewState* view;
        std::size_t request;
        bool localReflections;
    };
    std::vector<AtlasRequest> requestedAtlases;
    std::vector<PendingSurface> pendingSurfaces;
    if (!requestedLightmap_.IsNull()) {
        if (device_.resourceRegistry->IsValid(requestedLightmap_))
            requestedAtlases.push_back({requestedLightmap_});
        else
            requestedLightmap_ = {};
    }
    const scene_renderer::RenderSceneFrame* previewUpload = nullptr;
    rhi::TextureHandle whiteTexture;
    for (std::size_t viewIndex = 0; viewIndex < preparedViews.size(); ++viewIndex) {
        auto& settings = frameSettings_->views[viewIndex];
        const auto& prepared = preparedViews[viewIndex];
        const auto& frame = *prepared.frame;
        const bool reflectionOnly = settings.captureReflectionRadiance;
        auto& owner = views_[settings.outputId.value];
        if (!owner) {
            owner = std::make_shared<ViewState>();
            DUCT_TRY(owner->targets.Configure(targetConfig_));
        }
        auto& view = *owner;
        view.scene = {frame.view.worldId, frame.view.exposureContext.key.documentGeneration};
        if (!reflectionOnly &&
            settings.materialTextureRole == render::MaterialTextureViewRole::MainView) {
            const auto& camera = frame.view.exposureContext;
            if (camera.cameraCut || (view.textureCamera && view.textureCamera != camera.key))
                residency_->ResetMaterialMipObservation();
            view.textureCamera = camera.key;
        }
        view.sceneLoading = false;
        view.settings = settings;
        view.taa = taaForView(viewIndex);
        const auto localWorld = localShadowWorlds_.find(frame.view.worldId);
        view.preparingLocalShadows = reflectionOnly && localWorld != localShadowWorlds_.end() &&
                                     localWorld->second->capture &&
                                     !localWorld->second->capture->prepared &&
                                     !localWorld->second->plan.grants.empty();
        view.settings.enableDepthNormalPrepass &=
            !settings.captureReflectionRadiance &&
            std::holds_alternative<ViewLitShading>(settings.shading);
        view.allowsScreenSpaceAo = view.settings.enableDepthNormalPrepass;
        view.medium.frame = {};
        view.medium.zero.Reset();
        view.aerialParameters.reset();
        const auto& authored = frame.scene.environment.scene;
        const auto& medium = authored.physicalSky;
        const bool mediumAllowed =
            authored.hasEnvironment && frame.view.camera.hasActiveCamera &&
            !settings.captureReflectionRadiance &&
            std::holds_alternative<ViewLitShading>(settings.shading) &&
            settings.indirectLightingView == render::IndirectLightingView::Normal;
        const bool aerial = mediumAllowed && medium.skyMode == scene::SkyMode::Physical &&
                            medium.skyAerialPerspective;
        const bool fog = mediumAllowed && medium.fogEnabled;
        if (mediumAllowed) {
            const auto issue = scene::ValidateFogFields(medium);
            if (issue != scene::FogFieldIssue::None)
                return Result<void>::Err(ErrorCode::InvalidData, scene::FogIssueMessage(issue),
                                         ErrorSubsystem::Rendering);
        }
        view.fogGrid = fog && medium.fogVolumetric
                           ? BuildFroxelGrid(frame.view.extent, frame.view.camera.projectionMatrix,
                                             medium.fogVolumetricDistance)
                           : std::nullopt;
        if (fog || aerial)
            view.settings.enableDepthNormalPrepass = true;
        const auto aoIssue = frame.scene.environment.scene.ambientOcclusionIssue;
        if (view.allowsScreenSpaceAo && aoIssue != scene::AmbientOcclusionFieldIssue::None) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     scene::AmbientOcclusionIssueMessage(aoIssue),
                                     ErrorSubsystem::Rendering);
        }
        view.bloom = {};
        const auto& authoredBloom = frame.scene.environment.scene.bloom;
        const bool bloomAllowed =
            !settings.captureReflectionRadiance &&
            std::holds_alternative<ViewLitShading>(settings.shading) &&
            settings.indirectLightingView == render::IndirectLightingView::Normal &&
            frame.view.extent.width >= 2 && frame.view.extent.height >= 2;
        if (bloomAllowed && authoredBloom.enabled) {
            const auto issue = frame.scene.environment.scene.bloomIssue;
            if (issue != scene::BloomFieldIssue::None)
                return Result<void>::Err(ErrorCode::InvalidData, scene::BloomIssueMessage(issue),
                                         ErrorSubsystem::Rendering);
            view.bloom = {.enabled = true,
                          .intensity = authoredBloom.intensity,
                          .threshold = authoredBloom.threshold,
                          .softKnee = authoredBloom.softKnee,
                          .filterRadius = authoredBloom.filterRadius};
        }
        view.camera = frame.view.camera;
        view.environment = {};
        const bool showPreviews =
            !settings.captureReflectionRadiance &&
            std::holds_alternative<ViewLitShading>(settings.shading) &&
            settings.indirectLightingView != render::IndirectLightingView::AOOnly;
        DUCT_TRY_ASSIGN(
            view.reflectionProbePreviews,
            reflectionProbePreviews_->Prepare(
                showPreviews
                    ? std::span<const core::SceneEntityId>{settings.reflectionProbePreviews}
                    : std::span<const core::SceneEntityId>{},
                frame, *device_.resourceRegistry, *residency_, upload));
        const auto& probes = frame.view.reflectionProbes;
        const bool localReflections = !settings.captureReflectionRadiance && probes.count > 0 &&
                                      std::holds_alternative<ViewLitShading>(settings.shading);
        view.irradianceProbePreviewCount = 0;
        view.irradianceUniforms = {};
        view.frameBindGroup.Reset();
        const auto* volume = prepared.volume;
        const bool shaded = std::holds_alternative<ViewLitShading>(settings.shading);
        if (shaded && !whiteTexture.IsValid()) {
            DUCT_TRY_ASSIGN(const auto white, GetStandardPBRWhiteTexture(*residency_, &upload));
            whiteTexture = white.get().texture;
        }
        view.gtaoFallback = shaded ? whiteTexture : rhi::TextureHandle{};
        view.irradianceEnergy = {};
        view.irradianceGeometry = {};
        view.irradianceData = {};
        view.gpuIrradiance.reset();
        view.sceneViewNormalFallback.Reset();
        rhi::TextureHandle inertEnergy;
        if (shaded && (!volume || !view.settings.enableDepthNormalPrepass)) {
            DUCT_TRY_ASSIGN(auto energy, residency_->GetIrradianceFallbackTexture(false, &upload));
            inertEnergy = energy.get().texture;
            if (!view.settings.enableDepthNormalPrepass)
                view.sceneViewNormalFallback = inertEnergy;
        }
        if (shaded && volume) {
            const render_assets::IrradianceSetLayout* layout = nullptr;
            if (const auto* gpu =
                    std::get_if<std::shared_ptr<const scene_renderer::GpuIrradianceVolume>>(
                        volume)) {
                if (!*gpu || (*gpu)->layout.regions.empty() ||
                    (*gpu)->layout.regions.size() > render::kIrradianceVolumeSlots ||
                    std::ranges::any_of((*gpu)->images, [](const auto& image) {
                        return !image.texture.IsValid() || !image.sampler.IsValid();
                    }))
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Irradiance view must select one complete resource or GPU source",
                        ErrorSubsystem::Rendering);
                const auto& source = **gpu;
                view.gpuIrradiance = *gpu;
                view.irradianceEnergy = source.images[0];
                view.irradianceGeometry = source.images[1];
                view.irradianceData = source.images[2];
                view.irradianceUniforms = BuildIrradianceSetUniforms(source);
                layout = &source.layout;
            } else {
                DUCT_TRY_ASSIGN(auto resident,
                                residency_->GetOrUploadIrradianceVolumes(prepared.cpu, &upload));
                const auto& record = resident.get();
                view.irradianceEnergy = {.texture = record.irradiance.texture,
                                         .sampler = record.irradiance.sampler};
                view.irradianceGeometry = {.texture = record.geometry.texture,
                                           .sampler = record.geometry.sampler};
                view.irradianceData = {.texture = record.probeData.texture,
                                       .sampler = record.probeData.sampler};
                scene_renderer::GpuIrradianceVolume atlas;
                atlas.layout = record.layout;
                view.irradianceUniforms = BuildIrradianceSetUniforms(atlas);
                layout = &record.layout;
            }
            if (showPreviews) {
                for (std::size_t i = 0; i < layout->regions.size(); ++i) {
                    if (layout->regions[i].volumeId != settings.irradianceProbePreview)
                        continue;
                    view.irradianceUniforms.countPreview[1] = static_cast<std::uint32_t>(i);
                    const auto& counts = view.irradianceUniforms.regions[i].volume.countsColumns;
                    view.irradianceProbePreviewCount = counts[0] * counts[1] * counts[2];
                }
            }

        } else if (shaded) {
            DUCT_TRY_ASSIGN(auto distance, residency_->GetIrradianceFallbackTexture(true, &upload));
            view.irradianceEnergy = {.texture = inertEnergy};
            view.irradianceGeometry = {.texture = distance.get().texture};
            view.irradianceData = view.irradianceEnergy;
        }
        view.lightInput = {};
        view.activeLights = nullptr;
        view.draws.lightmap = {};
        bool deferSurfacePipelines = false;
        if (shaded && !view.preparingLocalShadows && !frame.scene.lightmapAtlas.IsNull()) {
            const auto atlas = frame.scene.lightmapAtlas;
            view.draws.lightmap = FindResidentLightmapBinding(*residency_, atlas);
            const auto found = std::ranges::find(requestedAtlases, atlas, &AtlasRequest::atlas);
            const auto index = static_cast<std::size_t>(found - requestedAtlases.begin());
            if (found == requestedAtlases.end())
                requestedAtlases.push_back({atlas});
            if (!view.draws.lightmap.hasBake) {
                pendingSurfaces.push_back({&view, index, localReflections});
                deferSurfacePipelines = true;
            }
        }
        if (shaded &&
            (settings.indirectLightingView == render::IndirectLightingView::Normal ||
             settings.indirectLightingView == render::IndirectLightingView::IndirectOff) &&
            !view.preparingLocalShadows && frame.scene.lighting.localLights) {
            DUCT_TRY_ASSIGN(view.lightInput,
                            BuildLightClusterInput(*frame.scene.lighting.localLights, view.camera,
                                                   frame.view.extent));
        }
        const bool clustered = !view.lightInput.prefix.empty();
        view.localShadowMetadata.reset();
        view.localShadowWorld = nullptr;
        view.localShadowsEnabled = false;
        LocalShadowWorldFrame* local = nullptr;
        if (view.camera.hasActiveCamera && localWorld != localShadowWorlds_.end() &&
            static_cast<bool>(localWorld->second->capture) == reflectionOnly &&
            !localWorld->second->plan.grants.empty()) {
            auto& world = *localWorld->second;
            view.localShadowWorld = &world;
            if (clustered && shaded) {
                view.localShadowMetadata = std::make_unique<LocalShadowMetadata>(
                    BuildLocalShadowMetadata(world.plan, view.lightInput));
                view.localShadowsEnabled = view.localShadowMetadata->header[0] > 0;
            }
            if (!world.casterView && (!world.capture || view.preparingLocalShadows)) {
                world.casterView = &view;
                local = &world;
            }
        }
        DUCT_TRY_ASSIGN(view.geometry,
                        EnsureGeometry(localReflections, clustered, view.draws.lightmap.hasBake),
                        "Forward geometry for " + settings.outputId.value);
        view.casterGeometry = view.geometry;
        if (probes.count > 0) {
            frameDiagnostics_.reflectionProbes.push_back(
                {settings.outputId, probes.candidateCount, probes.count,
                 static_cast<std::uint32_t>(render::kReflectionProbeSlots),
                 frame.scene.environment.Source() == scene_renderer::RenderEnvironmentSource::None
                     ? render::IndirectLightingSource::LocalReflection
                     : render::IndirectLightingSource::GlobalAndLocalReflection});
        }
        if (probes.Overflowed() && probes.candidateCount != view.lastReflectionCandidateCount) {
            DUCT_LOG_WARN(kLogCategory,
                          "View %s has %u reflection candidates; selecting %u (limit %u)",
                          settings.outputId.value.c_str(), probes.candidateCount, probes.count,
                          render::kReflectionProbeSlots);
        }
        view.lastReflectionCandidateCount = probes.candidateCount;
        view.shadowBindGroup.Reset();
        view.csmEnabled = view.camera.hasActiveCamera && frame.scene.lighting.hasDirectionalLight &&
                          frame.scene.lighting.castsShadow && !view.preparingLocalShadows &&
                          std::holds_alternative<ViewLitShading>(settings.shading);
        if (view.csmEnabled) {
            DUCT_TRY_ASSIGN(view.csmEnabled,
                            view.shadows.Update(view.camera,
                                                frame.scene.lighting.directionTowardLight,
                                                frame.scene.lighting.shadowDistance,
                                                frame.visibility.items.GetShadowCasterBounds()));
        }
        view.shadowsEnabled = view.csmEnabled || view.localShadowsEnabled;
        view.shadowUniforms.flags = {view.csmEnabled ? 1U : 0U, view.localShadowsEnabled ? 1U : 0U,
                                     reflectionOnly ? 1U : 0U, 0U};
        constexpr auto mapSize = static_cast<float>(kShadowMapSize);
        const auto diameter = frame.scene.lighting.angularDiameter;
        view.shadowUniforms.pcssParams = {diameter > 0.0F ? std::tan(0.5F * diameter) : 0.0F,
                                          1.0F / mapSize, mapSize, 0.0F};
        if (view.shadowsEnabled) {
            if (!view.geometry->HasShadowPipelines()) {
                const auto layout =
                    shader::BuildPipelineLayoutDescriptor(view.geometry->ShadowReflection());
                if (localReflections)
                    DUCT_TRY(environment_->EnsureLocalLayout(layout));
                if (!materialBindings_->ShadowLayout().IsValid())
                    DUCT_TRY(materialBindings_->EnsureShadowLayout(layout));
            }
            DUCT_TRY(view.geometry->EnsureShadows(materialBindings_->ShadowLayout()));
        }
        if (view.csmEnabled) {
            const auto& lighting = frame.scene.lighting;
            float splits[kShadowCascadeCount]{};
            float texels[kShadowCascadeCount]{};
            float ranges[kShadowCascadeCount]{};
            for (std::size_t i = 0; i < kShadowCascadeCount; ++i) {
                view.shadowUniforms.shadowMatrix[i] = view.shadows.Cascades()[i].shadowMatrix;
                splits[i] = view.shadows.Cascades()[i].splitDepth;
                texels[i] = view.shadows.Cascades()[i].texelWorld;
                ranges[i] = view.shadows.Cascades()[i].depthRange;
            }
            view.shadowUniforms.splitDepth = {splits[0], splits[1], splits[2], splits[3]};
            view.shadowUniforms.texelWorld = {texels[0], texels[1], texels[2], texels[3]};
            view.shadowUniforms.depthRange = {ranges[0], ranges[1], ranges[2], ranges[3]};
            const auto forward = view.shadows.ViewForward();
            view.shadowUniforms.viewForwardNear = {forward.x, forward.y, forward.z,
                                                   view.shadows.NearDepth()};
            view.shadowUniforms.offsetsBlend = {
                lighting.shadowDepthBias, lighting.shadowNormalOffset, kShadowBlendFraction, 0.1F};
        }
        view.targets.SetSceneColorClearValue(settings.clearColor);
        DUCT_TRY(view.targets.UpdateRenderTargets(frame.view.extent.width, frame.view.extent.height,
                                                  targetInfo.width, targetInfo.height,
                                                  targetInfo.colorFormat));
        DUCT_TRY(view.targets.EnsurePersistentTargets());
        DUCT_TRY(postChain_.Prepare(view.targets.DisplayOutputFormat()));
        const auto items = view.camera.hasActiveCamera && !view.preparingLocalShadows
                               ? frame.visibility.items.GetItems()
                               : std::span<const scene_renderer::RenderItem>{};
        if (local) {
            DUCT_TRY(view.geometry->EnsureShadowDepth());
            if (std::ranges::any_of(local->plan.grants, [](const LocalShadowGrant& grant) {
                    return grant.key.kind == scene_renderer::LocalLightKind::Rectangle;
                })) {
                if (!clipPlaneLayout_.IsValid()) {
                    const rhi::BindGroupLayoutEntry binding{.binding = 0,
                                                            .type = rhi::BindingType::UniformBuffer,
                                                            .stages = rhi::ShaderStageMask::Vertex};
                    DUCT_TRY_ASSIGN(clipPlaneLayout_,
                                    device_.rhiDevice->CreateBindGroupLayout(
                                        {.bindings = std::span{&binding, 1},
                                         .debugName = "local_shadow_clip_plane"}));
                }
                DUCT_TRY(view.geometry->EnsureClippedShadowDepth(clipPlaneLayout_));
            }
        }
        const bool prepareCasters = view.csmEnabled || local;
        view.oceanEligible =
            std::holds_alternative<ViewLitShading>(settings.shading) &&
            settings.indirectLightingView != render::IndirectLightingView::AOOnly &&
            frame.scene.ocean.hasOcean && view.camera.hasActiveCamera &&
            !settings.captureReflectionRadiance;
        if (view.oceanEligible && !view.sceneViewNormalFallback.IsValid()) {
            if (!inertEnergy.IsValid()) {
                DUCT_TRY_ASSIGN(auto zero,
                                residency_->GetIrradianceFallbackTexture(false, &upload));
                inertEnergy = zero.get().texture;
            }
            view.sceneViewNormalFallback = inertEnergy;
        }
        view.refractedShadow.reset();
        if (view.oceanEligible && view.csmEnabled &&
            frame.scene.ocean.settings.causticsStrength > 0.0F)
            view.refractedShadow =
                BuildRefractedShadow(view.camera.cameraPosition, frame.scene.ocean.seaLevel,
                                     frame.scene.lighting.directionTowardLight);
        // The ocean draw adds the wave slope once its spectrum is current.
        view.shadowUniforms.refractedShadow =
            view.refractedShadow ? view.refractedShadow->clipFromWorld
                                 : std::array<math::float4x4, kRefractedShadowLevels>{};
        view.shadowUniforms.underwater = {frame.scene.ocean.seaLevel, kRefractedShadowPath, 0.0F,
                                          view.refractedShadow ? 1.0F : 0.0F};
        CullShadowCasters(view.draws,
                          prepareCasters ? frame.visibility.items.GetShadowCasterBounds()
                                         : std::span<const math::AABB>{},
                          view.csmEnabled ? std::span<const CascadeData>{view.shadows.Cascades()}
                                          : std::span<const CascadeData>{},
                          local ? &local->plan : nullptr,
                          view.refractedShadow
                              ? std::span<const math::float4x4>{view.refractedShadow->clipFromWorld}
                              : std::span<const math::float4x4>{});
        if (local) {
            auto& stats = local->plan.stats;
            for (const auto& face : view.draws.localShadowFaceCasters) {
                stats.drawnFaces += !face.empty() ? 1U : 0U;
                stats.drawCalls += static_cast<std::uint32_t>(face.size());
            }
        }
        auto admission = Environment::ValidateAdmission(frame.scene.environment, environmentPolicy_,
                                                        frameDiagnostics_);
        if (admission.IsErr()) {
            ++frameDiagnostics_.hardGpuErrorCount;
            return admission;
        }
        auto lighting = frame.scene.lighting;
        view.skyThisFrame = {};
        if (std::holds_alternative<ViewLitShading>(settings.shading)) {
            render_residency::EnvironmentRecord* physical = nullptr;
            if (frame.scene.environment.Source() ==
                scene_renderer::RenderEnvironmentSource::PhysicalParameters) {
                const auto& sky = frame.scene.environment.scene.physicalSky;
                const auto sun = scene_renderer::ResolvePhysicalSun(sky, lighting);
                if (aerial) {
                    const bool oceanHorizon =
                        settings.indirectLightingView != render::IndirectLightingView::AOOnly &&
                        frame.scene.ocean.hasOcean && view.camera.hasActiveCamera &&
                        view.camera.projectionMatrix.m[2][3] != 0.0F &&
                        !settings.captureReflectionRadiance;
                    DUCT_TRY_ASSIGN(view.aerialParameters,
                                    BuildAerialParameters(
                                        view.camera, sky, sun,
                                        oceanHorizon ? kOceanHorizonMediumRangeMetres : 0.0F));
                }
                scene_renderer::ApplyAtmosphericSun(lighting, sun);
                DUCT_TRY(physicalSky_.Ensure(
                    *device_.gpuRuntime, *localShaderLibrary_, materialBindings_->FrameLayout(),
                    targetConfig_.sceneColorFormat, targetConfig_.sceneDepthFormat));
                const bool capture = settings.captureReflectionRadiance;
                DUCT_TRY_ASSIGN(
                    physical,
                    physicalSky_.Prepare(frame.view.worldId, view.physicalSky,
                                         view.camera.cameraPosition.y, sky, sun, capture,
                                         !capture && settings.indirectLightingView !=
                                                         render::IndirectLightingView::AOOnly));
                view.skyThisFrame = {sun.direction, true,
                                     sky.skyShowSunDisk && sun.diameter > 0.0F};
            }
            auto environment = environment_->Prepare(
                frame.scene.environment, *device_.assetRegistry, *device_.resourceRegistry,
                *residency_, &upload, probes, physical);
            if (environment.IsErr()) {
                ++frameDiagnostics_.hardGpuErrorCount;
                auto failure = std::move(environment).TakeError();
                if (frame.scene.environment.usedFallback)
                    failure = std::move(failure).WithContext(
                        "Preview environment preparation: output=" + settings.outputId.value +
                        " asset=" +
                        core::FormatGuid(frame.scene.environment.resolvedEnvironment.assetId));
                return Result<void>::Err(std::move(failure));
            }
            view.environment = std::move(environment).Unwrap();
            if (view.environment.uploadingGlobalEnvironment && frame.scene.environment.usedFallback)
                previewUpload = &frame;
        }
        // Count atomic environment copies before admitting mesh and material spans.
        const render_residency::MaterialTextureView materialView{
            .clipFromWorld = frame.view.camera.viewProjectionMatrix,
            .extent = frame.view.extent,
            .priority = reflectionOnly && settings.materialTextureRole !=
                                              render::MaterialTextureViewRole::FrozenCapture
                            ? render::MaterialTextureViewRole::None
                            : settings.materialTextureRole};
        auto geometry = view.geometry->Prepare(
            view.draws, items, view.camera.viewMatrix, *device_.assetRegistry,
            *device_.resourceRegistry, *residency_, frameDiagnostics_, &upload,
            prepareCasters ? frame.visibility.items.GetShadowCasterItems()
                           : std::span<const scene_renderer::RenderItem>{},
            view.shadowsEnabled, settings.indirectLightingView, &probes,
            view.settings.enableDepthNormalPrepass, view.taa, view.fogGrid.has_value(),
            std::holds_alternative<ViewLitShading>(view.settings.shading), &materialView,
            deferSurfacePipelines,
            !view.preparingLocalShadows &&
                    std::holds_alternative<ViewLitShading>(settings.shading) &&
                    settings.indirectLightingView != render::IndirectLightingView::AOOnly
                ? frame.visibility.items.GetOceanContactItems()
                : std::span<const scene_renderer::RenderItem>{});
        if (geometry.IsErr()) {
            ++frameDiagnostics_.hardGpuErrorCount;
            return duct::PropagateError(std::move(geometry).TakeError(),
                                        "Forward geometry prepare failed");
        }
        DUCT_TRY_ASSIGN(auto uniforms, BuildFrameUniforms(view.camera, lighting,
                                                          view.environment.useImageBasedLighting,
                                                          settings.indirectLightingView));
        uniforms.environmentFlags[3] =
            view.settings.enableDepthNormalPrepass ? kHasPrepassCoverage : 0U;
        if (clustered) {
            uniforms.lightGrid = view.lightInput.uniforms.grid;
            uniforms.lightExtent = view.lightInput.uniforms.extent;
            uniforms.lightDepth = view.lightInput.uniforms.depth;
            const auto& viewMatrix = view.camera.viewMatrix;
            uniforms.lightViewDepth = {-viewMatrix.m[0][2], -viewMatrix.m[1][2],
                                       -viewMatrix.m[2][2], -viewMatrix.m[3][2]};
        }
        uniforms.mediumFlags = {fog, aerial, view.camera.projectionMatrix.m[2][3] == 0.0F, 0U};
        if (fog || aerial) {
            DUCT_TRY(cameraMedium_.Ensure(*device_.gpuRuntime, *localShaderLibrary_, aerial,
                                          view.fogGrid.has_value()));
            if (fog) {
                uniforms.fogDensityHeightFalloffStart = {medium.fogDensity, medium.fogHeight,
                                                         medium.fogHeightFalloff,
                                                         medium.fogStartDistance};
                const auto color = medium.fogColor;
                uniforms.fogColorMaxOpacity = {color.x, color.y, color.z, medium.fogMaxOpacity};
                if (lighting.hasDirectionalLight) {
                    const auto rgb = lighting.color *
                                     (lighting.intensity * medium.fogSunInscattering / math::kPi);
                    uniforms.fogSunRgbStrength = {rgb.x, rgb.y, rgb.z, 0.0F};
                }
            }
            if (aerial) {
                constexpr float kAerialDistanceScaleMetres = 100.0F;
                const auto distance = view.aerialParameters->farOriginDistance.w;
                uniforms.apDistanceMap = {
                    kAerialDistanceScaleMetres, distance,
                    1.0F / std::log(1.0F + distance / kAerialDistanceScaleMetres), 0.0F};
            } else {
                DUCT_TRY_ASSIGN(auto zero,
                                residency_->GetIrradianceFallbackTexture(false, &upload));
                view.medium.zero = zero.get().texture;
            }
        }
        if (view.fogGrid) {
            DUCT_TRY(fogPass_.Ensure(*device_.gpuRuntime, *localShaderLibrary_));
            const auto& grid = *view.fogGrid;
            const auto eye = view.camera.cameraPosition;
            const auto lightDirection = lighting.directionTowardLight;
            const auto lightRgb =
                lighting.hasDirectionalLight ? lighting.color * lighting.intensity : math::float3{};
            const auto ambient = view.environment.globalIrradiance;
            auto& u = view.volumetricFog.uniforms;
            u.inverseViewProjection = uniforms.inverseViewProjection;
            u.eyeNear = {eye.x, eye.y, eye.z, grid.depthScale};
            u.distanceAnisotropyExtinction = {grid.distance, grid.distance,
                                              medium.fogVolumetricAnisotropy,
                                              medium.fogVolumetricExtinctionScale};
            u.sunDirectionScattering = {lightDirection.x, lightDirection.y, lightDirection.z,
                                        lighting.hasDirectionalLight ? lighting.volumetricScattering
                                                                     : 0.0F};
            u.sunIrradianceInscattering = {lightRgb.x, lightRgb.y, lightRgb.z,
                                           medium.fogSunInscattering / math::kPi};
            u.ambientScale = {view.environment.hasGlobalIrradiance ? 1.0F / (6.0F * math::kPi)
                                                                   : 0.0F,
                              medium.fogStartDistance, 0.0F, 0.0F};
            // Hash the packed world-space emitter values, not cluster indices or camera bounds.
            std::uint64_t lights = 14695981039346656037ULL;
            for (const auto& record : view.lightInput.prefix)
                for (const auto word : record)
                    lights = (lights ^ word) * 1099511628211ULL;
            view.fogSample = {.viewProjection = view.camera.viewProjectionMatrix,
                              .projection = view.camera.projectionMatrix,
                              .eyeNear = u.eyeNear,
                              .sunDirectionScattering = u.sunDirectionScattering,
                              .sunIrradianceInscattering = u.sunIrradianceInscattering,
                              .medium = uniforms.fogDensityHeightFalloffStart,
                              .tint = uniforms.fogColorMaxOpacity,
                              .irradiance = {ambient.texture, view.irradianceEnergy.texture,
                                             view.irradianceGeometry.texture,
                                             view.irradianceData.texture},
                              .anisotropy = medium.fogVolumetricAnisotropy,
                              .extinction = medium.fogVolumetricExtinctionScale,
                              .world = frame.view.worldId,
                              .localLights = lights,
                              .directionalShadows = view.csmEnabled};
            uniforms.mediumFlags[3] = 1U;
            uniforms.apDistanceMap.w = medium.fogVolumetricExtinctionScale;
        }
        view.frameUniforms = uniforms;
        frameDiagnostics_.extraction = frame.scene.extraction;
        frameDiagnostics_.preparedGeometryCount += view.draws.geometry.size();
        frameDiagnostics_.objectMask.requestedEntityCount +=
            settings.objectMask.selectedSceneEntityIds.size();
        activeViews_.push_back(&view);
    }
    for (const auto& [id, world] : localShadowWorlds_)
        if (world->plan.stats.requested > 0)
            frameDiagnostics_.localShadows.push_back({id, world->plan.stats});
    // Mesh/material admission is complete. Only the mounted request may change a view's
    // surface programs; a prewarmed candidate has no consumer until the publisher mounts it.
    for (auto& request : requestedAtlases) {
        DUCT_TRY_ASSIGN(const auto resource, device_.resourceRegistry->Get(request.atlas));
        DUCT_TRY_ASSIGN(request.complete,
                        residency_->AdvanceLightmapUpload(request.atlas, resource.get(), &upload,
                                                          sceneBudget, allowOversizeRow));
    }
    for (const auto& pending : pendingSurfaces) {
        auto& view = *pending.view;
        if (const auto* complete = requestedAtlases[pending.request].complete) {
            view.draws.lightmap = BindCompleteLightmap(*complete);
            DUCT_TRY_ASSIGN(view.geometry, EnsureGeometry(pending.localReflections,
                                                          !view.lightInput.prefix.empty(), true));
            DUCT_LOG_DEBUG(kLogCategory,
                           "Frame %llu view %s binds completed lightmap %u:%u image=%u:%u "
                           "rectangles=%u:%u defaultSlot=%u hasBake=%d",
                           static_cast<unsigned long long>(serial.value),
                           view.settings.outputId.value.c_str(),
                           requestedAtlases[pending.request].atlas.index,
                           requestedAtlases[pending.request].atlas.generation,
                           complete->atlas.index, complete->atlas.generation,
                           complete->rectangles.index, complete->rectangles.generation,
                           complete->defaultSlot, view.draws.lightmap.hasBake);
            if (view.shadowsEnabled)
                DUCT_TRY(view.geometry->EnsureShadows(materialBindings_->ShadowLayout()));
        }
        DUCT_TRY(view.geometry->FinalizeSurfacePipelines(
            view.draws, view.shadowsEnabled, view.settings.indirectLightingView,
            view.settings.enableDepthNormalPrepass, view.fogGrid.has_value()));
    }
    bool mainLoading = false;
    if (device_.materialTextureReader != nullptr) {
        for (auto* view : activeViews_) {
            auto& draws = view->draws;
            view->sceneLoading = view->activatedScene != view->scene && draws.pendingUploads;
            if (!view->sceneLoading)
                continue;
            mainLoading |=
                !view->settings.captureReflectionRadiance &&
                view->settings.materialTextureRole == render::MaterialTextureViewRole::MainView;
            // Uploads still execute. Never draw just the ready subset of a cold scene.
            draws.opaque.clear();
            draws.alphaTest.clear();
            draws.transparent.clear();
            draws.shadowCasters.clear();
            draws.oceanContact.clear();
            draws.geometry.clear();
            for (auto& cascade : draws.cascadeCasters)
                cascade.clear();
            for (auto& face : draws.localShadowFaceCasters)
                face.clear();
            view->temporal.draws.clear();
        }
    }
    if (!mainLoading)
        DUCT_TRY(residency_->AdvanceMaterialMips(upload, *device_.resourceRegistry,
                                                 *device_.assetRegistry));
    const auto uploadFailure = [previewUpload](Error error) {
        if (previewUpload)
            error = std::move(error).WithContext(
                "Frame texture upload (includes preview environment): output=" +
                previewUpload->view.outputId.value + " asset=" +
                core::FormatGuid(previewUpload->scene.environment.resolvedEnvironment.assetId));
        return Result<void>::Err(std::move(error));
    };
    auto prepared = residency_->PrepareFrameUploadTransaction(upload, synchronousActivation);
    const auto& metrics = residency_->Metrics();
    frameDiagnostics_.materialResidentBytes =
        static_cast<std::size_t>(metrics.current.materialBytes);
    if (prepared.IsErr()) {
        ++frameDiagnostics_.hardGpuErrorCount;
        return uploadFailure(std::move(prepared).TakeError().WithContext(
            "Forward upload transaction preparation failed"));
    }
    if (upload.GetState() == render_residency::UploadTransactionState::Open) {
        auto sealed = residency_->SealFrameUploadTransaction(upload, prepared.Unwrap());
        if (sealed.IsErr())
            return uploadFailure(std::move(sealed).TakeError());
        sceneUploads_.emplace(std::move(upload));
    }
    return Result<void>::Ok();
}

} // namespace duct::render_pipeline_forward
