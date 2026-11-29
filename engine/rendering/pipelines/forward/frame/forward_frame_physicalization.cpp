#include "engine/rendering/pipelines/forward/forward_render_pipeline_internal.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/frame_graph/frame_graph_physicalization_planner.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/render_transient_runtime/frame_graph_physicalize.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_timestamp.h"
#include "engine/rendering/scene_renderer/render_item.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <span>
#include <utility>

namespace duct::render_pipeline_forward {

auto PipelineInstance::PrepareLocalShadowPlanes(rhi::FrameResourceContext frame) -> Result<void> {
    auto& device = *device_.rhiDevice;
    auto& gpu = *device_.gpuRuntime;
    const auto stride = AlignUniformBindingRange(device, sizeof(math::float4));
    DUCT_ASSERT(frame.frameSlot < frame.framesInFlight, "Invalid acquired shadow plane frame slot");
    const auto isRectangle = [](const LocalShadowGrant& grant) {
        return grant.key.kind == scene_renderer::LocalLightKind::Rectangle;
    };
    for (auto& [id, world] : localShadowWorlds_) {
        if (!world->casterView)
            continue;
        const auto& grants = world->plan.grants;
        const auto rectangleCount =
            static_cast<std::size_t>(std::ranges::count_if(grants, isRectangle));
        if (rectangleCount == 0)
            continue;
        auto& slots = localShadowPlaneSlots_[id];
        if (slots.size() < frame.framesInFlight)
            slots.resize(frame.framesInFlight);
        auto& slot = slots[frame.frameSlot];
        if (slot.groups.size() < rectangleCount) {
            // Each descriptor always addresses the same element in this slot's uniform buffer.
            // Grow the pair together so a failed allocation leaves the previous slot usable.
            LocalShadowPlaneSlot replacement;
            auto grow = [&]() -> Result<void> {
                const auto capacity = std::bit_ceil(rectangleCount);
                DUCT_ASSERT(capacity <= kMaxLocalShadowLights, "Shadow plane capacity exceeded");
                DUCT_TRY_ASSIGN(replacement.buffer,
                                gpu.CreateBuffer({.size = stride * capacity,
                                                  .usage = rhi::BufferUsage::Uniform,
                                                  .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                                  .debugName = "local_shadow_planes"}));
                replacement.groups.resize(capacity);
                for (std::size_t i = 0; i < capacity; ++i) {
                    auto& group = replacement.groups[i];
                    DUCT_TRY_ASSIGN(group, gpu.AllocateBindGroup(
                                               {.layout = clipPlaneLayout_,
                                                .kind = gpu_runtime::DescriptorKind::UniformBuffer,
                                                .debugName = "local_shadow_clip_plane"}));
                    const rhi::BindGroupWrite write{.bindGroup = group,
                                                    .binding = 0,
                                                    .type = rhi::BindingType::UniformBuffer,
                                                    .buffer = {.buffer = replacement.buffer,
                                                               .offset = stride * i,
                                                               .range = stride}};
                    DUCT_TRY(gpu.UpdateBindGroup(std::span{&write, 1}));
                }
                return RetireLocalShadowPlaneSlot(slot);
            }();
            if (grow.IsErr()) {
                auto error = std::move(grow).TakeError();
                auto cleanup = RetireLocalShadowPlaneSlot(replacement);
                if (cleanup.IsErr())
                    error = std::move(error).WithRelated(std::move(cleanup).TakeError());
                return Result<void>::Err(std::move(error));
            }
            slot = std::move(replacement);
        }
        // Frame acquisition has retired this slot. Only the plane values change in steady state.
        std::size_t plane = 0;
        for (std::size_t i = 0; i < grants.size(); ++i) {
            if (!isRectangle(grants[i]))
                continue;
            DUCT_TRY(device.WriteBuffer(slot.buffer, stride * plane,
                                        std::as_bytes(std::span{&grants[i].emitterPlane, 1})));
            world->planes[i] = slot.groups[plane++];
        }
        world->planeSlot = &slot;
    }
    return Result<void>::Ok();
}

auto PipelineInstance::RetireLocalShadowPlaneSlot(LocalShadowPlaneSlot& slot) -> Result<void> {
    if (!slot.buffer.IsValid())
        return Result<void>::Ok();
    auto token = slot.lastUse;
    if (!token) {
        DUCT_TRY_ASSIGN(token, device_.rhiDevice->IssueCompletedRetirementToken(
                                   rhi::GpuQueueClass::Graphics, "unused_local_shadow_planes"));
    }
    auto& gpu = *device_.gpuRuntime;
    for (auto& group : slot.groups) {
        if (group.IsValid()) {
            DUCT_TRY(gpu.RetireBindGroup(group, *token));
            group.Reset();
        }
    }
    DUCT_TRY(gpu.RetireBuffer(slot.buffer, *token));
    slot = {};
    return Result<void>::Ok();
}

auto PipelineInstance::RetireDetachedShadowPlanes() -> Result<void> {
    for (auto it = localShadowPlaneSlots_.begin(); it != localShadowPlaneSlots_.end();) {
        if (sceneSource_->HasWorld(it->first)) {
            ++it;
            continue;
        }
        for (auto& slot : it->second)
            DUCT_TRY(RetireLocalShadowPlaneSlot(slot));
        it = localShadowPlaneSlots_.erase(it);
    }
    return Result<void>::Ok();
}

auto PipelineInstance::PreparePhysicalizedFrame(const frame_graph::Physicalization& physicalization,
                                                rhi::FrameResourceContext frameResource,
                                                bool readsIndexedMaterials) -> Result<void> {
    DUCT_TRY(PrepareLocalShadowPlanes(frameResource));
    for (auto* view : activeViews_) {
        if (view->preparingLocalShadows)
            continue;
        const auto physicalSceneColor = physicalization.textureHandles.find(view->postColor);
        if (physicalSceneColor == physicalization.textureHandles.end() ||
            !physicalSceneColor->second.IsValid()) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Forward physicalized frame did not produce a valid SceneColor texture",
                duct::ErrorSubsystem::Rendering);
        }
        DUCT_TRY(postChain_.BindPhysicalized(view->settings.outputId, physicalSceneColor->second,
                                             physicalization));
        const auto normal = view->targets.PublishedSceneViewNormal();
        auto sceneViewNormal = view->sceneViewNormalFallback;
        if (normal) {
            const auto found = physicalization.textureHandles.find(normal->resource);
            if (found == physicalization.textureHandles.end() || !found->second.IsValid()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Physicalization omitted SceneViewNormal",
                                         ErrorSubsystem::Rendering);
            }
            sceneViewNormal = found->second;
        }
        auto screenVisibility = view->gtaoFallback;
        if (view->gtaoFrame.IsActive()) {
            if (view->gtaoSlots.size() < frameResource.framesInFlight)
                view->gtaoSlots.resize(frameResource.framesInFlight);
            DUCT_TRY(gtao_.BindFrame(*device_.gpuRuntime, physicalization, view->gtaoFrame,
                                     view->gtaoSlots[frameResource.frameSlot]));
        }
        if (view->contactFrame.IsActive()) {
            if (view->contactSlots.size() < frameResource.framesInFlight)
                view->contactSlots.resize(frameResource.framesInFlight);
            DUCT_TRY(contactShadows_.BindFrame(*device_.gpuRuntime, physicalization,
                                               view->contactFrame,
                                               view->contactSlots[frameResource.frameSlot]));
        }
        if (view->lightShaftFrame.IsActive()) {
            if (view->lightShaftSlots.size() < frameResource.framesInFlight)
                view->lightShaftSlots.resize(frameResource.framesInFlight);
            DUCT_TRY(lightShafts_.BindFrame(*device_.gpuRuntime, physicalization,
                                            view->lightShaftFrame,
                                            view->lightShaftSlots[frameResource.frameSlot]));
        }
        if (view->screenVisibility != frame_graph::kInvalidResourceHandle) {
            const auto result = physicalization.textureHandles.find(view->screenVisibility);
            if (result == physicalization.textureHandles.end() || !result->second.IsValid()) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Physicalization omitted the screen-space visibility output",
                    ErrorSubsystem::Rendering);
            }
            screenVisibility = result->second;
        }
        view->geometryFrameBindGroup.Reset();
        view->auxiliaryFrameBindGroup.Reset();
        view->transparentFrameBindGroup.Reset();
        const bool cameraMedium = view->medium.frame.Active();
        rhi::BufferBinding mediumUniforms, fogIrradianceUniforms;
        auto aerial = cameraMedium ? cameraMedium_.AerialBindings(view->medium)
                                   : std::array<rhi::CombinedImageSamplerBinding, 2>{};
        if (view->medium.frame.Volumetric())
            aerial[1] = fogPass_.Sampled(view->volumetricFog);
        const bool needsAuxiliaryFrame = view->environment.drawSkybox ||
                                         !view->reflectionProbePreviews.empty() ||
                                         view->irradianceProbePreviewCount != 0;
        rhi::BufferBinding localLights;
        if (const auto* slot = view->activeLights)
            localLights = {.buffer = slot->storage, .range = slot->storageBytes, .stride = 4};
        DUCT_TRY_ASSIGN(
            view->frameBindGroup,
            materialBindings_->BindFrame(
                view->settings.outputId, frameResource, view->frameUniforms,
                view->irradianceUniforms, view->irradianceEnergy, view->irradianceGeometry,
                view->irradianceData, localLights, view->draws.lightmap.image,
                view->draws.lightmap.hasBake,
                needsAuxiliaryFrame ? &view->auxiliaryFrameBindGroup : nullptr, sceneViewNormal,
                normal ? &view->geometryFrameBindGroup : nullptr, screenVisibility,
                cameraMedium ? &mediumUniforms : nullptr,
                cameraMedium && !view->draws.transparent.empty() ? &view->transparentFrameBindGroup
                                                                 : nullptr,
                aerial, view->medium.frame.Volumetric() ? &fogIrradianceUniforms : nullptr));
        if (cameraMedium)
            DUCT_TRY(cameraMedium_.BindComposite(physicalization, view->medium, frameResource,
                                                 mediumUniforms, aerial));
        if (view->medium.frame.Volumetric())
            DUCT_TRY(fogPass_.Bind(physicalization, view->volumetricFog, frameResource,
                                   mediumUniforms, fogIrradianceUniforms, view->shadowUniforms));
        DUCT_TRY(reflectionProbePreviews_->BindDraws(view->settings.outputId, frameResource,
                                                     view->reflectionProbePreviews,
                                                     view->lastSubmission));
        if (view->environment.local) {
            DUCT_TRY(environment_->BindLocalDraws(view->settings.outputId, frameResource,
                                                  *view->environment.local, view->draws));
        }
        if (view->shadowsEnabled) {
            const auto& textures = physicalization.textureHandles;
            const auto& buffers = physicalization.bufferHandles;
            const auto shadowTexture =
                [&](frame_graph::ResourceHandle resource) -> Result<rhi::TextureHandle> {
                const auto found = textures.find(resource);
                if (found == textures.end())
                    return Result<rhi::TextureHandle>::Err(
                        ErrorCode::InvalidState, "Physicalization omitted a shadow texture",
                        ErrorSubsystem::Rendering);
                return Result<rhi::TextureHandle>::Ok(found->second);
            };
            std::array<rhi::TextureHandle, kShadowCascadeCount> maps{};
            if (view->csmEnabled) {
                for (std::size_t i = 0; i < maps.size(); ++i) {
                    DUCT_TRY_ASSIGN(maps[i], shadowTexture(view->shadowMaps[i]));
                }
            }
            rhi::TextureHandle atlas;
            rhi::BufferHandle metadata;
            if (view->localShadowsEnabled) {
                const auto& world = *view->localShadowWorld;
                if (world.capture) {
                    // The graph declares synchronization; the capture owns this imported image.
                    atlas = world.capture->atlas;
                } else {
                    DUCT_TRY_ASSIGN(atlas, shadowTexture(world.atlas));
                }
                const auto found = buffers.find(view->shadowMetadataBuffer);
                if (found == buffers.end())
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Physicalization omitted local shadow metadata",
                                             ErrorSubsystem::Rendering);
                metadata = found->second;
            }
            DUCT_TRY_ASSIGN(view->shadowBindGroup,
                            materialBindings_->UploadShadowUniforms(
                                view->settings.outputId, frameResource, view->shadowUniforms, maps,
                                atlas, metadata));
        }
    }
    if (readsIndexedMaterials)
        return PrepareFrameIndexedMaterials(frameResource);
    return Result<void>::Ok();
}

auto PipelineInstance::PrepareFrameIndexedMaterials(rhi::FrameResourceContext frameResource)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto lease, device_.gpuRuntime->PrepareIndexedVersion(frameResource));
    for (auto* view : activeViews_)
        view->draws.indexedMaterials = lease.Group();
    indexedMaterialLease_.emplace(std::move(lease));
    return Result<void>::Ok();
}

auto PipelineInstance::BindFrameLifecycle(render::FrameLifecycle& lifecycle) -> Result<void> {
    if (frameState_.State() != PipelineFrameState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Forward lifecycle binding requires an idle pipeline",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (lifecycle.CpuSubmitLead() != 1) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward shared frame resources require cpuSubmitLead=1",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (frameLifecycle_ == &lifecycle) {
        return Result<void>::Ok();
    }
    if (frameLifecycle_ != nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline transient pool is already bound to a lifecycle",
            duct::ErrorSubsystem::Rendering);
    }
    if (!transientPool_.has_value()) {
        transientPool_.emplace();
    }
    auto subscribe = transientPool_->SubscribeTo(lifecycle);
    if (subscribe.IsErr()) {
        return duct::PropagateError(std::move(subscribe).TakeError(),
                                    "ForwardRenderPipeline transient pool lifecycle subscription "
                                    "failed");
    }
    frameLifecycle_ = &lifecycle;
    return Result<void>::Ok();
}

auto PipelineInstance::EnsureTransientRuntime(rhi::FrameResourceContext frameResource)
    -> Result<void> {
    if (device_.gpuRuntime == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline physicalization requires GpuRuntime",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!ledgerSink_.has_value()) {
        ledgerSink_.emplace(*device_.gpuRuntime);
    }
    if (!transientPool_.has_value()) {
        transientPool_.emplace();
    }
    if (transientPool_->SlotCount() == 0) {
        auto init = transientPool_->Initialize(frameResource.framesInFlight, {});
        if (init.IsErr()) {
            return duct::PropagateError(std::move(init).TakeError(),
                                        "ForwardRenderPipeline transient pool init failed");
        }
    } else if (transientPool_->SlotCount() != frameResource.framesInFlight) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline frame resource framesInFlight changed after transient pool "
            "initialization",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto PipelineInstance::ReleaseQueuedTransientResources() -> Result<void> {
    if (!transientPool_.has_value() || !transientPool_->HasQueuedResources()) {
        return Result<void>::Ok();
    }
    if (device_.rhiDevice == nullptr || !ledgerSink_.has_value() ||
        !queuedReleaseToken_.has_value()) {
        return Result<void>::Err(
            ErrorCode::NotInitialized,
            "Forward queued transient release requires the RHI device, ledger sink, and its "
            "creation-time rollback token",
            duct::ErrorSubsystem::Rendering);
    }
    auto released = transientPool_->ReleaseQueuedResources(*device_.rhiDevice, *ledgerSink_,
                                                           *queuedReleaseToken_);
    if (released.IsErr()) {
        return duct::PropagateError(std::move(released).TakeError(),
                                    "Forward queued transient resource release");
    }
    queuedReleaseToken_.reset();
    return Result<void>::Ok();
}

auto PipelineInstance::PhysicalizeFrameGraph(frame_graph::Graph& graph,
                                             rhi::FrameResourceContext frameResource,
                                             rhi::GpuRetirementToken rollbackToken)
    -> Result<frame_graph::Physicalization> {
    if (frameState_.State() == PipelineFrameState::ShutDown) {
        return Result<frame_graph::Physicalization>::Err(
            ErrorCode::NotInitialized, "Forward physicalization: pipeline is shut down",
            duct::ErrorSubsystem::Rendering);
    }
    for (const auto* view : activeViews_) {
        if (const auto color = view->targets.PublishedSceneColor(); color.has_value()) {
            auto origin = render::ValidateGraphTextureBinding(graph.GetBuilder(), color->texture,
                                                              "SceneColor");
            if (origin.IsErr()) {
                return duct::PropagateError(
                    std::move(origin).TakeError(),
                    "Forward physicalization requires the published SceneColor graph");
            }
        }
    }
    auto planResult = graph.GetCompilePlan();
    if (planResult.IsErr()) {
        return duct::PropagateError(
            std::move(planResult).TakeError(),
            "ForwardRenderPipeline physicalization requires a compiled frame graph");
    }
    const auto& compilePlan = planResult.Unwrap().get();
    const bool readsIndexedMaterials =
        indexedMaterialRecords_ != frame_graph::kInvalidResourceHandle &&
        std::ranges::any_of(compilePlan.passes, [&](const auto& pass) {
            return !pass.culled && std::ranges::any_of(pass.uses, [&](const auto& use) {
                return use.resource == indexedMaterialRecords_ &&
                       use.state == rhi::ResourceState::ShaderRead;
            });
        });
    auto& gpu = *device_.gpuRuntime;
    const auto local = gpu.GetLocalVramBudget();
    frame_graph::TransientBudgetInput budget{
        .transientBudgetBytes = 0,
        .enableAliasing = true,
        .debugNamePrefix = "forward_transient",
        .localGrowthBudgetBytes = gpu.RemainingTransientGrowth(local.revision),
        .sampleRevision = local.revision,
    };
    auto physicalizationPlan =
        frame_graph::BuildPhysicalizationPlan(compilePlan, *device_.rhiDevice, budget);
    if (physicalizationPlan.IsErr()) {
        return duct::PropagateError(std::move(physicalizationPlan).TakeError(),
                                    "ForwardRenderPipeline BuildPhysicalizationPlan failed");
    }
    const auto& plan = physicalizationPlan.Unwrap();
    const auto slot = render::FrameSlot{.value = frameResource.frameSlot};
    const bool trim = local.pressure == rhi::GpuMemoryPressureLevel::Critical ||
                      local.pressure == rhi::GpuMemoryPressureLevel::OutOfBudget;
    auto& memory = frameDiagnostics_.transientMemory.emplace();
    if (plan.aliasGroups.empty() && plan.allocations.empty()) {
        memory = {.sampleRevision = budget.sampleRevision,
                  .growthBudgetBytes = budget.localGrowthBudgetBytes};
        if (trim && transientPool_ && transientPool_->SlotCount() != 0 && rollbackToken.IsValid()) {
            DUCT_TRY_ASSIGN(memory.trimmedCachedBytes,
                            transientPool_->QueueUnusedCachedResources(slot, {}));
            if (transientPool_->HasQueuedResources())
                queuedReleaseToken_ = rollbackToken;
        }
        if (readsIndexedMaterials)
            DUCT_TRY(PrepareFrameIndexedMaterials(frameResource));
        return Result<frame_graph::Physicalization>::Ok({});
    }

    DUCT_TRY(EnsureTransientRuntime(frameResource));

    render_transient_runtime::PhysicalizePolicy policy{
        .enablePhysicalAliasing = true,
        .replaceIncompatibleCachedSlot = true,
        .deferRhiResourceRelease = true,
        .debugNamePrefix = "forward_transient",
        .trimUnusedCachedEntries = trim,
    };
    if (!rollbackToken.IsValid()) {
        return Result<frame_graph::Physicalization>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline physicalization requires a valid rollback token",
            duct::ErrorSubsystem::Rendering);
    }
    auto result = render_transient_runtime::Physicalize(compilePlan, plan, *transientPool_,
                                                        *device_.rhiDevice, *ledgerSink_, slot,
                                                        rollbackToken, policy, &memory);
    if (result.IsErr()) {
        if (transientPool_->HasQueuedResources()) {
            queuedReleaseToken_ = rollbackToken;
        }
        return duct::PropagateError(std::move(result).TakeError(),
                                    "ForwardRenderPipeline Physicalize failed\n" +
                                        frame_graph::BuildDebugDump(compilePlan, {}, &plan).text);
    }
    if (transientPool_->HasQueuedResources()) {
        queuedReleaseToken_ = rollbackToken;
    }
    auto physicalization = std::move(result).Unwrap().physicalization;
    auto prepare = PreparePhysicalizedFrame(physicalization, frameResource, readsIndexedMaterials);
    if (prepare.IsErr()) {
        auto error = std::move(prepare).TakeError().WithContext(
            "ForwardRenderPipeline physicalized frame preparation failed");
        auto abort = transientPool_->QueueAbortSlotResourcesForRelease(
            render::FrameSlot{.value = frameResource.frameSlot}, *ledgerSink_, rollbackToken);
        if (transientPool_->HasQueuedResources()) {
            queuedReleaseToken_ = rollbackToken;
        }
        if (abort.IsErr()) {
            error = std::move(error).WithRelated(std::move(abort).TakeError().WithContext(
                "ForwardRenderPipeline physicalized frame deferred rollback failed"));
        }
        return Result<frame_graph::Physicalization>::Err(std::move(error));
    }
    return Result<frame_graph::Physicalization>::Ok(std::move(physicalization));
}

auto PipelineInstance::SubmitPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                               rhi::GpuRetirementToken token) -> Result<void> {
    if (frameState_.State() == PipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Forward SubmitPhysicalizedFrame: pipeline is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!token.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline SubmitPhysicalizedFrame requires a valid GPU retirement token",
            duct::ErrorSubsystem::Rendering);
    }
    for (auto& entry : localShadowWorlds_)
        if (auto* slot = entry.second->planeSlot)
            slot->lastUse = token;
    if (shadowFallbacks_.depth != frame_graph::kInvalidResourceHandle)
        materialBindings_->ConfirmShadowFallbacks();
    CommitLocalShadowHistory();
    for (auto* view : activeViews_) {
        view->lastSubmission = token;
        if (view->activeLights)
            view->activeLights->allocatedFrame = 0;
    }
    if (indexedMaterialLease_) {
        DUCT_TRY(
            device_.gpuRuntime->SubmitIndexedVersion(std::move(*indexedMaterialLease_), token));
        indexedMaterialLease_.reset();
    }
    if (!transientPool_.has_value() || transientPool_->SlotCount() == 0) {
        return Result<void>::Ok();
    }
    if (!ledgerSink_.has_value()) {
        return Result<void>::Err(
            ErrorCode::NotInitialized,
            "ForwardRenderPipeline SubmitPhysicalizedFrame requires an initialized ledger sink",
            duct::ErrorSubsystem::Rendering);
    }
    return transientPool_->Submit(render::FrameSlot{.value = frameResource.frameSlot}, *ledgerSink_,
                                  token);
}

auto PipelineInstance::AbortPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                              rhi::GpuRetirementToken token) -> Result<void> {
    if (frameState_.State() == PipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Forward AbortPhysicalizedFrame: pipeline is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!token.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline AbortPhysicalizedFrame requires a valid GPU retirement token",
            duct::ErrorSubsystem::Rendering);
    }
    if (indexedMaterialLease_) {
        device_.gpuRuntime->CancelIndexedVersion(std::move(*indexedMaterialLease_));
        indexedMaterialLease_.reset();
    }
    if (!transientPool_.has_value() || transientPool_->SlotCount() == 0) {
        return Result<void>::Ok();
    }
    if (!ledgerSink_.has_value()) {
        return Result<void>::Err(
            ErrorCode::NotInitialized,
            "ForwardRenderPipeline AbortPhysicalizedFrame requires an initialized ledger sink",
            duct::ErrorSubsystem::Rendering);
    }
    for (auto* view : activeViews_) {
        view->targets.EndFrame(false);
    }
    return transientPool_->AbortSlotResources(render::FrameSlot{.value = frameResource.frameSlot},
                                              *device_.rhiDevice, *ledgerSink_, token);
}

} // namespace duct::render_pipeline_forward
