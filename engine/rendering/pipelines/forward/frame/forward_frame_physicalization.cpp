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

auto PipelineInstance::CancelPreparedUploads() -> Result<void> {
    auto pending = Result<void>::Ok();
    for (auto* upload : {&sceneUploads_, &previewUploads_}) {
        if (!*upload)
            continue;
        auto canceled = residency_->AbortUploadTransaction(**upload);
        upload->reset();
        if (canceled.IsErr()) {
            if (pending.IsErr()) {
                auto root = std::move(pending).TakeError();
                pending =
                    Result<void>::Err(std::move(root).WithRelated(std::move(canceled).TakeError()));
            } else {
                pending = std::move(canceled);
            }
        }
    }
    return pending;
}

auto PipelineInstance::AppendFrameUploads(frame_graph::Builder& builder) -> Result<void> {
    using namespace frame_graph;
    using State = rhi::ResourceState;
    uploadedBuffers_.clear();
    uploadedTextures_.clear();
    const auto targets = sceneUploads_ ? sceneUploads_->CopyTargets()
                                       : std::span<const render_residency::FrameQueueUpload>{};
    const auto overlaps = sceneUploads_ ? sceneUploads_->MipCopies()
                                        : std::span<const render_residency::MaterialMipCopy>{};
    if (targets.empty() && overlaps.empty() &&
        (!sceneUploads_ || sceneUploads_->FramePlan().Copies().empty()) &&
        (!previewUploads_ || previewUploads_->FramePlan().Copies().empty()))
        return Result<void>::Ok();
    rhi::BufferHandle source;
    constexpr auto imported = ImportedResourceOwnership::ExternalOwner;
    constexpr auto lifetime = FrameResourceLifetime::ImportedPersistent;
    constexpr auto shaderReaders = rhi::ShaderStageMask::Vertex | rhi::ShaderStageMask::Fragment |
                                   rhi::ShaderStageMask::Compute;
    const bool vulkan = device_.rhiDevice->GetBackend() == rhi::Backend::Vulkan;
    using Target = render_residency::FrameQueueUpload;
    const auto bufferResource = [&](rhi::BufferHandle buffer) {
        const auto found = std::ranges::find(uploadedBuffers_, buffer,
                                             &decltype(uploadedBuffers_)::value_type::first);
        return found == uploadedBuffers_.end() ? kInvalidResourceHandle : found->second;
    };
    const auto importBuffer = [&](rhi::BufferHandle buffer, const Target* target) -> Result<void> {
        if (bufferResource(buffer) != kInvalidResourceHandle)
            return Result<void>::Ok();
        DUCT_TRY_ASSIGN(const auto info, device_.rhiDevice->GetBufferInfo(buffer));
        const auto initial = vulkan && target && target->priorCopy.value != 0
                                 ? (target->acquirePending ? target->acquireState : State::CopyDst)
                                 : State::Common;
        const bool keepOnCopy = target && target->acquireState == State::Undefined;
        const auto final =
            !keepOnCopy && (rhi::HasAnyFlag(info.usage,
                                            rhi::BufferUsage::AccelerationStructureBuildInput) ||
                            residency_->RequiresUploadBufferRestore(buffer))
                ? State::Common
                : State::Undefined;
        const auto resource = builder.ImportBuffer("Forward upload buffer", buffer,
                                                   {.sizeBytes = info.size,
                                                    .usage = info.usage,
                                                    .memoryUsage = info.memoryUsage,
                                                    .initialState = initial,
                                                    .importedOwnership = imported,
                                                    .lifetime = lifetime,
                                                    .finalState = final});
        uploadedBuffers_.emplace_back(buffer, resource);
        return Result<void>::Ok();
    };
    const auto importTexture = [&](rhi::TextureHandle texture, bool sampledSource,
                                   const Target* target) -> Result<void> {
        if (FindFrameUpload(texture) != kInvalidResourceHandle)
            return Result<void>::Ok();
        DUCT_TRY_ASSIGN(const auto info, device_.rhiDevice->GetTextureInfo(texture));
        const auto initial =
            vulkan && target && target->priorCopy.value != 0
                ? (target->acquirePending ? target->acquireState : State::CopyDst)
                : (sampledSource || (!target && residency_->HasSubmittedUploadImage(texture))
                       ? State::ShaderRead
                       : State::Common);
        const bool keepOnCopy = target && target->acquireState == State::Undefined;
        const auto resource = builder.ImportTexture(
            "Forward upload texture", texture,
            {.width = info.width,
             .height = info.height,
             .depth = info.depth,
             .mipLevels = info.mipLevels,
             .arrayLayers = info.arrayLayers,
             .dimension = info.dimension,
             .usage = info.usage,
             .samples = info.samples,
             .format = info.format,
             .initialState = initial,
             .importedOwnership = imported,
             .lifetime = lifetime,
             .outputKind = keepOnCopy ? FrameOutputKind::None : FrameOutputKind::Offscreen,
             .outputPolicy = keepOnCopy ? FrameOutputPolicy::None : FrameOutputPolicy::SameFrame,
             .initialShaderReadStages = shaderReaders,
             .finalShaderReadStages = keepOnCopy ? rhi::ShaderStageMask::None : shaderReaders});
        uploadedTextures_.emplace_back(texture, resource);
        return Result<void>::Ok();
    };

    bool recordCopy = false;
    for (const auto& target : targets) {
        if (target.buffer.IsValid())
            DUCT_TRY(importBuffer(target.buffer, &target));
        else
            DUCT_TRY(importTexture(target.image, false, &target));
        recordCopy |= !target.acquirePending;
    }
    if (sceneUploads_ && !sceneUploads_->CopyPlan().Copies().empty())
        source = sceneUploads_->CopyPlan().SourceBuffer();
    std::vector<ResourceHandle> graphicsWrites;
    bool graphicsReadsRing = false;
    for (const auto* pending : {&previewUploads_, &sceneUploads_}) {
        if (!*pending)
            continue;
        const auto& plan = (*pending)->FramePlan();
        if (!plan.Copies().empty()) {
            source = plan.SourceBuffer();
            graphicsReadsRing = true;
        }
        for (const auto& copy : plan.Copies()) {
            if (const auto* buffer = std::get_if<rhi::BlockingBufferCopy>(&copy)) {
                DUCT_TRY(importBuffer(buffer->dst, nullptr));
                graphicsWrites.push_back(bufferResource(buffer->dst));
            } else {
                const auto image = std::get<rhi::BlockingBufferToTextureCopy>(copy).dst;
                DUCT_TRY(importTexture(image, false, nullptr));
                graphicsWrites.push_back(FindFrameUpload(image));
            }
        }
    }
    std::vector<ResourceHandle> overlapSources;
    for (const auto& copy : overlaps) {
        DUCT_TRY(importTexture(copy.source, true, nullptr));
        DUCT_TRY(importTexture(copy.destination, false, nullptr));
        overlapSources.push_back(FindFrameUpload(copy.source));
        graphicsWrites.push_back(FindFrameUpload(copy.destination));
    }
    if (!source.IsValid() && overlaps.empty() && targets.empty())
        return Result<void>::Ok();

    auto ring = kInvalidResourceHandle;
    if (source.IsValid()) {
        DUCT_TRY_ASSIGN(const auto staging, device_.rhiDevice->GetBufferInfo(source));
        ring = builder.ImportBuffer("Forward staging ring", source,
                                    {.sizeBytes = staging.size,
                                     .usage = staging.usage,
                                     .memoryUsage = staging.memoryUsage,
                                     .initialState = State::CopySrc,
                                     .importedOwnership = imported,
                                     .lifetime = lifetime,
                                     .concurrentQueueRead = true});
    }
    const auto handle = [&](const Target& target) {
        return target.buffer.IsValid() ? bufferResource(target.buffer)
                                       : FindFrameUpload(target.image);
    };
    if (recordCopy) {
        DUCT_TRY(builder.BeginPass("transfer_scene_uploads", PassType::Copy,
                                   [this](ExecuteContext& execute) -> Result<void> {
                                       const auto& copies = sceneUploads_->CopyPlan();
                                       if (copies.Copies().empty())
                                           return Result<void>::Ok();
                                       return device_.gpuRuntime->EncodeFrameUploads(
                                           copies, execute.commandList, rhi::GpuQueueClass::Copy);
                                   },
                                   {.hasSideEffects = true,
                                    .displayName = "Transfer scene uploads",
                                    .preferredQueue = rhi::GpuQueueClass::Copy,
                                    .onSubmitted = [this](rhi::QueuePoint point) {
                                        return residency_->SubmitCopyUploads(*sceneUploads_, point);
                                    }}));
        if (!sceneUploads_->CopyPlan().Copies().empty())
            DUCT_TRY(builder.Read(ring, State::CopySrc, FrameAccessStage::Transfer,
                                  FrameQueueIntent::Copy));
        for (const auto& target : targets)
            if (!target.acquirePending)
                DUCT_TRY(builder.Write(handle(target), State::CopyDst, FrameAccessStage::Transfer,
                                       FrameQueueIntent::Copy));
    }

    if (std::ranges::any_of(targets, [](const auto& target) {
            return target.acquireState != State::Undefined && target.acquireState != State::CopyDst;
        })) {
        DUCT_TRY(
            builder.BeginPass("acquire_scene_uploads", PassType::Graphics,
                              [](ExecuteContext&) { return Result<void>::Ok(); },
                              {.hasSideEffects = true, .displayName = "Acquire scene uploads"}));
        for (const auto& target : targets) {
            if (target.acquireState == State::Undefined || target.acquireState == State::CopyDst)
                continue;
            if (target.acquirePending)
                builder.AcquireSubmittedRelease(
                    {handle(target), target.priorCopy, State::CopyDst, target.acquireState});
            DUCT_TRY(builder.Read(handle(target), target.acquireState,
                                  target.buffer.IsValid() ? FrameAccessStage::VertexShader
                                                          : FrameAccessStage::FragmentShader,
                                  FrameQueueIntent::Graphics));
        }
    }
    for (const auto& target : targets)
        if (target.acquireState == State::CopyDst)
            graphicsWrites.push_back(handle(target));
    if (!graphicsReadsRing && graphicsWrites.empty() && overlaps.empty())
        return Result<void>::Ok();

    DUCT_TRY(builder.BeginPass(
        "upload_scene_resources", PassType::Copy,
        [this, overlaps](ExecuteContext& execute) -> Result<void> {
            for (const auto* pending : {&previewUploads_, &sceneUploads_})
                if (*pending && !(*pending)->FramePlan().Copies().empty())
                    DUCT_TRY(device_.gpuRuntime->EncodeFrameUploads((*pending)->FramePlan(),
                                                                    execute.commandList));
            for (const auto& copy : overlaps)
                DUCT_TRY(execute.commandList.CopyTextureRegion(
                    {.kind = rhi::RenderingAttachmentTargetKind::Texture, .texture = copy.source},
                    copy.destination, copy.region));
            return Result<void>::Ok();
        },
        {.hasSideEffects = true, .displayName = "Scene uploads"}));
    if (graphicsReadsRing)
        DUCT_TRY(builder.Read(ring, State::CopySrc, FrameAccessStage::Transfer,
                              FrameQueueIntent::Graphics));
    for (const auto& target : targets)
        if (target.acquirePending && target.acquireState == State::CopyDst)
            builder.AcquireSubmittedRelease(
                {handle(target), target.priorCopy, State::CopyDst, State::CopyDst});
    const auto unique = [](auto& resources) {
        std::ranges::sort(resources);
        resources.erase(std::unique(resources.begin(), resources.end()), resources.end());
    };
    unique(overlapSources);
    unique(graphicsWrites);
    for (const auto resource : overlapSources)
        DUCT_TRY(builder.Read(resource, State::CopySrc, FrameAccessStage::Transfer,
                              FrameQueueIntent::Graphics));
    for (const auto resource : graphicsWrites)
        DUCT_TRY(builder.Write(resource, State::CopyDst, FrameAccessStage::Transfer,
                               FrameQueueIntent::Graphics));
    return Result<void>::Ok();
}

auto PipelineInstance::FindFrameUpload(rhi::TextureHandle texture) const noexcept
    -> frame_graph::ResourceHandle {
    const auto found = std::ranges::find(uploadedTextures_, texture,
                                         &decltype(uploadedTextures_)::value_type::first);
    return found == uploadedTextures_.end() ? frame_graph::kInvalidResourceHandle : found->second;
}

namespace {
auto ReadUniqueUpload(frame_graph::Builder& builder, frame_graph::ResourceHandle resource,
                      rhi::ResourceState state, frame_graph::FrameAccessStage stage)
    -> Result<void> {
    if (resource == frame_graph::kInvalidResourceHandle ||
        std::ranges::any_of(builder.GetDeclarations().back().uses, [&](const auto& use) {
            return use.resource == resource && use.state == state && use.stage == stage;
        })) {
        return Result<void>::Ok();
    }
    return builder.Read(resource, state, stage, frame_graph::FrameQueueIntent::Graphics);
}
} // namespace

auto PipelineInstance::ReadFrameUpload(frame_graph::Builder& builder, rhi::BufferHandle buffer,
                                       rhi::ResourceState state,
                                       frame_graph::FrameAccessStage stage) -> Result<void> {
    const auto found =
        std::ranges::find(uploadedBuffers_, buffer, &decltype(uploadedBuffers_)::value_type::first);
    if (found == uploadedBuffers_.end())
        return Result<void>::Ok();
    return ReadUniqueUpload(builder, found->second, state, stage);
}

auto PipelineInstance::ReadFrameUpload(frame_graph::Builder& builder, rhi::TextureHandle texture,
                                       frame_graph::FrameAccessStage stage) -> Result<void> {
    return ReadUniqueUpload(builder, FindFrameUpload(texture), rhi::ResourceState::ShaderRead,
                            stage);
}

auto PipelineInstance::ReadDrawUploads(frame_graph::Builder& builder, const DrawCommand& draw,
                                       bool maskOnly) -> Result<void> {
    if (!HasFrameUploads())
        return Result<void>::Ok();
    using enum frame_graph::FrameAccessStage;
    if (!uploadedBuffers_.empty()) {
        DUCT_TRY(ReadFrameUpload(builder, draw.vertexBuffer, rhi::ResourceState::VertexBuffer,
                                 VertexShader));
        DUCT_TRY(ReadFrameUpload(builder, draw.indexBuffer, rhi::ResourceState::IndexBuffer,
                                 VertexShader));
    }
    if (!uploadedTextures_.empty() && (!maskOnly || draw.alphaMasked)) {
        const auto images = std::span(draw.materialImages);
        for (const auto image : maskOnly ? images.first(1) : images) {
            DUCT_TRY(ReadFrameUpload(builder, image, FragmentShader));
        }
    }
    return Result<void>::Ok();
}

auto PipelineInstance::ReadShadedUploads(frame_graph::Builder& builder, const ViewState& view)
    -> Result<void> {
    if (!HasFrameUploads())
        return Result<void>::Ok();
    using enum frame_graph::FrameAccessStage;
    if (!uploadedTextures_.empty()) {
        for (const auto image : view.environment.globalImages) {
            DUCT_TRY(ReadFrameUpload(builder, image, FragmentShader));
        }
        if (view.environment.local) {
            for (const auto& image : view.environment.local->globalTextures) {
                DUCT_TRY(ReadFrameUpload(builder, image.texture, FragmentShader));
            }
            for (const auto& image : view.environment.local->localTextures) {
                DUCT_TRY(ReadFrameUpload(builder, image.texture, FragmentShader));
            }
        }
        for (const auto texture :
             {view.draws.lightmap.image.texture, view.gtaoFallback, view.sceneViewNormalFallback}) {
            DUCT_TRY(ReadFrameUpload(builder, texture, FragmentShader));
        }
    }
    if (!uploadedBuffers_.empty())
        return ReadFrameUpload(builder, view.draws.lightmap.rectangles,
                               rhi::ResourceState::VertexBuffer, VertexShader);
    return Result<void>::Ok();
}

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
        if (view->oceanReceivers.copy.IsValid())
            DUCT_TRY(
                oceanPass_.BindReceivers(view->oceanReceivers, physicalization, sceneViewNormal));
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
        view->oceanFrameBindGroup.Reset();
        const bool cameraMedium = view->medium.frame.Active();
        rhi::BufferBinding mediumUniforms, fogIrradianceUniforms;
        auto aerial = cameraMedium ? cameraMedium_.AerialBindings(view->medium)
                                   : std::array<rhi::CombinedImageSamplerBinding, 2>{};
        if (view->medium.frame.Volumetric())
            aerial[1] = fogPass_.Sampled(view->volumetricFog);
        std::optional<TransparentWaterInputs> water;
        if (view->oceanReceivers.medium.IsValid() && !view->draws.transparent.empty()) {
            const auto& r = view->oceanReceivers;
            const auto& textures = physicalization.textureHandles;
            water = TransparentWaterInputs{
                r.waterConstants,
                r.waves,
                {textures.at(r.boundary.coverage != frame_graph::kInvalidResourceHandle
                                 ? r.boundary.coverage
                                 : r.boundary.depth),
                 r.point},
                {textures.at(r.boundary.depth), r.point}};
        }
        const bool needsAuxiliaryFrame = view->environment.drawSkybox ||
                                         !view->reflectionProbePreviews.empty() ||
                                         view->irradianceProbePreviewCount != 0;
        rhi::BufferBinding localLights;
        if (const auto* slot = view->activeLights)
            localLights = {.buffer = slot->storage, .range = slot->storageBytes, .stride = 4};
        DUCT_TRY_ASSIGN(view->frameBindGroup,
                        materialBindings_->BindFrame(
                            view->settings.outputId, frameResource, view->frameUniforms,
                            view->irradianceUniforms, view->irradianceEnergy,
                            view->irradianceGeometry, view->irradianceData, localLights,
                            view->draws.lightmap.image, view->draws.lightmap.hasBake,
                            (needsAuxiliaryFrame || (view->drawsOcean && !cameraMedium))
                                ? &view->auxiliaryFrameBindGroup
                                : nullptr,
                            sceneViewNormal, normal ? &view->geometryFrameBindGroup : nullptr,
                            screenVisibility, cameraMedium ? &mediumUniforms : nullptr,
                            (cameraMedium || water) && !view->draws.transparent.empty()
                                ? &view->transparentFrameBindGroup
                                : nullptr,
                            aerial,
                            view->medium.frame.Volumetric() ? &fogIrradianceUniforms : nullptr,
                            cameraMedium && view->drawsOcean ? &view->oceanFrameBindGroup : nullptr,
                            water ? &*water : nullptr));
        if (view->drawsOcean && !cameraMedium)
            view->oceanFrameBindGroup = view->auxiliaryFrameBindGroup;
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
            rhi::TextureHandle refracted;
            if (view->refractedShadowMap != frame_graph::kInvalidResourceHandle) {
                DUCT_TRY_ASSIGN(refracted, shadowTexture(view->refractedShadowMap));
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
                                refracted, atlas, metadata));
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
    if (transientPool_ && ledgerSink_ && device_.rhiDevice)
        DUCT_TRY(transientPool_->ReleaseExpiredScratchWorkspace(*device_.rhiDevice, *ledgerSink_));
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
    auto local = frameLocalBudget_;
    auto growth = gpu.RemainingTransientGrowth(local.revision);
    if (!growth) {
        // Another frame owner may have refreshed the cached sample since BeginFrame.
        const auto latest = gpu.GetLocalVramBudget();
        if (latest.revision != local.revision) {
            local = latest;
            growth = gpu.RemainingTransientGrowth(local.revision);
        }
    }
    auto& memory = frameDiagnostics_.transientMemory.emplace();
    DUCT_TRY_ASSIGN(const auto layout, physicalizationLayout_.Resolve(
                                           compilePlan, *device_.rhiDevice,
                                           rollbackToken.frontier.deviceGeneration, memory));
    const auto& plan = layout.get();
    const auto slot = render::FrameSlot{.value = frameResource.frameSlot};
    const bool trim = local.pressure == rhi::GpuMemoryPressureLevel::Critical ||
                      local.pressure == rhi::GpuMemoryPressureLevel::OutOfBudget;
    if (plan.blocks.empty()) {
        physicalizedTransientSlot_ = false;
        memory.sampleRevision = local.revision;
        memory.growthBudgetBytes = growth;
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
        .reconcileCachedBlocks = true,
        .deferRhiResourceRelease = true,
        .debugNamePrefix = "forward_transient",
        .trimUnusedCachedEntries = trim,
        .growthBudgetBytes = growth,
        .sampleRevision = local.revision,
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
    physicalizedTransientSlot_ = true;
    if (!compilePlan.queuePlan.batches.empty()) {
        physicalization.retirePartialSubmission =
            [this, slot](rhi::GpuRetirementToken token) -> Result<void> {
            if (token.frontier.values[rhi::QueueIndex(rhi::GpuQueueClass::Graphics)] != 0) {
                for (auto& entry : localShadowWorlds_)
                    if (auto* plane = entry.second->planeSlot)
                        plane->lastUse = token;
                if (indexedMaterialLease_) {
                    DUCT_TRY(device_.gpuRuntime->SubmitIndexedVersion(
                        std::move(*indexedMaterialLease_), token));
                    indexedMaterialLease_.reset();
                }
            }
            physicalizedTransientSlot_ = false;
            for (auto* view : activeViews_)
                view->targets.EndFrame(false);
            return transientPool_->RetirePartialSubmission(slot, *device_.rhiDevice, *ledgerSink_,
                                                           token);
        };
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
        if (view->activeLights) {
            view->activeLights->allocatedFrame = 0;
            view->activeLights->lastUse = token;
            view->activeLights->computeSubmitted = false;
        }
    }
    if (indexedMaterialLease_) {
        DUCT_TRY(
            device_.gpuRuntime->SubmitIndexedVersion(std::move(*indexedMaterialLease_), token));
        indexedMaterialLease_.reset();
    }
    for (auto* uploads : {&previewUploads_, &sceneUploads_}) {
        if (*uploads) {
            DUCT_TRY(residency_->SubmitFrameUploadTransaction(**uploads, token));
            uploads->reset();
        }
    }
    frameDiagnostics_.materialResidentBytes =
        static_cast<std::size_t>(residency_->Metrics().current.materialBytes);
    if (!std::exchange(physicalizedTransientSlot_, false)) {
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
    DUCT_TRY(CancelPreparedUploads());
    if (!std::exchange(physicalizedTransientSlot_, false)) {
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
