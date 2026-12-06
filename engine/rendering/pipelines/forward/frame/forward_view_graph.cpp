#include "engine/rendering/pipelines/forward/forward_render_pipeline_internal.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_timestamp.h"
#include "engine/rendering/scene_renderer/render_item.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/scene/components/environment.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace duct::render_pipeline_forward {

namespace {

constexpr auto Halton(std::uint32_t index, std::uint32_t base) noexcept -> float {
    const float reciprocal = 1.0F / static_cast<float>(base);
    float place = reciprocal;
    float value = 0.0F;
    while (index != 0) {
        value += static_cast<float>(index % base) * place;
        index /= base;
        place *= reciprocal;
    }
    return value;
}

auto HasMaskedShadowCasters(const GeometryDraws& draws, std::span<const std::size_t> casters)
    -> bool {
    return std::ranges::any_of(
        casters, [&](std::size_t index) { return draws.shadowCasters[index].alphaMasked; });
}

// Called exactly once after a successful BeginRendering, including failed draw/setup paths.
[[nodiscard]] auto EndRendering(rhi::CommandList& commandList, Result<void> draw) -> Result<void> {
    auto ended = commandList.EndRendering();
    if (draw.IsErr()) {
        auto error = std::move(draw).TakeError();
        if (ended.IsErr()) {
            error = std::move(error).WithRelated(std::move(ended).TakeError());
        }
        return Result<void>::Err(std::move(error));
    }
    return ended;
}

} // namespace

auto PipelineInstance::AssembleFrameGraph(FrameGraphContext& context, ViewState& view,
                                          const scene_renderer::RenderSceneFrame& frame,
                                          bool hasDirtyMaterialRows) -> Result<void> {
    if (!context.frameResource.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Forward frame graph build requires an active RHI frame-resource context",
            duct::ErrorSubsystem::Rendering);
    }
    const rhi::AcquiredPresentationTarget* primaryTarget = nullptr;
    for (const auto& acquired : context.acquiredPresentationTargets) {
        if (acquired.target != context.primaryPresentationTarget) {
            continue;
        }
        if (primaryTarget != nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Forward frame graph build received duplicate primary target acquisitions",
                duct::ErrorSubsystem::Rendering);
        }
        primaryTarget = &acquired;
    }
    // Viewport textures were prepared from their own extent and format. They remain renderable
    // when only a floating window acquires an image; only direct presentation needs the primary.
    if (targetConfig_.output == ViewportOutput::Swapchain) {
        if (primaryTarget == nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Forward frame graph build requires the explicitly acquired primary target",
                duct::ErrorSubsystem::Rendering);
        }
        DUCT_TRY(view.targets.UpdateRenderTargets(
            view.targets.OffscreenWidth(), view.targets.OffscreenHeight(),
            primaryTarget->info.width, primaryTarget->info.height,
            primaryTarget->info.colorFormat));
        DUCT_TRY(view.targets.EnsurePersistentTargets());
        DUCT_TRY(postChain_.Prepare(view.targets.DisplayOutputFormat()));
    }

    auto& builder = context.frameGraph.GetBuilder();
    const auto frameResource = *context.frameResource;
    const bool lit = std::holds_alternative<ViewLitShading>(view.settings.shading);
    const bool hasOpaqueShading =
        lit && (!view.draws.opaque.empty() || !view.draws.alphaTest.empty());
    const bool hasTransparentPass = lit && !view.draws.transparent.empty();
    auto lightTable = frame_graph::kInvalidResourceHandle;
    bool asyncClusters = false;
    if (!view.lightInput.prefix.empty() &&
        (hasOpaqueShading || hasTransparentPass || view.fogGrid)) {
        if (view.lightSlots.size() < frameResource.framesInFlight)
            view.lightSlots.resize(frameResource.framesInFlight);
        view.activeLights = &view.lightSlots[frameResource.frameSlot];
        const auto token =
            view.lastSubmission.value_or(device_.rhiDevice->LastSubmittedRetirementToken());
        const bool shadows = view.csmEnabled && std::ranges::any_of(view.draws.cascadeCasters,
                                                                    [](const auto& casters) {
                                                                        return !casters.empty();
                                                                    });
        const bool localShadows = view.localShadowsEnabled && !view.draws.shadowCasters.empty();
        const bool depthNormal = view.targets.PublishedSceneViewNormal().has_value() &&
                                 (!view.draws.opaque.empty() || !view.draws.alphaTest.empty());
        // Measure cluster overlap on populated views. Graphics uploads keep their single
        // commit point rather than publishing an incomplete activation on a split frame.
        const bool settledInputs = !HasFrameUploads() && view.lastSubmission.has_value() &&
                                   (shadowFallbacks_.depth == frame_graph::kInvalidResourceHandle ||
                                    materialBindings_->ShadowFallbacksReady());
        auto queue = LightClusterProgram::Route(*device_.rhiDevice, view.lightInput,
                                                frameSettings_->queueBatches && settledInputs &&
                                                    (shadows || localShadows || depthNormal));
        if (hasDirtyMaterialRows)
            queue = rhi::GpuQueueClass::Graphics;
        asyncClusters = queue == rhi::GpuQueueClass::Compute;
        DUCT_TRY(lightClusters_.Ensure(*device_.rhiDevice, *localShaderLibrary_));
        DUCT_TRY_ASSIGN(lightTable,
                        lightClusters_.Append(builder, *device_.gpuRuntime, view.lightInput,
                                              frameResource, *view.activeLights, token,
                                              view.settings.outputId.value, queue));
    }
    const auto readLightTable = [&]() -> Result<void> {
        if (lightTable == frame_graph::kInvalidResourceHandle)
            return Result<void>::Ok();
        return builder.Read(lightTable, rhi::ResourceState::ShaderRead,
                            frame_graph::FrameAccessStage::FragmentShader,
                            frame_graph::FrameQueueIntent::Graphics);
    };
    std::array<frame_graph::ResourceHandle, 3> irradianceAtlases;
    irradianceAtlases.fill(frame_graph::kInvalidResourceHandle);
    if (view.gpuIrradiance || view.fogGrid) {
        const std::array textures{view.irradianceEnergy.texture, view.irradianceGeometry.texture,
                                  view.irradianceData.texture};
        const auto readers = view.gpuIrradiance
                                 ? view.gpuIrradiance->shaderReadStages
                                 : rhi::ShaderStageMask::Vertex | rhi::ShaderStageMask::Fragment |
                                       rhi::ShaderStageMask::Compute;
        for (std::size_t i = 0; i < irradianceAtlases.size(); ++i) {
            const auto texture = textures[i];
            if (const auto uploaded = FindFrameUpload(texture);
                uploaded != frame_graph::kInvalidResourceHandle) {
                irradianceAtlases[i] = uploaded;
                continue;
            }
            if (!view.gpuIrradiance && view.irradianceUniforms.countPreview[0] == 0)
                continue;
            DUCT_TRY_ASSIGN(auto info, device_.rhiDevice->GetTextureInfo(texture));
            irradianceAtlases[i] = builder.ImportTexture(
                "Forward irradiance atlas", texture,
                {.width = info.width,
                 .height = info.height,
                 .usage = info.usage,
                 .format = info.format,
                 .initialState = rhi::ResourceState::ShaderRead,
                 .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
                 .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
                 .outputKind = frame_graph::FrameOutputKind::Offscreen,
                 .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame,
                 .initialShaderReadStages = readers,
                 .finalShaderReadStages = readers});
        }
    }
    const auto readIrradiance = [&](frame_graph::FrameAccessStage stage) -> Result<void> {
        const std::array images{view.irradianceEnergy.texture, view.irradianceGeometry.texture,
                                view.irradianceData.texture};
        for (std::size_t i = 0; i < irradianceAtlases.size(); ++i) {
            if (stage == frame_graph::FrameAccessStage::VertexShader && i == 1)
                continue;
            if (irradianceAtlases[i] == frame_graph::kInvalidResourceHandle) {
                DUCT_TRY(ReadFrameUpload(builder, images[i], stage));
                continue;
            }
            if (FindFrameUpload(images[i]) != frame_graph::kInvalidResourceHandle) {
                DUCT_TRY(ReadFrameUpload(builder, images[i], stage));
            } else {
                DUCT_TRY(builder.Read(irradianceAtlases[i], rhi::ResourceState::ShaderRead, stage,
                                      frame_graph::FrameQueueIntent::Graphics));
            }
        }
        return Result<void>::Ok();
    };
    const render::GraphBindingIdentity graphIdentity{
        .frameSerial = frameSettings_.has_value() ? frameSettings_->serial : render::FrameSerial{},
        .outputId = view.settings.outputId,
    };
    const bool geometryDebug = view.oceanEligible && frame.scene.ocean.settings.debugView >=
                                                         scene::OceanDebugView::WaterlineCoverage;
    const rhi::ClearColor air =
        frame.scene.ocean.settings.debugView == scene::OceanDebugView::WaterlineCoverage
            ? rhi::ClearColor{.014F, .035F, .13F, 1.F}
            : rhi::ClearColor{.58F, .72F, .84F, 1.F};
    const auto opaqueClear = geometryDebug ? air : view.settings.clearColor;
    view.targets.SetSceneColorClearValue(opaqueClear);
    auto declarationResult = view.targets.DeclareSceneTargets(
        builder, graphIdentity, view.settings.enableDepthNormalPrepass,
        view.settings.requestSceneDepthReadback);
    if (declarationResult.IsErr()) {
        return declarationResult;
    }
    const auto publishedSceneColor = view.targets.PublishedSceneColor();
    const auto publishedSceneDepth = view.targets.PublishedSceneDepth();
    if (!publishedSceneColor.has_value() || !publishedSceneDepth.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Forward scene targets were not published after declaration",
                                 duct::ErrorSubsystem::Rendering);
    }
    const auto sceneColorResource = publishedSceneColor->texture.resource;
    const auto sceneDepthResource = publishedSceneDepth->texture.resource;
    const auto sceneColorFormat = publishedSceneColor->texture.format;
    const auto sceneDepthFormat = publishedSceneDepth->texture.format;
    const auto renderWidth = publishedSceneColor->texture.extent.width;
    const auto renderHeight = publishedSceneColor->texture.extent.height;
    const auto extent = publishedSceneColor->texture.extent;
    auto historyContext = frame.view.exposureContext;
    if (const auto& previous = view.submittedSky) {
        const auto& current = view.skyThisFrame;
        // Adjacent small sun rotations retain temporal history; cuts do not drag the disk.
        constexpr float kSunCutCosine = 0.996194698F; // 5 degrees
        historyContext.cameraCut |=
            previous->physical != current.physical ||
            (current.physical &&
             (previous->disk != current.disk ||
              math::Dot(previous->direction, current.direction) < kSunCutCosine));
    }
    PhysicalSkyReads skyReads;
    if (view.skyThisFrame.physical) {
        DUCT_TRY_ASSIGN(
            skyReads, physicalSky_.Append(builder, view.physicalSky, view.settings.outputId.value));
    }
    const bool taa = view.taa;
    auto renderProjection = view.camera.projectionMatrix;
    math::float2 jitterUv{};
    // A cut survives even when this frame does not schedule a resolve and is later aborted.
    const auto taaIndex =
        taa || historyContext.cameraCut
            ? postChain_.TaaFrameIndex(view.settings.outputId, extent, historyContext)
            : 0U;
    if (taa) {
        view.shadowUniforms.flags[3] = taaIndex;
        const auto tap = taaIndex % 8 + 1;
        jitterUv = {(Halton(tap, 2) - 0.5F) / static_cast<float>(renderWidth),
                    (Halton(tap, 3) - 0.5F) / static_cast<float>(renderHeight)};
        auto shift = math::float4x4::Identity();
        shift.m[3][0] = 2.0F * jitterUv.x;
        shift.m[3][1] = 2.0F * jitterUv.y;
        renderProjection = shift * view.camera.projectionMatrix;
        view.frameUniforms.viewProjection = renderProjection * view.camera.viewMatrix;
        DUCT_TRY_ASSIGN(view.frameUniforms.inverseViewProjection,
                        view.frameUniforms.viewProjection.TryInverse());
    } else {
        postChain_.ObserveTaaOff(view.settings.outputId);
    }
    const bool oceanEligible = view.oceanEligible;
    PreparedOceanView preparedOcean{};
    const auto appendOceanSimulation = [&]() -> Result<void> {
        // View masking suppresses lighting in that view, not the world's shared sun field.
        const auto& light = frame.scene.lighting;
        const auto& direction = light.directionTowardLight;
        const math::float4 oceanSun =
            (light.hasDirectionalLight || light.directionalLightHidden) && light.intensity > 0.0F
                ? math::float4{direction.x, direction.y, direction.z, 0.0F}
                : math::float4{};
        const auto& contactDraws = view.draws.oceanContact;
        const OceanContactGeometry oceanContact{
            .draws = contactDraws,
            .declareReads = [this, &contactDraws](frame_graph::Builder& graph) -> Result<void> {
                for (const auto& draw : contactDraws)
                    DUCT_TRY(ReadDrawUploads(graph, draw, true));
                return Result<void>::Ok();
            }};
        return oceanPass_.AppendSimulation(builder, frame.view.worldId, frame.scene.ocean,
                                           view.camera.cameraPosition, frameSettings_->deltaSeconds,
                                           oceanSun, oceanContact);
    };
    if (oceanEligible) {
        DUCT_TRY(oceanPass_.Ensure(
            *device_.gpuRuntime, *localShaderLibrary_, *device_.resourceRegistry,
            materialBindings_->FrameLayout(), environment_->Layout(),
            view.csmEnabled ? materialBindings_->ShadowLayout() : rhi::BindGroupLayoutHandle{},
            sceneColorFormat, sceneDepthFormat));
        DUCT_TRY_ASSIGN(preparedOcean, oceanPass_.PrepareWorld(
                                           frame.view.worldId, frame.scene.ocean, view.camera,
                                           view.frameUniforms.inverseViewProjection,
                                           taa ? math::float2{2.F / renderWidth, 2.F / renderHeight}
                                               : math::float2{}));
        if (preparedOcean.nearPlane.medium != OceanViewSubmersion::Dry)
            DUCT_TRY(appendOceanSimulation());
    }
    const bool submerged = oceanEligible &&
                           preparedOcean.nearPlane.medium == OceanViewSubmersion::Wet &&
                           frame.scene.ocean.settings.debugView == scene::OceanDebugView::Final;
    const bool cameraMedium =
        !submerged &&
        ((view.frameUniforms.mediumFlags[0] | view.frameUniforms.mediumFlags[1]) != 0);
    view.frameUniforms.viewportOriginInvExtent = {0.0F, 0.0F,
                                                  1.0F / static_cast<float>(renderWidth),
                                                  1.0F / static_cast<float>(renderHeight)};
    if (cameraMedium) {
        view.frameUniforms.jitterUvAndProjection = {jitterUv.x, jitterUv.y,
                                                    view.fogGrid ? view.fogGrid->depthScale : 0.0F,
                                                    view.fogGrid ? view.fogGrid->distance : 0.0F};
        if (view.aerialParameters)
            DUCT_TRY(cameraMedium_.AppendAerial(builder, view.medium, frameResource,
                                                view.settings.outputId, *view.aerialParameters,
                                                skyReads, view.fogGrid.has_value()));
    }
    const bool hasProbePreviews =
        !view.reflectionProbePreviews.empty() || view.irradianceProbePreviewCount != 0;
    if (oceanEligible && frame.scene.ocean.settings.causticsStrength > 0.0F)
        view.frameUniforms.environmentFlags[3] |= kOceanDiffuseReceiver;
    const bool hasFollowingScenePass = hasTransparentPass || hasProbePreviews || oceanEligible;
    const bool hasOverlayPasses =
        !view.settings.captureReflectionRadiance && !overlayPasses_.empty();
    const bool sceneDepthMustStore = hasFollowingScenePass || preserveSceneDepth_ ||
                                     view.settings.requestSceneDepthReadback || cameraMedium;

    constexpr std::array kShadowMapNames{"shadow_map_cascade_0", "shadow_map_cascade_1",
                                         "shadow_map_cascade_2", "shadow_map_cascade_3"};
    if (view.csmEnabled) {
        for (std::uint32_t cascade = 0; cascade < kShadowCascadeCount; ++cascade) {
            const std::string suffix = std::to_string(cascade);
            DUCT_TRY_ASSIGN(
                view.shadowMaps[cascade],
                builder.CreateTexture(
                    {.width = kShadowMapSize,
                     .height = kShadowMapSize,
                     .usage =
                         rhi::TextureUsage::DepthStencilAttachment | rhi::TextureUsage::Sampled,
                     .format = rhi::Format::D32_SFloat,
                     .optimizedClearValue = rhi::TextureOptimizedClearValue{.depth = 1.0F},
                     .debugName = kShadowMapNames[cascade]}));
            const auto resource = view.shadowMaps[cascade];
            DUCT_TRY(builder.BeginPass(
                "shadow_depth_" + suffix + "/" + view.settings.outputId.value,
                frame_graph::PassType::Graphics,
                [this, &view, resource, cascade](frame_graph::ExecuteContext& ctx) -> Result<void> {
                    DUCT_TRY_ASSIGN(
                        auto texture,
                        ctx.ResolveTexture(resource, frame_graph::FrameAccessIntent::Write));
                    rhi::RenderingInfo info;
                    info.hasColor = false;
                    info.hasDepth = true;
                    info.renderWidth = info.renderHeight = kShadowMapSize;
                    info.transitionPolicy = rhi::RenderingTransitionPolicy::External;
                    info.depthAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
                    info.depthAttachment.target.texture = texture;
                    info.depthAttachment.format = rhi::Format::D32_SFloat;
                    info.depthAttachment.loadOp = rhi::LoadOp::Clear;
                    info.depthAttachment.storeOp = rhi::StoreOp::Store;
                    info.depthAttachment.clearDepth = 1.0F;
                    info.depthAttachment.finalState = rhi::ResourceState::DepthWrite;
                    DUCT_TRY(ctx.commandList.BeginRendering(info));
                    auto draw = [&]() -> Result<void> {
                        DUCT_TRY(ctx.commandList.SetViewport(
                            {0, 0, static_cast<float>(kShadowMapSize),
                             static_cast<float>(kShadowMapSize), 0, 1}));
                        DUCT_TRY(
                            ctx.commandList.SetScissor({0, 0, kShadowMapSize, kShadowMapSize}));
                        return view.casterGeometry->RecordShadow(
                            ctx.commandList, view.draws,
                            view.shadows.Cascades()[cascade].shadowMatrix, cascade);
                    }();
                    return EndRendering(ctx.commandList, std::move(draw));
                },
                {.owner = profiler::Owner::Scene, .displayName = "Shadow depth " + suffix}));
            if (HasFrameUploads()) {
                for (const auto index : view.draws.cascadeCasters[cascade]) {
                    DUCT_TRY(ReadDrawUploads(builder, view.draws.shadowCasters[index], true));
                }
            }
            if (HasMaskedShadowCasters(view.draws, view.draws.cascadeCasters[cascade]))
                DUCT_TRY(builder.Read(indexedMaterialRecords_, rhi::ResourceState::ShaderRead,
                                      frame_graph::FrameAccessStage::FragmentShader,
                                      frame_graph::FrameQueueIntent::Graphics));
            DUCT_TRY(builder.SetDepthAttachment(resource, rhi::LoadOp::Clear, rhi::StoreOp::Store));
        }
    }
    view.refractedShadowMap = frame_graph::kInvalidResourceHandle;
    if (view.refractedShadow) {
        constexpr std::uint32_t side = kRefractedShadowSize;
        constexpr std::uint32_t width = kRefractedShadowLevels * side;
        DUCT_TRY_ASSIGN(
            view.refractedShadowMap,
            builder.CreateTexture(
                {.width = width,
                 .height = side,
                 .usage = rhi::TextureUsage::DepthStencilAttachment | rhi::TextureUsage::Sampled,
                 .format = rhi::Format::D32_SFloat,
                 .optimizedClearValue = rhi::TextureOptimizedClearValue{.depth = 1.0F},
                 .debugName = "shadow_map_refracted"}));
        DUCT_TRY(builder.BeginPass(
            "shadow_depth_refracted/" + view.settings.outputId.value,
            frame_graph::PassType::Graphics,
            [&view,
             resource = view.refractedShadowMap](frame_graph::ExecuteContext& ctx) -> Result<void> {
                DUCT_TRY_ASSIGN(auto texture, ctx.ResolveTexture(
                                                  resource, frame_graph::FrameAccessIntent::Write));
                rhi::RenderingInfo info;
                info.hasColor = false;
                info.hasDepth = true;
                info.renderWidth = width;
                info.renderHeight = side;
                info.transitionPolicy = rhi::RenderingTransitionPolicy::External;
                info.depthAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
                info.depthAttachment.target.texture = texture;
                info.depthAttachment.format = rhi::Format::D32_SFloat;
                info.depthAttachment.loadOp = rhi::LoadOp::Clear;
                info.depthAttachment.storeOp = rhi::StoreOp::Store;
                info.depthAttachment.clearDepth = 1.0F;
                info.depthAttachment.finalState = rhi::ResourceState::DepthWrite;
                DUCT_TRY(ctx.commandList.BeginRendering(info));
                auto draw = [&]() -> Result<void> {
                    for (std::uint32_t level = 0; level < kRefractedShadowLevels; ++level) {
                        const auto x = level * side;
                        DUCT_TRY(ctx.commandList.SetViewport({static_cast<float>(x), 0,
                                                              static_cast<float>(side),
                                                              static_cast<float>(side), 0, 1}));
                        DUCT_TRY(ctx.commandList.SetScissor(
                            {static_cast<std::int32_t>(x), 0, side, side}));
                        DUCT_TRY(view.casterGeometry->RecordShadowFace(
                            ctx.commandList, view.draws, view.refractedShadow->clipFromWorld[level],
                            view.draws.refractedShadowCasters[level]));
                    }
                    return Result<void>::Ok();
                }();
                return EndRendering(ctx.commandList, std::move(draw));
            },
            {.owner = profiler::Owner::Scene, .displayName = "Shadow depth refracted"}));
        // Both lists ascend by prepared index; a caster in both levels is read once.
        static_assert(kRefractedShadowLevels == 2);
        std::vector<std::size_t> casters;
        std::ranges::set_union(view.draws.refractedShadowCasters[0],
                               view.draws.refractedShadowCasters[1], std::back_inserter(casters));
        if (HasFrameUploads()) {
            for (const auto index : casters)
                DUCT_TRY(ReadDrawUploads(builder, view.draws.shadowCasters[index], true));
        }
        if (HasMaskedShadowCasters(view.draws, casters))
            DUCT_TRY(builder.Read(indexedMaterialRecords_, rhi::ResourceState::ShaderRead,
                                  frame_graph::FrameAccessStage::FragmentShader,
                                  frame_graph::FrameQueueIntent::Graphics));
        DUCT_TRY(builder.SetDepthAttachment(view.refractedShadowMap, rhi::LoadOp::Clear,
                                            rhi::StoreOp::Store));
    }

    view.shadowMetadataBuffer = frame_graph::kInvalidResourceHandle;
    if (view.localShadowsEnabled) {
        DUCT_TRY_ASSIGN(view.shadowMetadataBuffer, materialBindings_->AppendShadowMetadata(
                                                       builder, view.settings.outputId,
                                                       frameResource, *view.localShadowMetadata));
    }
    const auto appendFog = [&]() -> Result<void> {
        if (!view.fogGrid || submerged)
            return Result<void>::Ok();
        namespace fg = frame_graph;
        constexpr auto readers = rhi::ShaderStageMask::Compute | rhi::ShaderStageMask::Fragment;
        auto& inputs = view.volumetricFog.inputs;
        inputs.cascades.fill(shadowFallbacks_.depth);
        if (view.csmEnabled)
            inputs.cascades = view.shadowMaps;
        inputs.atlas =
            view.localShadowsEnabled ? view.localShadowWorld->atlas : shadowFallbacks_.depth;
        inputs.shadowMetadata =
            view.localShadowsEnabled ? view.shadowMetadataBuffer : shadowFallbacks_.metadata;
        inputs.lightTable =
            lightTable != fg::kInvalidResourceHandle ? lightTable : shadowFallbacks_.metadata;
        inputs.ambient = view.environment.globalIrradiance;
        inputs.irradianceAtlases = irradianceAtlases;
        inputs.probeAtlases = {view.irradianceEnergy, view.irradianceGeometry, view.irradianceData};
        if (view.skyThisFrame.physical) {
            inputs.irradiance = skyReads.cubes[1];
        } else if (const auto uploaded = FindFrameUpload(inputs.ambient.texture);
                   uploaded != fg::kInvalidResourceHandle) {
            inputs.irradiance = uploaded;
        } else {
            DUCT_TRY_ASSIGN(const auto cube,
                            device_.rhiDevice->GetTextureInfo(inputs.ambient.texture));
            inputs.irradiance = builder.ImportTexture(
                "Fog environment irradiance", inputs.ambient.texture,
                {.width = cube.width,
                 .height = cube.height,
                 .mipLevels = cube.mipLevels,
                 .arrayLayers = cube.arrayLayers,
                 .dimension = cube.dimension,
                 .usage = cube.usage,
                 .format = cube.format,
                 .initialState = rhi::ResourceState::ShaderRead,
                 .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                 .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                 .outputKind = fg::FrameOutputKind::Offscreen,
                 .outputPolicy = fg::FrameOutputPolicy::SameFrame,
                 .initialShaderReadStages = readers,
                 .finalShaderReadStages = readers});
        }
        view.fogSample.serial = frameResource.frameSerial;
        auto token =
            view.lastSubmission.value_or(device_.rhiDevice->LastSubmittedRetirementToken());
        if (view.volumetricFog.allocated && *view.volumetricFog.allocated != *view.fogGrid &&
            !token.IsValid()) {
            DUCT_TRY_ASSIGN(token, device_.rhiDevice->IssueCompletedRetirementToken(
                                       rhi::GpuQueueClass::Graphics, "froxel_resize"));
        }
        DUCT_TRY_ASSIGN(view.medium.frame.froxel,
                        fogPass_.Append(builder, view.volumetricFog, *view.fogGrid, view.fogSample,
                                        historyContext.cameraCut, view.settings.outputId,
                                        frameResource, token));
        return Result<void>::Ok();
    };
    if (!asyncClusters)
        DUCT_TRY(appendFog());
    const auto readShadows = [&]() -> Result<void> {
        if (!view.shadowsEnabled)
            return Result<void>::Ok();
        const auto read = [&](frame_graph::ResourceHandle resource) {
            return builder.Read(resource, rhi::ResourceState::ShaderRead,
                                frame_graph::FrameAccessStage::FragmentShader,
                                frame_graph::FrameQueueIntent::Graphics);
        };
        if (view.csmEnabled) {
            for (auto resource : view.shadowMaps)
                DUCT_TRY(read(resource));
        }
        if (view.refractedShadowMap != frame_graph::kInvalidResourceHandle)
            DUCT_TRY(read(view.refractedShadowMap));
        if (!view.csmEnabled || !view.localShadowsEnabled ||
            view.refractedShadowMap == frame_graph::kInvalidResourceHandle)
            DUCT_TRY(read(shadowFallbacks_.depth));
        if (view.localShadowsEnabled) {
            DUCT_TRY(read(view.localShadowWorld->atlas));
            return read(view.shadowMetadataBuffer);
        }
        return read(shadowFallbacks_.metadata);
    };

    const auto sceneViewNormal = view.targets.PublishedSceneViewNormal();
    if (sceneViewNormal) {
        const auto normal = sceneViewNormal->resource;
        DUCT_TRY(builder.BeginPass(
            "scene_depth_normal/" + view.settings.outputId.value, frame_graph::PassType::Graphics,
            [&view, normal, sceneDepthResource, sceneDepthFormat, renderWidth,
             renderHeight](frame_graph::ExecuteContext& ctx) -> Result<void> {
                DUCT_TRY_ASSIGN(auto color,
                                ctx.ResolveTexture(normal, frame_graph::FrameAccessIntent::Write));
                DUCT_TRY_ASSIGN(
                    auto depth,
                    ctx.ResolveTexture(sceneDepthResource, frame_graph::FrameAccessIntent::Write));
                rhi::RenderingInfo info;
                info.renderWidth = renderWidth;
                info.renderHeight = renderHeight;
                info.transitionPolicy = rhi::RenderingTransitionPolicy::External;
                info.colorAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
                info.colorAttachment.target.texture = color;
                info.colorAttachment.format = kSceneViewNormalFormat;
                info.colorAttachment.clearColor = kSceneViewNormalClear;
                info.colorAttachment.finalState = rhi::ResourceState::ColorAttachment;
                info.hasDepth = true;
                info.depthAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
                info.depthAttachment.target.texture = depth;
                info.depthAttachment.format = sceneDepthFormat;
                info.depthAttachment.loadOp = rhi::LoadOp::Clear;
                info.depthAttachment.storeOp = rhi::StoreOp::Store;
                info.depthAttachment.clearDepth = 1.0F;
                info.depthAttachment.finalState = rhi::ResourceState::DepthWrite;
                DUCT_TRY(ctx.commandList.BeginRendering(info));
                auto draw = [&]() -> Result<void> {
                    DUCT_TRY(ctx.commandList.SetViewport({0, 0, static_cast<float>(renderWidth),
                                                          static_cast<float>(renderHeight), 0, 1}));
                    DUCT_TRY(ctx.commandList.SetScissor({0, 0, renderWidth, renderHeight}));
                    return view.geometry->RecordDepthNormal(
                        ctx.commandList, view.draws, view.geometryFrameBindGroup,
                        view.camera.viewMatrix, view.shadowsEnabled);
                }();
                return EndRendering(ctx.commandList, std::move(draw));
            },
            {.displayName = "Scene depth and view normals"}));
        if (HasFrameUploads()) {
            DUCT_TRY(ReadFrameUpload(builder, view.draws.lightmap.rectangles,
                                     rhi::ResourceState::VertexBuffer,
                                     frame_graph::FrameAccessStage::VertexShader));
            for (const auto* list : {&view.draws.opaque, &view.draws.alphaTest}) {
                for (const auto& draw : *list) {
                    DUCT_TRY(ReadDrawUploads(builder, draw, true));
                }
            }
        }
        if (!view.draws.alphaTest.empty())
            DUCT_TRY(builder.Read(indexedMaterialRecords_, rhi::ResourceState::ShaderRead,
                                  frame_graph::FrameAccessStage::FragmentShader,
                                  frame_graph::FrameQueueIntent::Graphics));
        DUCT_TRY(builder.SetColorAttachment(normal, rhi::LoadOp::Clear, rhi::StoreOp::Store));
        DUCT_TRY(builder.SetDepthAttachment(sceneDepthResource, rhi::LoadOp::Clear,
                                            rhi::StoreOp::Store));
    }
    if (asyncClusters)
        DUCT_TRY(appendFog());
    const auto& ao = frame.scene.environment.scene.ambientOcclusion;
    const bool activeAo = view.allowsScreenSpaceAo && sceneViewNormal && ao.enabled &&
                          ao.intensity > 0.0F && renderWidth && renderHeight;
    const bool enableMotion = sceneViewNormal && renderWidth && renderHeight &&
                              (taa || activeAo || view.settings.requestSceneMotionReadback);
    auto& gpu = *device_.gpuRuntime;
    const auto& shaders = *localShaderLibrary_;
    DUCT_TRY(temporal_.PrepareMotion(gpu, shaders, view.temporal,
                                     {.key = historyContext.key,
                                      .extent = {renderWidth, renderHeight},
                                      .unjitteredViewProjection = view.camera.viewProjectionMatrix,
                                      .view = view.camera.viewMatrix,
                                      .cameraPosition = view.camera.cameraPosition,
                                      .jitterUv = jitterUv,
                                      .valid = enableMotion},
                                     view.frameUniforms.viewProjection,
                                     view.frameUniforms.inverseViewProjection,
                                     historyContext.cameraCut, view.draws));
    DUCT_TRY(temporal_.AppendMotion(gpu, shaders, builder, view.temporal, frameResource,
                                    sceneDepthResource, sceneDepthFormat, indexedMaterialLayout_,
                                    view.draws.lightmap.hasBake, indexedMaterialRecords_,
                                    view.draws, view.settings.outputId.value, view.lastSubmission));
    if (HasFrameUploads() && view.temporal.pending.valid && !view.temporal.draws.empty()) {
        for (const auto* list : {&view.draws.opaque, &view.draws.alphaTest}) {
            for (const auto& draw : *list) {
                DUCT_TRY(ReadDrawUploads(builder, draw, true));
            }
        }
        if (!uploadedBuffers_.empty())
            DUCT_TRY(ReadFrameUpload(builder, view.draws.lightmap.rectangles,
                                     rhi::ResourceState::VertexBuffer,
                                     frame_graph::FrameAccessStage::VertexShader));
    }
    if (activeAo) {
        if (view.temporal.frame.aoHistory)
            view.temporal.pending.index = view.temporal.committed.index;
        DUCT_TRY_ASSIGN(const auto parameters,
                        BuildGtaoParameters(renderProjection, {renderWidth, renderHeight}, ao,
                                            view.settings.outputId.value,
                                            view.temporal.pending.index));
        DUCT_TRY(gtao_.Ensure(gpu, shaders));
        DUCT_TRY(gtao_.Append(builder, parameters, sceneDepthResource, sceneViewNormal->resource,
                              view.settings.outputId.value, view.gtaoFrame));
        DUCT_TRY(temporal_.AppendAo(gpu, shaders, builder, view.temporal, view.gtaoFrame,
                                    view.settings.outputId.value, view.lastSubmission));
        view.frameUniforms.environmentFlags[3] |= kHasScreenSpaceAO;
        view.screenVisibility = view.temporal.frame.ao;
    } else if (!view.gtaoSlots.empty()) {
        auto token = view.lastSubmission;
        if (!token) {
            DUCT_TRY_ASSIGN(token, device_.rhiDevice->IssueCompletedRetirementToken(
                                       rhi::GpuQueueClass::Graphics, "gtao_disable"));
        }
        DUCT_TRY(GtaoPass::Retire(*device_.gpuRuntime, view.gtaoSlots, *token));
        view.gtaoSlots.clear();
    }
    const auto& sun = frame.scene.lighting;
    const float fadeDistance = std::min(30.0F, sun.shadowDistance);
    const auto indirect = view.settings.indirectLightingView;
    const auto& solar = view.frameUniforms.lightDirectionIntensity;
    const auto& solarColor = view.frameUniforms.lightColorAmbient;
    const bool contact = sceneViewNormal && view.csmEnabled && sun.contactShadowLength > 0.0F &&
                         fadeDistance > 0.0F && solar.w > 0.0F &&
                         (solarColor.x > 0.0F || solarColor.y > 0.0F || solarColor.z > 0.0F) &&
                         renderWidth && renderHeight &&
                         (indirect == render::IndirectLightingView::Normal ||
                          indirect == render::IndirectLightingView::IndirectOff);
    if (contact) {
        const auto light = view.camera.viewMatrix * math::float4{solar.x, solar.y, solar.z, 0.0F};
        view.contactFrame.depth = sceneDepthResource;
        view.contactFrame.normal = sceneViewNormal->resource;
        view.contactFrame.ao = view.screenVisibility;
        DUCT_TRY(contactShadows_.Ensure(gpu, shaders));
        DUCT_TRY(contactShadows_.Append(
            builder, view.contactFrame, renderProjection, {renderWidth, renderHeight},
            math::Normalize(math::float3{light.x, light.y, light.z}), sun.contactShadowLength,
            fadeDistance, taa ? taaIndex : 0U, view.settings.outputId.value));
        view.screenVisibility = view.contactFrame.output;
        view.frameUniforms.environmentFlags[3] |= kHasContactShadows;
    } else if (!view.contactSlots.empty()) {
        auto token = view.lastSubmission;
        if (!token) {
            DUCT_TRY_ASSIGN(token, device_.rhiDevice->IssueCompletedRetirementToken(
                                       rhi::GpuQueueClass::Graphics, "contact_shadows_disable"));
        }
        DUCT_TRY(ContactShadowPass::Retire(gpu, view.contactSlots, *token));
        view.contactSlots.clear();
    }
    const auto readScreenVisibility = [&]() -> Result<void> {
        if (view.screenVisibility == frame_graph::kInvalidResourceHandle)
            return Result<void>::Ok();
        return builder.Read(view.screenVisibility, rhi::ResourceState::ShaderRead,
                            frame_graph::FrameAccessStage::FragmentShader,
                            frame_graph::FrameQueueIntent::Graphics);
    };
    const bool depthPrepassed = sceneViewNormal.has_value();
    auto scenePassResult = builder.BeginPass(
        "scene_color/" + view.settings.outputId.value, frame_graph::PassType::Graphics,
        [this, &view, opaqueClear, hasFollowingScenePass, sceneDepthMustStore, depthPrepassed,
         sceneColorResource, sceneDepthResource, sceneColorFormat, sceneDepthFormat, renderWidth,
         renderHeight](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto sceneColor =
                ctx.ResolveTexture(sceneColorResource, frame_graph::FrameAccessIntent::Write);
            if (sceneColor.IsErr()) {
                return duct::PropagateError(std::move(sceneColor).TakeError(),
                                            "Forward SceneColor resolve failed");
            }
            auto sceneDepth = ctx.ResolveTexture(
                sceneDepthResource, depthPrepassed ? frame_graph::FrameAccessIntent::Read
                                                   : frame_graph::FrameAccessIntent::Write);
            if (sceneDepth.IsErr()) {
                return duct::PropagateError(std::move(sceneDepth).TakeError(),
                                            "Forward SceneDepth resolve failed");
            }

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.colorAttachment.target.texture = sceneColor.Unwrap();
            renderingInfo.colorAttachment.format = sceneColorFormat;
            renderingInfo.colorAttachment.clearColor = opaqueClear;
            if (hasFollowingScenePass) {
                renderingInfo.colorAttachment.finalState = rhi::ResourceState::ColorAttachment;
            } else {
                auto sceneColorFinalState = ctx.ResolveAttachmentFinalState(sceneColorResource);
                if (sceneColorFinalState.IsErr()) {
                    return duct::PropagateError(std::move(sceneColorFinalState).TakeError(),
                                                "Forward SceneColor final state resolve failed");
                }
                renderingInfo.colorAttachment.finalState = sceneColorFinalState.Unwrap();
            }
            renderingInfo.renderWidth = renderWidth;
            renderingInfo.renderHeight = renderHeight;
            renderingInfo.hasDepth = true;
            renderingInfo.depthAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.depthAttachment.target.texture = sceneDepth.Unwrap();
            renderingInfo.depthAttachment.format = sceneDepthFormat;
            renderingInfo.depthAttachment.clearDepth = 1.0F;
            renderingInfo.depthAttachment.loadOp =
                depthPrepassed ? rhi::LoadOp::Load : rhi::LoadOp::Clear;
            renderingInfo.depthAttachment.storeOp =
                depthPrepassed
                    ? rhi::StoreOp::None
                    : (sceneDepthMustStore ? rhi::StoreOp::Store : rhi::StoreOp::DontCare);
            renderingInfo.depthAttachment.finalState =
                depthPrepassed ? rhi::ResourceState::DepthRead : rhi::ResourceState::DepthWrite;
            renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

            auto renderBegin = ctx.commandList.BeginRendering(renderingInfo);
            if (renderBegin.IsErr()) {
                return renderBegin;
            }

            rhi::Viewport viewport{
                0.0F, 0.0F, static_cast<float>(renderWidth), static_cast<float>(renderHeight),
                0.0F, 1.0F};
            auto vpSet = ctx.commandList.SetViewport(viewport);
            if (vpSet.IsErr()) {
                return EndRendering(ctx.commandList, vpSet);
            }
            rhi::ScissorRect scissor{0, 0, renderWidth, renderHeight};
            auto scSet = ctx.commandList.SetScissor(scissor);
            if (scSet.IsErr()) {
                return EndRendering(ctx.commandList, scSet);
            }

            if (const auto* wireframe = std::get_if<ViewWireframeShading>(&view.settings.shading)) {
                auto geometryDraw = view.geometry->RecordWireframe(
                    ctx.commandList, view.draws, view.frameBindGroup, wireframe->color);
                if (geometryDraw.IsErr()) {
                    return EndRendering(ctx.commandList, geometryDraw);
                }
                return EndRendering(ctx.commandList, Result<void>::Ok());
            }

            const auto& preparedEnvironment = view.environment;
            if (!preparedEnvironment.bindGroup.IsValid()) {
                return EndRendering(
                    ctx.commandList,
                    Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Forward environment bind group was not resolved before rendering",
                        duct::ErrorSubsystem::Rendering));
            }

            if (preparedEnvironment.drawSkybox) {
                auto skyDraw = view.skyThisFrame.physical
                                   ? physicalSky_.Record(ctx.commandList, view.physicalSky,
                                                         view.auxiliaryFrameBindGroup)
                                   : sky_->Record(ctx.commandList, view.auxiliaryFrameBindGroup,
                                                  preparedEnvironment.bindGroup);
                if (skyDraw.IsErr()) {
                    return EndRendering(ctx.commandList, skyDraw);
                }
            }

            auto geometryDraw = view.geometry->RecordOpaqueAndAlphaTest(
                ctx.commandList, view.draws, view.frameBindGroup, preparedEnvironment.bindGroup,
                view.shadowBindGroup);
            if (geometryDraw.IsErr()) {
                return EndRendering(ctx.commandList, geometryDraw);
            }
            return EndRendering(ctx.commandList, Result<void>::Ok());
        },
        {.displayName = "Scene color"});
    if (scenePassResult.IsErr()) {
        return scenePassResult;
    }
    if (HasFrameUploads()) {
        for (const auto* list : {&view.draws.opaque, &view.draws.alphaTest}) {
            for (const auto& draw : *list) {
                DUCT_TRY(ReadDrawUploads(builder, draw, false));
            }
        }
        DUCT_TRY(ReadShadedUploads(builder, view));
    }
    DUCT_TRY(readIrradiance(frame_graph::FrameAccessStage::FragmentShader));
    DUCT_TRY(readShadows());
    DUCT_TRY(skyReads.Declare(builder, view.environment.drawSkybox));
    if (hasOpaqueShading) {
        DUCT_TRY(readLightTable());
        DUCT_TRY(builder.Read(indexedMaterialRecords_, rhi::ResourceState::ShaderRead,
                              frame_graph::FrameAccessStage::FragmentShader,
                              frame_graph::FrameQueueIntent::Graphics));
    }
    auto sceneColorAttachment =
        builder.SetColorAttachment(sceneColorResource, rhi::LoadOp::Clear, rhi::StoreOp::Store);
    if (sceneColorAttachment.IsErr()) {
        return sceneColorAttachment;
    }
    DUCT_TRY(readScreenVisibility());
    if (sceneViewNormal) {
        DUCT_TRY(builder.Read(sceneViewNormal->resource, rhi::ResourceState::ShaderRead,
                              frame_graph::FrameAccessStage::FragmentShader,
                              frame_graph::FrameQueueIntent::Graphics));
        DUCT_TRY(builder.SetDepthReadAttachment(sceneDepthResource, rhi::LoadOp::Load,
                                                rhi::StoreOp::None));
    } else {
        DUCT_TRY(builder.SetDepthAttachment(sceneDepthResource, rhi::LoadOp::Clear,
                                            sceneDepthMustStore ? rhi::StoreOp::Store
                                                                : rhi::StoreOp::DontCare));
    }

    const auto outputClear =
        geometryDebug && preparedOcean.nearPlane.medium == OceanViewSubmersion::Dry
            ? std::optional{rhi::TextureOptimizedClearValue{.color = air}}
            : std::nullopt;
    auto effectiveSceneColor = *publishedSceneColor;
    if (cameraMedium) {
        view.medium.frame.color = sceneColorResource;
        view.medium.frame.depth = sceneDepthResource;
        view.medium.frame.normal = sceneViewNormal->resource;
        DUCT_TRY(cameraMedium_.AppendComposite(builder, view.medium, frameResource,
                                               view.settings.outputId, extent, outputClear));
        DUCT_TRY(ReadFrameUpload(builder, view.medium.zero,
                                 frame_graph::FrameAccessStage::FragmentShader));
        effectiveSceneColor.texture.resource = view.medium.frame.composed;
    }
    std::optional<LightShaftSun> shaftSun;
    math::float3 viewDirection{};
    const auto energy = math::float3{solarColor.x, solarColor.y, solarColor.z} * solar.w;
    if (!submerged && sceneViewNormal && indirect == render::IndirectLightingView::Normal &&
        view.camera.hasActiveCamera && view.environment.drawSkybox && sun.hasDirectionalLight &&
        sun.lightShaftIntensity > 0.0F && (energy.x > 0.0F || energy.y > 0.0F || energy.z > 0.0F)) {
        // A published normal prepass already excludes debug shading and both probe captures.
        const auto light = view.camera.viewMatrix * math::float4{solar.x, solar.y, solar.z, 0.0F};
        viewDirection = {light.x, light.y, light.z};
        shaftSun = ProjectLightShaftSun(renderProjection, viewDirection);
    }
    const auto appendReceivers =
        [&](frame_graph::ResourceHandle destination) -> Result<OceanDrawBatch> {
        const auto& light = frame.scene.lighting;
        return oceanPass_.AppendReceivers(
            preparedOcean, builder, frame.view.worldId, view.settings.outputId.value,
            *context.frameResource, frame.scene.ocean, view.camera, renderHeight,
            view.environment.maxPrefilterLod, skyReads, view.environment.drawSkybox,
            view.settings.clearColor,
            {sceneColorResource, sceneDepthResource,
             sceneViewNormal ? sceneViewNormal->resource : frame_graph::kInvalidResourceHandle,
             destination, renderWidth, renderHeight, sceneColorFormat,
             view.frameUniforms.inverseViewProjection,
             light.hasDirectionalLight && light.intensity > 0.0F ? 0.5F * light.angularDiameter
                                                                 : 0.0F,
             view.frameUniforms.viewProjection, view.oceanFrameBindGroup,
             view.sceneViewNormalFallback});
    };
    std::optional<OceanDrawBatch> earlyOcean;
    if (shaftSun && oceanEligible && preparedOcean.nearPlane.medium == OceanViewSubmersion::Mixed &&
        frame.scene.ocean.settings.debugView == scene::OceanDebugView::Final) {
        DUCT_TRY_ASSIGN(earlyOcean, appendReceivers(frame_graph::kInvalidResourceHandle));
    }
    if (shaftSun) {
        auto& shafts = view.lightShaftFrame;
        shafts.input = effectiveSceneColor.texture.resource;
        shafts.depth = sceneDepthResource;
        shafts.normal = sceneViewNormal->resource;
        shafts.coverage = earlyOcean ? earlyOcean->receivers.boundary.coverage
                                     : frame_graph::kInvalidResourceHandle;
        DUCT_TRY(lightShafts_.Ensure(gpu, shaders,
                                     shafts.coverage != frame_graph::kInvalidResourceHandle));
        DUCT_TRY(lightShafts_.Append(builder, shafts, renderProjection, extent, *shaftSun,
                                     viewDirection, energy, sun.lightShaftIntensity,
                                     view.settings.outputId.value, outputClear));
        effectiveSceneColor.texture.resource = shafts.output;
    } else if (!view.lightShaftSlots.empty()) {
        auto token = view.lastSubmission;
        if (!token) {
            DUCT_TRY_ASSIGN(token, device_.rhiDevice->IssueCompletedRetirementToken(
                                       rhi::GpuQueueClass::Graphics, "light_shafts_disable"));
        }
        DUCT_TRY(LightShaftPass::Retire(gpu, view.lightShaftSlots, *token));
        view.lightShaftSlots.clear();
    }
    if (submerged) {
        DUCT_TRY_ASSIGN(effectiveSceneColor.texture.resource,
                        builder.CreateTexture({.width = renderWidth,
                                               .height = renderHeight,
                                               .usage = rhi::TextureUsage::ColorAttachment |
                                                        rhi::TextureUsage::Sampled |
                                                        rhi::TextureUsage::TransferSrc,
                                               .format = sceneColorFormat,
                                               .debugName = "OceanMediumColor"}));
    }
    const auto composedResource = effectiveSceneColor.texture.resource;

    const auto appendLayer = [&](std::string_view name, std::string_view label, auto record,
                                 bool irradiance = false,
                                 const OceanDrawBatch* ocean = nullptr) -> Result<void> {
        const bool clearAir = ocean && outputClear.has_value();
        const auto load = submerged && ocean && name == "ocean_surface" ? rhi::LoadOp::DontCare
                          : clearAir                                    ? rhi::LoadOp::Clear
                                                                        : rhi::LoadOp::Load;

        DUCT_TRY(builder.BeginPass(
            std::string(name) + "/" + view.settings.outputId.value, frame_graph::PassType::Graphics,
            [record, load, air, composedResource, sceneDepthResource, sceneColorFormat,
             sceneDepthFormat, renderWidth,
             renderHeight](frame_graph::ExecuteContext& ctx) -> Result<void> {
                DUCT_TRY_ASSIGN(
                    auto color,
                    ctx.ResolveTexture(composedResource, frame_graph::FrameAccessIntent::Write));
                DUCT_TRY_ASSIGN(
                    auto depth,
                    ctx.ResolveTexture(sceneDepthResource, frame_graph::FrameAccessIntent::Write));
                DUCT_TRY_ASSIGN(auto colorFinal, ctx.ResolveAttachmentFinalState(composedResource));
                rhi::RenderingInfo info;
                info.colorAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
                info.colorAttachment.target.texture = color;
                info.colorAttachment.format = sceneColorFormat;
                info.colorAttachment.loadOp = load;
                info.colorAttachment.clearColor = air;
                info.colorAttachment.storeOp = rhi::StoreOp::Store;
                info.colorAttachment.finalState = colorFinal;
                info.renderWidth = renderWidth;
                info.renderHeight = renderHeight;
                info.hasDepth = true;
                info.depthAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
                info.depthAttachment.target.texture = depth;
                info.depthAttachment.format = sceneDepthFormat;
                info.depthAttachment.loadOp = rhi::LoadOp::Load;
                info.depthAttachment.storeOp = rhi::StoreOp::Store;
                info.depthAttachment.finalState = rhi::ResourceState::DepthWrite;
                info.transitionPolicy = rhi::RenderingTransitionPolicy::External;
                DUCT_TRY(ctx.commandList.BeginRendering(info));
                auto draw = [&]() -> Result<void> {
                    DUCT_TRY(ctx.commandList.SetViewport({0, 0, static_cast<float>(renderWidth),
                                                          static_cast<float>(renderHeight), 0, 1}));
                    DUCT_TRY(ctx.commandList.SetScissor({0, 0, renderWidth, renderHeight}));
                    return record(ctx.commandList);
                }();
                return EndRendering(ctx.commandList, std::move(draw));
            },
            {.displayName = std::string(label)}));
        if (ocean) {
            using enum frame_graph::FrameAccessStage;
            constexpr auto graphics = frame_graph::FrameQueueIntent::Graphics;
            DUCT_TRY(builder.Read(ocean->displacement, rhi::ResourceState::ShaderRead,
                                  VertexAndFragmentShader, graphics));
            DUCT_TRY(builder.Read(ocean->slope, rhi::ResourceState::ShaderRead, FragmentShader,
                                  graphics));
            DUCT_TRY(builder.Read(ocean->derivatives, rhi::ResourceState::ShaderRead,
                                  FragmentShader, graphics));
            DUCT_TRY(builder.Read(ocean->foam, rhi::ResourceState::ShaderRead, FragmentShader,
                                  graphics));
            DUCT_TRY(builder.Read(ocean->detail, rhi::ResourceState::ShaderRead,
                                  frame_graph::FrameAccessStage::FragmentShader,
                                  frame_graph::FrameQueueIntent::Graphics));
            DUCT_TRY(builder.Read(ocean->capillarySlope, rhi::ResourceState::ShaderRead,
                                  FragmentShader, graphics));
            DUCT_TRY(builder.Read(ocean->capillaryMoments, rhi::ResourceState::ShaderRead,
                                  FragmentShader, graphics));
            for (const auto visibility : {ocean->macroSun, ocean->macroSky})
                if (visibility != frame_graph::kInvalidResourceHandle)
                    DUCT_TRY(builder.Read(visibility, rhi::ResourceState::ShaderRead,
                                          FragmentShader, graphics));
            const auto& boundary = ocean->receivers.boundary;
            if (boundary.display.IsValid() || ocean->receivers.medium.IsValid()) {
                for (auto h : {boundary.coverage, boundary.tag, boundary.depth,
                               (ocean->count || ocean->receivers.medium.IsValid())
                                   ? frame_graph::kInvalidResourceHandle
                                   : ocean->receivers.depth})
                    if (h != frame_graph::kInvalidResourceHandle)
                        DUCT_TRY(builder.Read(h, rhi::ResourceState::ShaderRead, FragmentShader,
                                              graphics));
            }
            if (ocean->receivers.medium.IsValid())
                DUCT_TRY(builder.Read(ocean->receivers.hiz, rhi::ResourceState::ShaderRead,
                                      FragmentShader, graphics));
            if (ocean->count != 0 || ocean->receivers.medium.IsValid()) {
                const auto& receivers = ocean->receivers;
                for (const auto input :
                     {receivers.color, receivers.depth, receivers.normal, receivers.ssrResolved})
                    if (input != frame_graph::kInvalidResourceHandle)
                        DUCT_TRY(builder.Read(input, rhi::ResourceState::ShaderRead, FragmentShader,
                                              graphics));
            }
            if (ocean->count != 0)
                DUCT_TRY(builder.Read(ocean->patches, rhi::ResourceState::ShaderRead, VertexShader,
                                      graphics));
            if (ocean->count != 0 && view.csmEnabled)
                DUCT_TRY(readShadows());
            DUCT_TRY(skyReads.Declare(builder, true));
            DUCT_TRY(view.medium.frame.ReadAerial(builder, FragmentShader));
            if (HasFrameUploads())
                DUCT_TRY(ReadShadedUploads(builder, view));
        } else if (irradiance) {
            DUCT_TRY(readIrradiance(frame_graph::FrameAccessStage::VertexShader));
        } else if (!uploadedTextures_.empty()) {
            for (const auto& draw : view.reflectionProbePreviews) {
                DUCT_TRY(ReadFrameUpload(builder, draw.image.texture,
                                         frame_graph::FrameAccessStage::FragmentShader));
            }
        }
        DUCT_TRY(builder.SetColorAttachment(composedResource, load, rhi::StoreOp::Store));
        DUCT_TRY(
            builder.SetDepthAttachment(sceneDepthResource, rhi::LoadOp::Load, rhi::StoreOp::Store));
        return Result<void>::Ok();
    };
    view.drawsOcean = false;
    view.oceanReceivers = {};
    if (oceanEligible) {
        if (preparedOcean.nearPlane.medium == OceanViewSubmersion::Dry)
            DUCT_TRY(appendOceanSimulation());
        if (!earlyOcean) {
            DUCT_TRY_ASSIGN(earlyOcean, appendReceivers(composedResource));
        }
        const auto& ocean = *earlyOcean;
        // Shadow uniforms upload after assembly; opaque receivers read the same spread.
        view.shadowUniforms.underwater.z = ocean.waveSlope;
        view.oceanReceivers = ocean.receivers;
        view.drawsOcean = ocean.count != 0 || ocean.horizon ||
                          ocean.receivers.boundary.display.IsValid() ||
                          ocean.receivers.medium.IsValid();
        if (view.drawsOcean)
            DUCT_TRY(appendLayer(
                "ocean_surface", "Ocean",
                [this, &view, ocean](rhi::CommandList& commands) {
                    return oceanPass_.Record(commands, ocean, view.medium.frame.Volumetric(),
                                             view.oceanFrameBindGroup, view.environment.bindGroup,
                                             view.csmEnabled ? view.shadowBindGroup
                                                             : rhi::BindGroupHandle{});
                },
                false, &ocean));
    }

    if (earlyOcean && earlyOcean->receivers.medium.IsValid()) {
        DUCT_TRY(appendLayer(
            "ocean_medium", "Ocean medium",
            [this, &view, ocean = *earlyOcean](rhi::CommandList& commands) {
                return oceanPass_.RecordMedium(commands, ocean, view.oceanFrameBindGroup,
                                               view.environment.bindGroup);
            },
            false, &*earlyOcean));
    }
    if (!view.reflectionProbePreviews.empty())
        DUCT_TRY(appendLayer("reflection_probe_previews", "Reflection probe previews",
                             [this, &view](rhi::CommandList& commands) {
                                 return reflectionProbePreviews_->Record(
                                     commands, view.auxiliaryFrameBindGroup,
                                     view.reflectionProbePreviews);
                             }));
    if (view.irradianceProbePreviewCount != 0)
        DUCT_TRY(appendLayer(
            "irradiance_probe_previews", "Irradiance probe previews",
            [this, &view](rhi::CommandList& commands) {
                return irradianceProbePreviews_->Record(commands, view.auxiliaryFrameBindGroup,
                                                        view.irradianceProbePreviewCount);
            },
            true));

    if (hasTransparentPass) {
        if (view.oceanReceivers.medium.IsValid()) {
            DUCT_TRY_ASSIGN(auto layout, materialBindings_->WaterFrameLayout(
                                             shaders, !view.lightInput.prefix.empty(),
                                             view.draws.lightmap.hasBake));
            DUCT_TRY(view.geometry->PrepareWaterTransparent(view.draws, layout, view.shadowsEnabled,
                                                            view.medium.frame.Volumetric()));
        }
        auto transparentPassResult = builder.BeginPass(
            "scene_transparent/" + view.settings.outputId.value, frame_graph::PassType::Graphics,
            [this, &view, composedResource, sceneDepthResource, sceneColorFormat, sceneDepthFormat,
             renderWidth, renderHeight](frame_graph::ExecuteContext& ctx) -> Result<void> {
                auto sceneColor =
                    ctx.ResolveTexture(composedResource, frame_graph::FrameAccessIntent::Write);
                if (sceneColor.IsErr()) {
                    return duct::PropagateError(std::move(sceneColor).TakeError(),
                                                "Forward transparent SceneColor resolve failed");
                }
                auto sceneDepth =
                    ctx.ResolveTexture(sceneDepthResource, frame_graph::FrameAccessIntent::Read);
                if (sceneDepth.IsErr()) {
                    return duct::PropagateError(std::move(sceneDepth).TakeError(),
                                                "Forward transparent SceneDepth resolve failed");
                }

                rhi::RenderingInfo renderingInfo;
                renderingInfo.colorAttachment.target.kind =
                    rhi::RenderingAttachmentTargetKind::Texture;
                renderingInfo.colorAttachment.target.texture = sceneColor.Unwrap();
                renderingInfo.colorAttachment.format = sceneColorFormat;
                renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Load;
                renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
                auto sceneColorFinalState = ctx.ResolveAttachmentFinalState(composedResource);
                if (sceneColorFinalState.IsErr()) {
                    return duct::PropagateError(
                        std::move(sceneColorFinalState).TakeError(),
                        "Forward transparent SceneColor final state resolve failed");
                }
                renderingInfo.colorAttachment.finalState = sceneColorFinalState.Unwrap();
                renderingInfo.renderWidth = renderWidth;
                renderingInfo.renderHeight = renderHeight;
                renderingInfo.hasDepth = true;
                renderingInfo.depthAttachment.target.kind =
                    rhi::RenderingAttachmentTargetKind::Texture;
                renderingInfo.depthAttachment.target.texture = sceneDepth.Unwrap();
                renderingInfo.depthAttachment.format = sceneDepthFormat;
                renderingInfo.depthAttachment.loadOp = rhi::LoadOp::Load;
                renderingInfo.depthAttachment.storeOp = rhi::StoreOp::None;
                renderingInfo.depthAttachment.finalState = rhi::ResourceState::DepthRead;
                renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

                auto renderBegin = ctx.commandList.BeginRendering(renderingInfo);
                if (renderBegin.IsErr()) {
                    return renderBegin;
                }

                rhi::Viewport viewport{
                    0.0F, 0.0F, static_cast<float>(renderWidth), static_cast<float>(renderHeight),
                    0.0F, 1.0F};
                auto vpSet = ctx.commandList.SetViewport(viewport);
                if (vpSet.IsErr()) {
                    return EndRendering(ctx.commandList, vpSet);
                }
                rhi::ScissorRect scissor{0, 0, renderWidth, renderHeight};
                auto scSet = ctx.commandList.SetScissor(scissor);
                if (scSet.IsErr()) {
                    return EndRendering(ctx.commandList, scSet);
                }

                const auto& preparedEnvironment = view.environment;
                if (!preparedEnvironment.bindGroup.IsValid()) {
                    return EndRendering(
                        ctx.commandList,
                        Result<void>::Err(
                            ErrorCode::InvalidData,
                            "Forward environment bind group was not resolved before transparent "
                            "rendering",
                            duct::ErrorSubsystem::Rendering));
                }

                auto transparentDraw = view.geometry->RecordTransparent(
                    ctx.commandList, view.draws,
                    view.transparentFrameBindGroup.IsValid() ? view.transparentFrameBindGroup
                                                             : view.frameBindGroup,
                    preparedEnvironment.bindGroup, view.shadowBindGroup,
                    view.oceanReceivers.medium.IsValid());
                if (transparentDraw.IsErr()) {
                    return EndRendering(ctx.commandList, transparentDraw);
                }
                return EndRendering(ctx.commandList, Result<void>::Ok());
            },
            {.displayName = "Transparent"});
        if (transparentPassResult.IsErr()) {
            return transparentPassResult;
        }
        if (HasFrameUploads()) {
            for (const auto& draw : view.draws.transparent) {
                DUCT_TRY(ReadDrawUploads(builder, draw, false));
            }
            DUCT_TRY(ReadShadedUploads(builder, view));
        }
        DUCT_TRY(readIrradiance(frame_graph::FrameAccessStage::FragmentShader));
        DUCT_TRY(readLightTable());
        DUCT_TRY(builder.Read(indexedMaterialRecords_, rhi::ResourceState::ShaderRead,
                              frame_graph::FrameAccessStage::FragmentShader,
                              frame_graph::FrameQueueIntent::Graphics));
        DUCT_TRY(skyReads.Declare(builder, false));
        DUCT_TRY(readShadows());
        if (view.oceanReceivers.medium.IsValid()) {
            for (auto h : {earlyOcean->displacement, view.oceanReceivers.boundary.coverage,
                           view.oceanReceivers.boundary.depth})
                if (h != frame_graph::kInvalidResourceHandle)
                    DUCT_TRY(builder.Read(h, rhi::ResourceState::ShaderRead,
                                          frame_graph::FrameAccessStage::FragmentShader,
                                          frame_graph::FrameQueueIntent::Graphics));
        }
        auto transparentColorAttachment =
            builder.SetColorAttachment(composedResource, rhi::LoadOp::Load, rhi::StoreOp::Store);
        if (transparentColorAttachment.IsErr()) {
            return transparentColorAttachment;
        }
        auto transparentDepthAttachment = builder.SetDepthReadAttachment(
            sceneDepthResource, rhi::LoadOp::Load, rhi::StoreOp::None);
        if (transparentDepthAttachment.IsErr()) {
            return transparentDepthAttachment;
        }
        DUCT_TRY(
            view.medium.frame.ReadAerial(builder, frame_graph::FrameAccessStage::FragmentShader));
        if (!view.medium.frame.Active())
            DUCT_TRY(readScreenVisibility());
    }

    DUCT_TRY_ASSIGN(
        auto boundaryHistory,
        oceanPass_.AppendHistory(
            builder, view.settings.outputId, extent, historyContext, graphIdentity.frameSerial,
            taa && earlyOcean && earlyOcean->receivers.medium.IsValid() ? &*earlyOcean : nullptr,
            view.oceanFrameBindGroup, view.environment.bindGroup));
    if (taa) {
        DUCT_TRY_ASSIGN(effectiveSceneColor,
                        postChain_.AppendTaa(
                            context.frameGraph, effectiveSceneColor, *publishedSceneDepth,
                            view.temporal.frame.motion, frameResource, historyContext,
                            frameSettings_->temporalAntiAliasing.taaSharpness, boundaryHistory));
    }
    view.postColor = effectiveSceneColor.texture.resource;

    std::optional<render::ObjectMaskBindings> producedObjectMask;
    if (objectMaskPass_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Forward object mask pass is not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!frameSettings_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Forward frame graph build requires this-frame settings",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto maskBuild = objectMaskPass_->Build(IndexedObjectMaskBuildDesc{
        .frameGraph = &context.frameGraph,
        .identity = graphIdentity,
        .extent = {.width = renderWidth, .height = renderHeight},
        .viewProjection = view.camera.viewProjectionMatrix,
        .preparedGeometry = view.draws.geometry,
        .request = view.settings.objectMask,
    });
    if (maskBuild.IsErr()) {
        frameDiagnostics_.objectMask = {};
        return duct::PropagateError(std::move(maskBuild).TakeError(),
                                    "Forward indexed object mask failed");
    }
    producedObjectMask = std::move(maskBuild).Unwrap();
    const auto maskDiagnostics = objectMaskPass_->FrameDiagnostics();
    frameDiagnostics_.objectMask.requestedEntityCount += maskDiagnostics.requestedEntityCount;
    frameDiagnostics_.objectMask.selectedOpaqueStaticMeshCount +=
        maskDiagnostics.selectedOpaqueStaticMeshCount;
    if (!producedObjectMask->valid) {
        producedObjectMask.reset();
    } else if (!uploadedBuffers_.empty()) {
        for (const auto& record : view.draws.geometry) {
            if (record.kind != IndexedGeometryKind::StaticMesh ||
                record.coverage != IndexedGeometryCoverage::Opaque ||
                std::ranges::find(view.settings.objectMask.selectedSceneEntityIds,
                                  record.sourceSceneEntity) ==
                    view.settings.objectMask.selectedSceneEntityIds.end()) {
                continue;
            }
            DUCT_TRY(ReadFrameUpload(builder, record.vertexBuffer, rhi::ResourceState::VertexBuffer,
                                     frame_graph::FrameAccessStage::VertexShader));
            DUCT_TRY(ReadFrameUpload(builder, record.indexBuffer, rhi::ResourceState::IndexBuffer,
                                     frame_graph::FrameAccessStage::VertexShader));
        }
    }

    const bool displayTransform =
        view.settings.indirectLightingView != render::IndirectLightingView::AOOnly;
    float exposure = 1.0F;
    auto exposureBuffer = frame_graph::kInvalidResourceHandle;
    if (displayTransform && !view.settings.captureReflectionRadiance) {
        const auto& authored = frame.scene.environment.scene.exposure;
        if (authored.exposureMode == scene::ExposureMode::Manual) {
            postChain_.ObserveManual(view.settings.outputId);
            exposure = scene::ComputeExposureMultiplier(authored.manualEV, authored.compensationEV);
        } else if (view.camera.hasActiveCamera) {
            const bool frozen = !view.settings.reflectionProbePreviews.empty() ||
                                !view.settings.irradianceProbePreview.IsNull();
            DUCT_TRY_ASSIGN(
                exposureBuffer,
                postChain_.AppendExposure(
                    context.frameGraph, effectiveSceneColor, frameResource,
                    frame.view.exposureContext, frozen,
                    {.minEV = authored.minEV,
                     .maxEV = authored.maxEV,
                     .compensationEV = authored.compensationEV,
                     .dt = frameSettings_->deltaSeconds,
                     .speedUp = authored.speedUp,
                     .speedDown = authored.speedDown,
                     .lowBP = scene::ExposurePercentToBasisPoints(authored.lowPercent),
                     .highBP = scene::ExposurePercentToBasisPoints(authored.highPercent)}));
        }
    }

    auto displayColorResult =
        view.targets.ImportDisplayOutput(builder, graphIdentity, frameResource, primaryTarget);
    if (displayColorResult.IsErr()) {
        view.targets.ClearPublishedGraphBindings();
        return Result<void>::Err(std::move(displayColorResult).TakeError());
    }
    const auto displayColor = displayColorResult.Unwrap();
    auto tonemapResult =
        postChain_.Build(context.frameGraph, effectiveSceneColor, displayColor, displayTransform,
                         exposure, frameResource.frameSlot, exposureBuffer, view.bloom);
    if (tonemapResult.IsErr()) {
        view.targets.ClearPublishedGraphBindings();
        return Result<void>::Err(std::move(tonemapResult).TakeError());
    }
    view.targets.NotePendingDisplayContent();
    if (hasOverlayPasses) {
        render::OverlayFrameContext overlayContext{
            .frameGraph = context.frameGraph,
            .expectedIdentity = graphIdentity,
            .sceneDepth = publishedSceneDepth,
            .displayColor = displayColor,
            .objectMask = producedObjectMask,
            .frameSlot = frameResource.frameSlot,
            .framesInFlight = frameResource.framesInFlight,
            .viewIndex = static_cast<std::uint32_t>(
                std::find(activeViews_.begin(), activeViews_.end(), &view) - activeViews_.begin()),
            .viewCount = static_cast<std::uint32_t>(activeViews_.size()),
            .viewMatrix = view.camera.viewMatrix,
            .projectionMatrix = view.camera.projectionMatrix,
            .viewProjectionMatrix = view.camera.viewProjectionMatrix,
            .cameraPosition = view.camera.cameraPosition,
            .sceneDepthJitterUv = jitterUv,
        };
        for (const auto& overlay : overlayPasses_) {
            DUCT_TRY(context.frameGraph.RetainExecutionOwner(overlay.pass));
            DUCT_TRY(overlay.pass->Build(overlayContext),
                     "Forward overlay pass '" + overlay.id + "' failed");
        }
    }
    return Result<void>::Ok();
}

auto PipelineInstance::AppendLocalShadowAtlas(frame_graph::Graph& graph, render::WorldId id,
                                              const std::shared_ptr<LocalShadowWorldFrame>& world)
    -> Result<void> {
    auto& builder = graph.GetBuilder();
    constexpr auto usage = rhi::TextureUsage::DepthStencilAttachment | rhi::TextureUsage::Sampled |
                           rhi::TextureUsage::TransferSrc;
    constexpr auto clear = rhi::TextureOptimizedClearValue{.depth = 1.0F};
    frame_graph::TextureDesc desc{.width = kLocalShadowAtlasSize,
                                  .height = kLocalShadowAtlasSize,
                                  .usage = usage,
                                  .format = rhi::Format::D32_SFloat,
                                  .optimizedClearValue = clear,
                                  .debugName = "local_shadow_atlas"};
    const auto& capture = world->capture;
    auto load = rhi::LoadOp::Clear;
    std::uint32_t skip = 0, count = world->plan.stats.drawnFaces;
    if (capture) {
        if (!capture->atlas.IsValid()) {
            DUCT_ASSERT(world->casterView, "Prepare the capture atlas before sampling it");
            DUCT_TRY_ASSIGN(capture->atlas, device_.gpuRuntime->CreateTexture(
                                                {.width = kLocalShadowAtlasSize,
                                                 .height = kLocalShadowAtlasSize,
                                                 .format = rhi::Format::D32_SFloat,
                                                 .usage = usage,
                                                 .optimizedClearValue = clear,
                                                 .debugName = "reflection_local_shadow_atlas"}));
            const auto& limits = device_.rhiDevice->GetFeatureProfile().limits;
            if (limits.timestampQueries && limits.timestampValidBits &&
                limits.timestampPeriodNs > 0) {
                DUCT_TRY_ASSIGN(capture->timer,
                                device_.rhiDevice->CreateTimestampQueryPool(
                                    {.count = 2, .debugName = "reflection_local_shadow_prep"}));
            }
        }
        // A capture export ends in ShaderRead. This also gives consecutive Load/Store batches
        // an explicit read-to-depth transition, rather than relying on a same-layout barrier.
        desc.initialState =
            capture->atlasInitialized ? rhi::ResourceState::ShaderRead : rhi::ResourceState::Common;
        desc.importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner;
        desc.lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent;
        desc.outputKind = frame_graph::FrameOutputKind::Capture;
        desc.outputPolicy = frame_graph::FrameOutputPolicy::SameFrame;
        desc.finalShaderReadStages = rhi::ShaderStageMask::Fragment;
        world->atlas = builder.ImportTexture("reflection_local_shadow_atlas", capture->atlas, desc);
        if (!world->casterView)
            return Result<void>::Ok();
        skip = capture->submittedFaces;
        DUCT_ASSERT(skip <= count, "Frozen capture caster set changed during preparation");
        count = std::min(count - skip, capture->batchLimit);
        load = skip == 0 ? rhi::LoadOp::Clear : rhi::LoadOp::Load;
    } else {
        DUCT_TRY_ASSIGN(world->atlas, builder.CreateTexture(desc));
    }
    const auto atlas = world->atlas;
    const auto timer = capture ? capture->timer : rhi::TimestampQueryPoolHandle{};
    DUCT_TRY(builder.BeginPass(
        (capture ? "reflection_shadow_prep/" : "local_shadow_atlas/") + std::to_string(id.value),
        frame_graph::PassType::Graphics,
        [world, atlas, load, skip, count, timer](frame_graph::ExecuteContext& ctx) -> Result<void> {
            DUCT_TRY_ASSIGN(auto texture,
                            ctx.ResolveTexture(atlas, frame_graph::FrameAccessIntent::Write));
            if (timer.IsValid()) {
                DUCT_TRY(ctx.commandList.ResetTimestamps(timer, 0, 2));
                DUCT_TRY(ctx.commandList.WriteTimestamp(timer, 0));
            }
            rhi::RenderingInfo info;
            info.hasColor = false;
            info.hasDepth = true;
            info.renderWidth = info.renderHeight = kLocalShadowAtlasSize;
            info.transitionPolicy = rhi::RenderingTransitionPolicy::External;
            auto& depth = info.depthAttachment;
            depth.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            depth.target.texture = texture;
            depth.format = rhi::Format::D32_SFloat;
            depth.loadOp = load;
            depth.storeOp = rhi::StoreOp::Store;
            depth.clearDepth = 1.0F;
            depth.finalState = rhi::ResourceState::DepthWrite;
            DUCT_TRY(ctx.commandList.BeginRendering(info));
            const auto& view = *world->casterView;
            auto draw = [&]() -> Result<void> {
                std::uint32_t nonempty = 0;
                for (std::size_t j = 0; j < world->plan.grants.size(); ++j) {
                    const auto& grant = world->plan.grants[j];
                    for (std::uint32_t i = grant.firstFace; i < grant.firstFace + grant.faceCount;
                         ++i) {
                        const auto& casters = view.draws.localShadowFaceCasters[i];
                        if (casters.empty())
                            continue;
                        const auto faceIndex = nonempty++;
                        if (faceIndex < skip)
                            continue;
                        if (faceIndex >= skip + count)
                            return Result<void>::Ok();
                        const auto& face = world->plan.faces[i];
                        const auto x = face.tile[0];
                        const auto y = face.tile[1];
                        const auto size = face.tile[2];
                        DUCT_TRY(ctx.commandList.SetViewport(
                            {static_cast<float>(x), static_cast<float>(y), static_cast<float>(size),
                             static_cast<float>(size), 0, 1}));
                        DUCT_TRY(
                            ctx.commandList.SetScissor({static_cast<std::int32_t>(x),
                                                        static_cast<std::int32_t>(y), size, size}));
                        DUCT_TRY(view.casterGeometry->RecordShadowFace(ctx.commandList, view.draws,
                                                                       face.logicalWorldToClip,
                                                                       casters, world->planes[j]));
                    }
                }
                return Result<void>::Ok();
            }();
            DUCT_TRY(EndRendering(ctx.commandList, std::move(draw)));
            if (timer.IsValid()) {
                DUCT_TRY(ctx.commandList.WriteTimestamp(timer, 1));
                DUCT_TRY(ctx.commandList.ResolveTimestamps(timer, 0, 2));
            }
            return Result<void>::Ok();
        },
        {.hasSideEffects = true,
         .owner = profiler::Owner::Scene,
         .displayName = "Local shadow atlas"}));
    if (world->casterView) {
        const auto& draws = world->casterView->draws;
        auto faces = draws.localShadowFaceCasters |
                     std::views::filter([](const auto& face) { return !face.empty(); }) |
                     std::views::drop(skip) | std::views::take(count);
        if (HasFrameUploads()) {
            for (const auto& face : faces) {
                for (const auto index : face) {
                    DUCT_TRY(ReadDrawUploads(builder, draws.shadowCasters[index], true));
                }
            }
        }
        if (indexedMaterialRecords_ != frame_graph::kInvalidResourceHandle &&
            std::ranges::any_of(
                faces, [&](const auto& face) { return HasMaskedShadowCasters(draws, face); }))
            DUCT_TRY(builder.Read(indexedMaterialRecords_, rhi::ResourceState::ShaderRead,
                                  frame_graph::FrameAccessStage::FragmentShader,
                                  frame_graph::FrameQueueIntent::Graphics));
    }
    DUCT_TRY(builder.SetDepthAttachment(atlas, load, rhi::StoreOp::Store));
    if (capture)
        capture->recording =
            render::ReflectionShadowCapture::Batch{count, world->plan.stats.drawnFaces};
    return Result<void>::Ok();
}

} // namespace duct::render_pipeline_forward
