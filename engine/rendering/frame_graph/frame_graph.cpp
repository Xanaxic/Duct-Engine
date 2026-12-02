#include "frame_graph.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/core/profiler/profiler.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::frame_graph {

auto ShaderReadStagesFor(FrameAccessStage stage) noexcept -> rhi::ShaderStageMask {
    switch (stage) {
    case FrameAccessStage::VertexShader:
        return rhi::ShaderStageMask::Vertex;
    case FrameAccessStage::ComputeShader:
        return rhi::ShaderStageMask::Compute;
    case FrameAccessStage::AccelerationStructureBuild:
        return rhi::ShaderStageMask::None;
    case FrameAccessStage::FragmentShader:
    case FrameAccessStage::Unknown:
    case FrameAccessStage::ColorAttachment:
    case FrameAccessStage::DepthStencilAttachment:
    case FrameAccessStage::Transfer:
        break;
    }
    return rhi::ShaderStageMask::Fragment;
}

namespace {

[[nodiscard]] bool PassHasUseKind(const Builder::PassDeclaration& pass, UseKind kind) noexcept {
    for (const auto& use : pass.uses) {
        if (use.kind == kind) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool PassHasDepthAttachmentUse(const Builder::PassDeclaration& pass) noexcept {
    return PassHasUseKind(pass, UseKind::DepthAttachment) ||
           PassHasUseKind(pass, UseKind::DepthReadAttachment);
}

[[nodiscard]] auto ValidateTransientTextureDesc(const TextureDesc& desc) -> Result<void> {
    if (desc.width == 0 || desc.height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::CreateTexture: extent must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.format == rhi::Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::CreateTexture: format must be defined",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.importedOwnership != ImportedResourceOwnership::Unknown) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Builder::CreateTexture: transient texture cannot declare imported "
            "ownership",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.lifetime != FrameResourceLifetime::Transient) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Builder::CreateTexture: transient texture must use Transient lifetime",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.depth == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::CreateTexture: depth must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.mipLevels == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::CreateTexture: mipLevels must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.arrayLayers == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::CreateTexture: arrayLayers must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.samples == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::CreateTexture: samples must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.usage == rhi::TextureUsage::None) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::CreateTexture: usage must not be None",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateTransientBufferDesc(const BufferDesc& desc) -> Result<void> {
    if (desc.sizeBytes == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::CreateBuffer: sizeBytes must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.usage == rhi::BufferUsage::None) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::CreateBuffer: usage must not be None",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.importedOwnership != ImportedResourceOwnership::Unknown) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Builder::CreateBuffer: transient buffer cannot declare imported ownership",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.lifetime != FrameResourceLifetime::Transient) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Builder::CreateBuffer: transient buffer must use Transient lifetime",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto IsTextureBarrierResource(ResourceKind kind) noexcept -> bool {
    switch (kind) {
    case ResourceKind::ImportedPresentationTarget:
    case ResourceKind::ImportedTexture:
    case ResourceKind::TransientTexture:
    case ResourceKind::HistoryTexture:
        return true;
    case ResourceKind::ImportedBuffer:
    case ResourceKind::TransientBuffer:
    case ResourceKind::HistoryBuffer:
    case ResourceKind::AccelerationStructure:
    case ResourceKind::ScratchBuffer:
        return false;
    }
    return false;
}

[[nodiscard]] auto IsBufferBarrierResource(ResourceKind kind) noexcept -> bool {
    switch (kind) {
    case ResourceKind::ImportedBuffer:
    case ResourceKind::TransientBuffer:
    case ResourceKind::HistoryBuffer:
    case ResourceKind::ScratchBuffer:
        return true;
    case ResourceKind::ImportedPresentationTarget:
    case ResourceKind::ImportedTexture:
    case ResourceKind::TransientTexture:
    case ResourceKind::HistoryTexture:
    case ResourceKind::AccelerationStructure:
        return false;
    }
    return false;
}

[[nodiscard]] auto ResolveBarrierDesc(const CompilePlan& plan,
                                      const Physicalization& physicalization,
                                      const Barrier& barrier) -> Result<rhi::ResourceBarrierDesc> {
    const auto* record = FindResourceRecord(plan, barrier.resource);
    if (record == nullptr) {
        return Result<rhi::ResourceBarrierDesc>::Err(
            ErrorCode::InvalidData,
            "FrameGraph::Execute: barrier references unknown resource " +
                std::to_string(barrier.resource),
            duct::ErrorSubsystem::Rendering);
    }
    const char* resourceName = record->name.empty() ? "<unnamed>" : record->name.c_str();
    rhi::ResourceState physicalBefore = barrier.srcState;
    if (barrier.srcState == rhi::ResourceState::Undefined) {
        const auto physicalInitial = physicalization.initialStates.find(barrier.resource);
        if (physicalInitial != physicalization.initialStates.end()) {
            physicalBefore = physicalInitial->second;
        }
    }
    if (IsTextureBarrierResource(record->kind)) {
        rhi::RenderingAttachmentTarget target{};
        if (record->kind == ResourceKind::ImportedPresentationTarget) {
            target = rhi::RenderingAttachmentTarget{
                .kind = rhi::RenderingAttachmentTargetKind::PresentationTarget,
                .presentationTarget = record->presentationTarget,
            };
        } else {
            // Transient/history textures resolve their physical handle from the physicalization
            // map, matching ExecuteContext::ResolveTexture. Imported textures use the compile
            // plan's embedded handle.
            rhi::TextureHandle physicalTexture = record->texture;
            if (record->kind == ResourceKind::TransientTexture ||
                record->kind == ResourceKind::HistoryTexture) {
                const auto it = physicalization.textureHandles.find(barrier.resource);
                if (it != physicalization.textureHandles.end()) {
                    physicalTexture = it->second;
                }
            }
            if (!physicalTexture.IsValid()) {
                return Result<rhi::ResourceBarrierDesc>::Err(
                    ErrorCode::InvalidData,
                    "FrameGraph::Execute: barrier for texture resource " +
                        std::to_string(barrier.resource) + " ('" + resourceName +
                        "') requires a physical texture handle",
                    duct::ErrorSubsystem::Rendering);
            }
            target = rhi::RenderingAttachmentTarget{
                .kind = rhi::RenderingAttachmentTargetKind::Texture,
                .texture = physicalTexture,
            };
        }
        return Result<rhi::ResourceBarrierDesc>::Ok(rhi::ResourceBarrierDesc{
            .kind = rhi::ResourceBarrierKind::Texture,
            .texture = target,
            .before = physicalBefore,
            .after = barrier.dstState,
            .shaderReadSrcStages = barrier.srcShaderReadStages,
            .shaderReadDstStages = barrier.dstShaderReadStages,
            .debugName = resourceName,
        });
    }

    if (IsBufferBarrierResource(record->kind)) {
        // Transient buffers resolve their physical handle from the physicalization map,
        // matching ExecuteContext::ResolveBuffer. Imported buffers use the compile plan's
        // embedded handle.
        rhi::BufferHandle physicalBuffer = record->buffer;
        if (record->kind == ResourceKind::TransientBuffer ||
            record->kind == ResourceKind::ScratchBuffer) {
            const auto it = physicalization.bufferHandles.find(barrier.resource);
            if (it != physicalization.bufferHandles.end()) {
                physicalBuffer = it->second;
            }
        }
        if (!physicalBuffer.IsValid()) {
            return Result<rhi::ResourceBarrierDesc>::Err(
                ErrorCode::InvalidData,
                "FrameGraph::Execute: barrier for buffer resource " +
                    std::to_string(barrier.resource) + " ('" + resourceName +
                    "') requires a physical buffer handle",
                duct::ErrorSubsystem::Rendering);
        }
        return Result<rhi::ResourceBarrierDesc>::Ok(rhi::ResourceBarrierDesc{
            .kind = rhi::ResourceBarrierKind::Buffer,
            .buffer = physicalBuffer,
            .before = physicalBefore,
            .after = barrier.dstState,
            .shaderReadSrcStages = barrier.srcShaderReadStages,
            .shaderReadDstStages = barrier.dstShaderReadStages,
            .debugName = resourceName,
        });
    }

    if (record->kind == ResourceKind::AccelerationStructure) {
        if (record->accelerationStructure.IsValid()) {
            return Result<rhi::ResourceBarrierDesc>::Ok({
                .kind = rhi::ResourceBarrierKind::AccelerationStructure,
                .accelerationStructure = record->accelerationStructure,
                .before = physicalBefore,
                .after = barrier.dstState,
                .shaderReadSrcStages = barrier.srcShaderReadStages,
                .shaderReadDstStages = barrier.dstShaderReadStages,
                .debugName = resourceName,
            });
        }
        return Result<rhi::ResourceBarrierDesc>::Err(
            ErrorCode::InvalidData,
            "FrameGraph::Execute: barrier for acceleration-structure resource " +
                std::to_string(barrier.resource) + " ('" + resourceName +
                "') requires a physical acceleration-structure handle",
            duct::ErrorSubsystem::Rendering);
    }

    return Result<rhi::ResourceBarrierDesc>::Err(
        ErrorCode::InvalidData,
        "FrameGraph::Execute: unsupported barrier resource kind for " +
            std::to_string(barrier.resource) + " ('" + resourceName + "')",
        duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] bool IsActivatedStorageWrite(const Barrier& barrier,
                                           std::span<const AliasBarrier> activations) noexcept {
    // Vulkan records a full-range UNDEFINED -> GENERAL alias activation with memory write
    // visibility already established. The following initial GENERAL transition would add
    // no dependency. Later UAV barriers and all ownership transfers are kept.
    return barrier.srcState == rhi::ResourceState::Undefined &&
           barrier.dstState == rhi::ResourceState::ShaderWrite &&
           std::ranges::any_of(activations, [&](const AliasBarrier& alias) {
               return alias.after.kind == rhi::AliasedResourceKind::Texture &&
                      alias.afterResource == barrier.resource;
           });
}

[[nodiscard]] auto ExecuteBarrierBatch(const CompilePlan& plan,
                                       const Physicalization& physicalization,
                                       rhi::CommandList& commandList, std::uint32_t passIndex,
                                       std::span<const AliasBarrier> activations = {})
    -> Result<void> {
    std::vector<rhi::ResourceBarrierDesc> resolved;
    for (const auto& barrier : plan.barriers) {
        if (barrier.beforePassIndex != passIndex || IsActivatedStorageWrite(barrier, activations))
            continue;
        DUCT_TRY_ASSIGN(auto desc, ResolveBarrierDesc(plan, physicalization, barrier));
        resolved.push_back(desc);
    }
    if (resolved.empty())
        return Result<void>::Ok();

    auto transition = commandList.TransitionResources(resolved);
    if (transition.IsErr()) {
        const std::string_view passName = passIndex == kInvalidPassIndex
                                              ? std::string_view{"<final barriers>"}
                                              : std::string_view{plan.passes[passIndex].name};
        std::string context = "FrameGraph::Execute: resource barrier batch failed at '";
        context.append(passName).append("' (resources: ");
        for (std::size_t i = 0; i < resolved.size(); ++i) {
            if (i != 0)
                context.append(", ");
            context.append(resolved[i].debugName);
        }
        context.push_back(')');
        return duct::PropagateError(std::move(transition).TakeError(), std::move(context));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto RhiQueue(FrameQueueIntent intent) noexcept -> rhi::GpuQueueClass {
    if (intent == FrameQueueIntent::Copy)
        return rhi::GpuQueueClass::Copy;
    if (intent == FrameQueueIntent::Compute)
        return rhi::GpuQueueClass::Compute;
    return rhi::GpuQueueClass::Graphics;
}

[[nodiscard]] auto ExecuteQueueBarriers(const CompilePlan& plan,
                                        const Physicalization& physicalization,
                                        rhi::CommandList& commands, const QueueBatch& batch,
                                        std::uint32_t pass, rhi::Backend backend, bool afterPass,
                                        std::span<const AliasBarrier> activations = {})
    -> Result<void> {
    const bool d3d = backend == rhi::Backend::D3D12;
    const bool nativeCopy = d3d && batch.queue == rhi::GpuQueueClass::Copy;
    std::vector<rhi::ResourceBarrierDesc> barriers;
    std::vector<rhi::ResourceBarrierDesc> entry;
    for (const auto& barrier : plan.barriers) {
        if (!afterPass && barrier.beforePassIndex != pass)
            continue;
        const bool final = barrier.beforePassIndex == kInvalidPassIndex;
        const auto handoff =
            !final && barrier.srcQueue != barrier.dstQueue
                ? std::ranges::find_if(plan.queuePlan.syncPoints,
                                       [&](auto& sync) {
                                           return sync.resource == barrier.resource &&
                                                  sync.beforePassIndex == barrier.beforePassIndex;
                                       })
                : plan.queuePlan.syncPoints.end();
        const bool transfer = handoff != plan.queuePlan.syncPoints.end();
        if (!afterPass) {
            if (!transfer && IsActivatedStorageWrite(barrier, activations))
                continue;
        } else if (final) {
            const auto resource = std::ranges::lower_bound(
                plan.queuePlan.resources, barrier.resource, {}, &QueueResourceUse::resource);
            if (resource == plan.queuePlan.resources.end() ||
                resource->resource != barrier.resource || resource->lastPass != pass)
                continue;
        } else if (!transfer || handoff->afterPassIndex != pass) {
            continue;
        }

        DUCT_TRY_ASSIGN(auto desc, ResolveBarrierDesc(plan, physicalization, barrier));
        if (transfer) {
            if (handoff->exclusiveHandoff) {
                desc.releaseQueue = RhiQueue(handoff->srcQueue);
                desc.acquireQueue = RhiQueue(handoff->dstQueue);
            } else if (d3d && desc.kind != rhi::ResourceBarrierKind::AccelerationStructure) {
                if (afterPass) {
                    if (nativeCopy) // Promotion decays at ExecuteCommandLists.
                        continue;
                    desc.after = rhi::ResourceState::Common;
                } else {
                    desc.before = rhi::ResourceState::Common;
                    auto prediction = desc;
                    prediction.after = prediction.before;
                    entry.push_back(prediction);
                }
            } else if (afterPass) {
                continue;
            }
        }
        if (!nativeCopy)
            barriers.push_back(desc);
    }
    if (!entry.empty())
        DUCT_TRY(commands.ExpectBatchEntryStates(entry));
    if (!barriers.empty())
        DUCT_TRY(commands.TransitionResources(barriers));
    return Result<void>::Ok();
}

} // namespace

auto ExecuteContext::ResolveTexture(ResourceHandle resource, FrameAccessIntent intent) const
    -> Result<rhi::TextureHandle> {
    bool declaredForPass = false;
    for (const auto& use : pass.uses) {
        if (use.resource != resource) {
            continue;
        }
        if (use.intent == intent) {
            declaredForPass = true;
            break;
        }
    }
    if (!declaredForPass) {
        return Result<rhi::TextureHandle>::Err(ErrorCode::InvalidData,
                                               "FrameGraph ExecuteContext: pass '" + pass.name +
                                                   "' attempted undeclared resource access " +
                                                   std::to_string(resource),
                                               duct::ErrorSubsystem::Rendering);
    }
    if (const auto* record = FindResourceRecord(plan, resource)) {
        if (record->kind == ResourceKind::ImportedPresentationTarget) {
            return Result<rhi::TextureHandle>::Err(
                ErrorCode::InvalidData,
                "FrameGraph ExecuteContext: presentation target has no persistent texture handle",
                duct::ErrorSubsystem::Rendering);
        }
        // Transient textures must be resolved from physicalization. If the physicalization is
        // empty or does not contain this resource, fail explicitly.
        if (record->kind == ResourceKind::TransientTexture ||
            record->kind == ResourceKind::HistoryTexture) {
            const auto it = physicalization.textureHandles.find(resource);
            if (it == physicalization.textureHandles.end()) {
                if (record->texture.IsValid()) {
                    return Result<rhi::TextureHandle>::Ok(record->texture);
                }
                return Result<rhi::TextureHandle>::Err(
                    ErrorCode::InvalidData,
                    "FrameGraph ExecuteContext: transient texture resource " +
                        std::to_string(resource) +
                        " has no physical texture handle (physicalization required)",
                    duct::ErrorSubsystem::Rendering);
            }
            return Result<rhi::TextureHandle>::Ok(it->second);
        }
        if (!record->texture.IsValid()) {
            return Result<rhi::TextureHandle>::Err(ErrorCode::InvalidData,
                                                   "FrameGraph ExecuteContext: resource " +
                                                       std::to_string(resource) +
                                                       " has no valid imported texture",
                                                   duct::ErrorSubsystem::Rendering);
        }
        return Result<rhi::TextureHandle>::Ok(record->texture);
    }
    return Result<rhi::TextureHandle>::Err(ErrorCode::InvalidData,
                                           "FrameGraph ExecuteContext: resource " +
                                               std::to_string(resource) +
                                               " is not in the compile plan",
                                           duct::ErrorSubsystem::Rendering);
}

auto ExecuteContext::ResolveAccelerationStructure(ResourceHandle resource,
                                                  FrameAccessIntent intent) const
    -> Result<rhi::AccelerationStructureHandle> {
    const auto* record = FindResourceRecord(plan, resource);
    if (record && record->kind == ResourceKind::AccelerationStructure &&
        record->accelerationStructure.IsValid() &&
        std::ranges::any_of(pass.uses, [&](const auto& use) {
            return use.resource == resource && use.intent == intent;
        })) {
        return Result<rhi::AccelerationStructureHandle>::Ok(record->accelerationStructure);
    }
    return Result<rhi::AccelerationStructureHandle>::Err(
        ErrorCode::InvalidData, "FrameGraph: AS access is undeclared or has no physical handle",
        ErrorSubsystem::Rendering);
}

auto ExecuteContext::ResolveBuffer(ResourceHandle resource, FrameAccessIntent intent) const
    -> Result<rhi::BufferHandle> {
    bool declaredForPass = false;
    for (const auto& use : pass.uses) {
        if (use.scratch == resource && intent == FrameAccessIntent::Write) {
            declaredForPass = true;
            break;
        }
        if (use.resource != resource) {
            continue;
        }
        if (use.intent == intent) {
            declaredForPass = true;
            break;
        }
    }
    if (!declaredForPass) {
        return Result<rhi::BufferHandle>::Err(ErrorCode::InvalidData,
                                              "FrameGraph ExecuteContext: pass '" + pass.name +
                                                  "' attempted undeclared buffer access " +
                                                  std::to_string(resource),
                                              duct::ErrorSubsystem::Rendering);
    }
    if (const auto* record = FindResourceRecord(plan, resource)) {
        if (record->kind != ResourceKind::ImportedBuffer &&
            record->kind != ResourceKind::TransientBuffer &&
            record->kind != ResourceKind::HistoryBuffer &&
            record->kind != ResourceKind::ScratchBuffer) {
            return Result<rhi::BufferHandle>::Err(ErrorCode::InvalidData,
                                                  "FrameGraph ExecuteContext: resource " +
                                                      std::to_string(resource) + " is not a buffer",
                                                  duct::ErrorSubsystem::Rendering);
        }
        // Transient/scratch buffers must be resolved from physicalization.
        if (record->kind == ResourceKind::TransientBuffer ||
            record->kind == ResourceKind::ScratchBuffer) {
            const auto it = physicalization.bufferHandles.find(resource);
            if (it == physicalization.bufferHandles.end()) {
                if (record->buffer.IsValid()) {
                    return Result<rhi::BufferHandle>::Ok(record->buffer);
                }
                return Result<rhi::BufferHandle>::Err(
                    ErrorCode::InvalidData,
                    "FrameGraph ExecuteContext: transient buffer resource " +
                        std::to_string(resource) +
                        " has no physical buffer handle (physicalization required)",
                    duct::ErrorSubsystem::Rendering);
            }
            return Result<rhi::BufferHandle>::Ok(it->second);
        }
        if (!record->buffer.IsValid()) {
            return Result<rhi::BufferHandle>::Err(ErrorCode::InvalidData,
                                                  "FrameGraph ExecuteContext: resource " +
                                                      std::to_string(resource) +
                                                      " has no valid imported buffer",
                                                  duct::ErrorSubsystem::Rendering);
        }
        return Result<rhi::BufferHandle>::Ok(record->buffer);
    }
    return Result<rhi::BufferHandle>::Err(ErrorCode::InvalidData,
                                          "FrameGraph ExecuteContext: resource " +
                                              std::to_string(resource) +
                                              " is not in the compile plan",
                                          duct::ErrorSubsystem::Rendering);
}

auto ExecuteContext::ResolveAttachmentFinalState(ResourceHandle resource) const
    -> Result<rhi::ResourceState> {
    const ResourceUse* currentUse = nullptr;
    for (const auto& use : pass.uses) {
        if (use.resource == resource && use.intent == FrameAccessIntent::Write) {
            currentUse = &use;
            break;
        }
    }
    if (currentUse == nullptr) {
        return Result<rhi::ResourceState>::Err(
            ErrorCode::InvalidData,
            "FrameGraph ExecuteContext: pass '" + pass.name +
                "' requested final state for a resource it does not write",
            duct::ErrorSubsystem::Rendering);
    }

    for (const auto& barrier : plan.barriers) {
        if (barrier.resource != resource) {
            continue;
        }
        if (barrier.beforePassIndex == kInvalidPassIndex ||
            barrier.beforePassIndex > pass.passIndex) {
            return Result<rhi::ResourceState>::Ok(barrier.dstState);
        }
    }

    if (const auto* record = FindResourceRecord(plan, resource);
        record != nullptr && record->finalState != rhi::ResourceState::Undefined) {
        return Result<rhi::ResourceState>::Ok(record->finalState);
    }

    return Result<rhi::ResourceState>::Ok(currentUse->state);
}

// ── Builder ─────────────────────────────────────────────

auto Builder::CreateTexture(const TextureDesc& desc) -> Result<ResourceHandle> {
    DUCT_TRY(ValidateTransientTextureDesc(desc));
    if (desc.dimension == rhi::TextureDimension::Texture3D)
        DUCT_TRY(detail::ValidateVolumeTextureDesc(desc));
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = ResourceKind::TransientTexture,
        .name = desc.debugName ? desc.debugName : "",
        .desc = desc,
    });
    Touch();
    return Result<ResourceHandle>::Ok(handle);
}

auto Builder::CreateBuffer(const BufferDesc& desc) -> Result<ResourceHandle> {
    DUCT_TRY(ValidateTransientBufferDesc(desc));
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = ResourceKind::TransientBuffer,
        .name = desc.debugName ? desc.debugName : "",
        .bufferDesc = desc,
    });
    Touch();
    return Result<ResourceHandle>::Ok(handle);
}

auto Builder::CreateAccelerationStructure(const AccelerationStructureResourceDesc& desc)
    -> Result<ResourceHandle> {
    if (desc.sizeBytes == 0) {
        return Result<ResourceHandle>::Err(
            ErrorCode::InvalidData,
            "Builder::CreateAccelerationStructure: sizeBytes must be non-zero",
            duct::ErrorSubsystem::Rendering);
    }
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = ResourceKind::AccelerationStructure,
        .name = desc.debugName ? desc.debugName : "",
        .accelerationStructureDesc = desc,
    });
    Touch();
    return Result<ResourceHandle>::Ok(handle);
}

auto Builder::CreateScratchBuffer(const ScratchBufferLifetime& desc) -> Result<ResourceHandle> {
    if (desc.sizeBytes == 0) {
        return Result<ResourceHandle>::Err(
            ErrorCode::InvalidData, "Builder::CreateScratchBuffer: sizeBytes must be non-zero",
            duct::ErrorSubsystem::Rendering);
    }
    if (const auto workspace = desc.workspace.lock();
        workspace && desc.sizeBytes > workspace->capacityBytes)
        return Result<ResourceHandle>::Err(
            ErrorCode::InvalidData, "Builder::CreateScratchBuffer: request exceeds lease capacity",
            duct::ErrorSubsystem::Rendering);
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = ResourceKind::ScratchBuffer,
        .name = desc.debugName ? desc.debugName : "",
        .scratchDesc = desc,
    });
    Touch();
    return Result<ResourceHandle>::Ok(handle);
}

auto Builder::ImportPresentationTarget(const char* name, rhi::PresentationTargetHandle target,
                                       const rhi::PresentationTargetInfo& acquiredInfo,
                                       rhi::FrameResourceContext frameResource)
    -> Result<ResourceHandle> {
    if (!target.IsValid()) {
        return Result<ResourceHandle>::Err(
            ErrorCode::InvalidData, "Builder::ImportPresentationTarget requires a valid target",
            duct::ErrorSubsystem::Rendering);
    }
    if (!acquiredInfo.windowId.IsValid() || acquiredInfo.width == 0 || acquiredInfo.height == 0 ||
        acquiredInfo.colorFormat == rhi::Format::Undefined) {
        return Result<ResourceHandle>::Err(
            ErrorCode::InvalidData,
            "Builder::ImportPresentationTarget requires exact acquired target info",
            duct::ErrorSubsystem::Rendering);
    }
    if (frameResource.framesInFlight == 0 || frameResource.frameSerial == 0 ||
        frameResource.frameSlot >= frameResource.framesInFlight) {
        return Result<ResourceHandle>::Err(
            ErrorCode::InvalidData,
            "Builder::ImportPresentationTarget requires a valid device frame context",
            duct::ErrorSubsystem::Rendering);
    }
    for (const auto& resource : resources_) {
        if (resource.kind == ResourceKind::ImportedPresentationTarget &&
            resource.presentationTarget == target) {
            return Result<ResourceHandle>::Err(
                ErrorCode::AlreadyExists,
                "Builder::ImportPresentationTarget rejects duplicate target imports",
                duct::ErrorSubsystem::Rendering);
        }
    }

    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = ResourceKind::ImportedPresentationTarget,
        .name = name ? name : "",
        .desc =
            TextureDesc{
                .width = acquiredInfo.width,
                .height = acquiredInfo.height,
                .usage = rhi::TextureUsage::ColorAttachment,
                .format = acquiredInfo.colorFormat,
                .initialState = rhi::ResourceState::Present,
                .importedOwnership = ImportedResourceOwnership::PresentationTarget,
                .lifetime = FrameResourceLifetime::ImportedCurrentFrame,
                .outputKind = FrameOutputKind::PresentationTarget,
                .outputPolicy = FrameOutputPolicy::DirectPresent,
                .frameSerial = frameResource.frameSerial,
                .frameSlot = frameResource.frameSlot,
            },
        .presentationTarget = target,
    });
    Touch();
    return Result<ResourceHandle>::Ok(handle);
}

auto ExecuteContext::ResolvePresentationTarget(ResourceHandle resource,
                                               FrameAccessIntent intent) const
    -> Result<rhi::PresentationTargetHandle> {
    bool declaredForPass = false;
    for (const auto& use : pass.uses) {
        if (use.resource == resource && use.intent == intent) {
            declaredForPass = true;
            break;
        }
    }
    if (!declaredForPass) {
        return Result<rhi::PresentationTargetHandle>::Err(
            ErrorCode::InvalidData,
            "FrameGraph ExecuteContext: pass '" + pass.name +
                "' attempted undeclared presentation-target access " + std::to_string(resource),
            duct::ErrorSubsystem::Rendering);
    }
    const auto* record = FindResourceRecord(plan, resource);
    if (record == nullptr || record->kind != ResourceKind::ImportedPresentationTarget ||
        !record->presentationTarget.IsValid()) {
        return Result<rhi::PresentationTargetHandle>::Err(
            ErrorCode::InvalidData,
            "FrameGraph ExecuteContext: resource " + std::to_string(resource) +
                " is not an imported presentation target",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<rhi::PresentationTargetHandle>::Ok(record->presentationTarget);
}

auto Builder::ImportTexture(const char* name, rhi::TextureHandle texture, const TextureDesc& desc)
    -> ResourceHandle {
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = ResourceKind::ImportedTexture,
        .name = name ? name : "",
        .desc = desc,
        .texture = texture,
    });
    Touch();
    return handle;
}

auto Builder::ImportAccelerationStructure(const char* name,
                                          rhi::AccelerationStructureHandle structure,
                                          const AccelerationStructureResourceDesc& desc)
    -> Result<ResourceHandle> {
    if (!structure.IsValid() || desc.sizeBytes == 0 ||
        !rhi::IsAccelerationStructureBarrierState(desc.initialState, true)) {
        return Result<ResourceHandle>::Err(ErrorCode::InvalidData, "Invalid FrameGraph AS import",
                                           ErrorSubsystem::Rendering);
    }
    for (const auto& resource : resources_) {
        if (resource.accelerationStructure != structure)
            continue;
        const auto& existing = resource.accelerationStructureDesc;
        if (existing.sizeBytes != desc.sizeBytes || existing.initialState != desc.initialState ||
            existing.initialReadStages != desc.initialReadStages) {
            return Result<ResourceHandle>::Err(ErrorCode::InvalidData,
                                               "Conflicting FrameGraph AS imports",
                                               ErrorSubsystem::Rendering);
        }
        return Result<ResourceHandle>::Ok(resource.handle);
    }
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{.handle = handle,
                                             .kind = ResourceKind::AccelerationStructure,
                                             .name = name ? name : "",
                                             .accelerationStructureDesc = desc,
                                             .accelerationStructure = structure});
    Touch();
    return Result<ResourceHandle>::Ok(handle);
}

auto Builder::ImportBuffer(const char* name, rhi::BufferHandle buffer, const BufferDesc& desc)
    -> ResourceHandle {
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = ResourceKind::ImportedBuffer,
        .name = name ? name : "",
        .bufferDesc = desc,
        .buffer = buffer,
    });
    Touch();
    return handle;
}

auto Builder::ImportHistoryTexture(const char* name, rhi::TextureHandle texture,
                                   const TextureDesc& desc, const HistoryResourceDesc& history)
    -> ResourceHandle {
    auto historyDesc = desc;
    historyDesc.lifetime = FrameResourceLifetime::HistoryPersistent;
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = ResourceKind::HistoryTexture,
        .name = name ? name : "",
        .desc = historyDesc,
        .historyDesc = history,
        .texture = texture,
    });
    Touch();
    return handle;
}

auto Builder::ImportHistoryBuffer(const char* name, rhi::BufferHandle buffer,
                                  const BufferDesc& desc, const HistoryResourceDesc& history)
    -> ResourceHandle {
    auto historyDesc = desc;
    historyDesc.lifetime = FrameResourceLifetime::HistoryPersistent;
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = ResourceKind::HistoryBuffer,
        .name = name ? name : "",
        .bufferDesc = historyDesc,
        .historyDesc = history,
        .buffer = buffer,
    });
    Touch();
    return handle;
}

auto Builder::Read(ResourceHandle resource, rhi::ResourceState state, FrameAccessStage stage,
                   FrameQueueIntent queue) -> Result<void> {
    auto validation = ValidateAccess(resource, state, "Read", stage, queue);
    if (validation.IsErr()) {
        return validation;
    }
    declarations_.back().uses.push_back(ResourceUse{
        .resource = resource,
        .state = state,
        .kind = UseKind::Read,
        .intent = FrameAccessIntent::Read,
        .stage = stage,
        .queue = queue,
    });
    Touch();
    return Result<void>::Ok();
}

auto Builder::Write(ResourceHandle resource, rhi::ResourceState state, FrameAccessStage stage,
                    FrameQueueIntent queue, bool fullOverwrite) -> Result<void> {
    auto validation = ValidateAccess(resource, state, "Write", stage, queue);
    if (validation.IsErr()) {
        return validation;
    }
    if (fullOverwrite) {
        const auto& target = *FindResourceDeclaration(resource);
        constexpr auto attachments =
            rhi::TextureUsage::ColorAttachment | rhi::TextureUsage::DepthStencilAttachment;
        if (target.kind != ResourceKind::TransientTexture ||
            !rhi::HasAnyFlag(target.desc.usage, rhi::TextureUsage::Storage) ||
            rhi::HasAnyFlag(target.desc.usage, attachments) ||
            state != rhi::ResourceState::ShaderWrite || stage != FrameAccessStage::ComputeShader) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Builder::Write: full overwrite requires a non-attachment transient storage image",
                ErrorSubsystem::Rendering);
        }
    }
    declarations_.back().uses.push_back(ResourceUse{
        .resource = resource,
        .state = state,
        .kind = UseKind::Write,
        .intent = FrameAccessIntent::Write,
        .stage = stage,
        .queue = queue,
        .fullOverwrite = fullOverwrite,
    });
    Touch();
    return Result<void>::Ok();
}

auto Builder::ReadWriteStorage(ResourceHandle resource) -> Result<void> {
    constexpr auto state = rhi::ResourceState::ShaderWrite;
    constexpr auto stage = FrameAccessStage::ComputeShader;
    const auto queue = !declarations_.empty() && declarations_.back().options.preferredQueue ==
                                                     rhi::GpuQueueClass::Compute
                           ? FrameQueueIntent::Compute
                           : FrameQueueIntent::Graphics;
    DUCT_TRY(ValidateAccess(resource, state, "ReadWriteStorage", stage, queue));
    auto& pass = declarations_.back();
    const auto& declared = *FindResourceDeclaration(resource);
    const bool storageBuffer =
        IsBufferBarrierResource(declared.kind) &&
        rhi::HasAnyFlag(declared.bufferDesc.usage, rhi::BufferUsage::Storage);
    const bool storageTexture = IsTextureBarrierResource(declared.kind) &&
                                declared.kind != ResourceKind::ImportedPresentationTarget &&
                                rhi::HasAnyFlag(declared.desc.usage, rhi::TextureUsage::Storage);
    if (pass.type != PassType::Compute || (!storageBuffer && !storageTexture)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ReadWriteStorage requires a compute pass and a Storage buffer or texture",
            ErrorSubsystem::Rendering);
    }
    pass.uses.push_back({.resource = resource,
                         .state = state,
                         .kind = UseKind::ReadWrite,
                         .intent = FrameAccessIntent::ReadWrite,
                         .stage = stage,
                         .queue = queue});
    Touch();
    return Result<void>::Ok();
}

auto Builder::BuildAccelerationStructure(ResourceHandle accelerationStructure,
                                         ResourceHandle scratch, FrameQueueIntent queue)
    -> Result<void> {
    auto validation = ValidateAccess(
        accelerationStructure, rhi::ResourceState::AccelerationStructureBuild,
        "BuildAccelerationStructure", FrameAccessStage::AccelerationStructureBuild, queue);
    if (validation.IsErr()) {
        return validation;
    }
    auto scratchValidation = ValidateResourceHandle(scratch, "BuildAccelerationStructureScratch");
    if (scratchValidation.IsErr()) {
        return scratchValidation;
    }
    declarations_.back().uses.push_back(ResourceUse{
        .resource = accelerationStructure,
        .state = rhi::ResourceState::AccelerationStructureBuild,
        .kind = UseKind::AccelerationStructureBuild,
        .intent = FrameAccessIntent::Write,
        .stage = FrameAccessStage::AccelerationStructureBuild,
        .queue = queue,
        .scratch = scratch,
    });
    Touch();
    return Result<void>::Ok();
}

auto Builder::UpdateAccelerationStructure(ResourceHandle accelerationStructure,
                                          ResourceHandle scratch) -> Result<void> {
    auto validation = ValidateAccess(
        accelerationStructure, rhi::ResourceState::AccelerationStructureBuild,
        "UpdateAccelerationStructure", FrameAccessStage::ComputeShader, FrameQueueIntent::Compute);
    if (validation.IsErr()) {
        return validation;
    }
    auto scratchValidation = ValidateResourceHandle(scratch, "UpdateAccelerationStructureScratch");
    if (scratchValidation.IsErr()) {
        return scratchValidation;
    }
    declarations_.back().uses.push_back(ResourceUse{
        .resource = accelerationStructure,
        .state = rhi::ResourceState::AccelerationStructureBuild,
        .kind = UseKind::AccelerationStructureUpdate,
        .intent = FrameAccessIntent::Write,
        .stage = FrameAccessStage::ComputeShader,
        .queue = FrameQueueIntent::Compute,
        .scratch = scratch,
    });
    Touch();
    return Result<void>::Ok();
}

auto Builder::ReadAccelerationStructure(ResourceHandle accelerationStructure,
                                        FrameAccessStage stage, FrameQueueIntent queue)
    -> Result<void> {
    auto validation =
        ValidateAccess(accelerationStructure, rhi::ResourceState::AccelerationStructureRead,
                       "ReadAccelerationStructure", stage, queue);
    if (validation.IsErr()) {
        return validation;
    }
    declarations_.back().uses.push_back(ResourceUse{
        .resource = accelerationStructure,
        .state = rhi::ResourceState::AccelerationStructureRead,
        .kind = UseKind::AccelerationStructureRead,
        .intent = FrameAccessIntent::Read,
        .stage = stage,
        .queue = queue,
    });
    Touch();
    return Result<void>::Ok();
}

auto Builder::SetColorAttachment(ResourceHandle resource, rhi::LoadOp loadOp, rhi::StoreOp storeOp)
    -> Result<void> {
    if (declarations_.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::SetColorAttachment: no active pass for resource " +
                                     std::to_string(resource),
                                 duct::ErrorSubsystem::Rendering);
    }
    auto& pass = declarations_.back();
    if (PassHasUseKind(pass, UseKind::ColorAttachment)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::SetColorAttachment: pass '" + pass.name +
                                     "' already has a color attachment",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto handleValidation = ValidateResourceHandle(resource, "ColorAttachment");
    if (handleValidation.IsErr()) {
        return handleValidation;
    }
    auto conflictValidation = ValidateNoPassConflict(pass, resource, "ColorAttachment");
    if (conflictValidation.IsErr()) {
        return conflictValidation;
    }
    pass.uses.push_back(ResourceUse{
        .resource = resource,
        .state = rhi::ResourceState::ColorAttachment,
        .kind = UseKind::ColorAttachment,
        .intent = FrameAccessIntent::Write,
        .stage = FrameAccessStage::ColorAttachment,
        .queue = FrameQueueIntent::Graphics,
        .loadOp = loadOp,
        .storeOp = storeOp,
    });
    Touch();
    return Result<void>::Ok();
}

auto Builder::SetDepthAttachment(ResourceHandle resource, rhi::LoadOp loadOp, rhi::StoreOp storeOp)
    -> Result<void> {
    if (declarations_.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::SetDepthAttachment: no active pass for resource " +
                                     std::to_string(resource),
                                 duct::ErrorSubsystem::Rendering);
    }
    auto& pass = declarations_.back();
    if (PassHasDepthAttachmentUse(pass)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::SetDepthAttachment: pass '" + pass.name +
                                     "' already has a depth attachment",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto handleValidation = ValidateResourceHandle(resource, "DepthAttachment");
    if (handleValidation.IsErr()) {
        return handleValidation;
    }
    auto conflictValidation = ValidateNoPassConflict(pass, resource, "DepthAttachment");
    if (conflictValidation.IsErr()) {
        return conflictValidation;
    }
    pass.uses.push_back(ResourceUse{
        .resource = resource,
        .state = rhi::ResourceState::DepthWrite,
        .kind = UseKind::DepthAttachment,
        .intent = FrameAccessIntent::Write,
        .stage = FrameAccessStage::DepthStencilAttachment,
        .queue = FrameQueueIntent::Graphics,
        .loadOp = loadOp,
        .storeOp = storeOp,
    });
    Touch();
    return Result<void>::Ok();
}

auto Builder::SetDepthReadAttachment(ResourceHandle resource, rhi::LoadOp loadOp,
                                     rhi::StoreOp storeOp) -> Result<void> {
    if (declarations_.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::SetDepthReadAttachment: no active pass for resource " +
                                     std::to_string(resource),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (loadOp != rhi::LoadOp::Load) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::SetDepthReadAttachment: read-only depth requires Load",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (storeOp != rhi::StoreOp::None) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Builder::SetDepthReadAttachment: read-only depth requires None storeOp",
            duct::ErrorSubsystem::Rendering);
    }

    auto& pass = declarations_.back();
    if (PassHasDepthAttachmentUse(pass)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::SetDepthReadAttachment: pass '" + pass.name +
                                     "' already has a depth attachment",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto handleValidation = ValidateResourceHandle(resource, "DepthReadAttachment");
    if (handleValidation.IsErr()) {
        return handleValidation;
    }
    auto conflictValidation = ValidateNoPassConflict(pass, resource, "DepthReadAttachment");
    if (conflictValidation.IsErr()) {
        return conflictValidation;
    }
    pass.uses.push_back(ResourceUse{
        .resource = resource,
        .state = rhi::ResourceState::DepthRead,
        .kind = UseKind::DepthReadAttachment,
        .intent = FrameAccessIntent::Read,
        .stage = FrameAccessStage::DepthStencilAttachment,
        .queue = FrameQueueIntent::Graphics,
        .loadOp = loadOp,
        .storeOp = storeOp,
    });
    Touch();
    return Result<void>::Ok();
}

auto Builder::BeginPass(const std::string& name, PassType type, ExecuteCallback execute)
    -> Result<void> {
    return BeginPass(name, type, std::move(execute), {});
}

Builder::OwnerScope::OwnerScope(Builder& builder, profiler::Owner owner) noexcept
    : builder_(builder), previous_(builder.defaultOwner_) {
    builder_.defaultOwner_ = owner;
}

Builder::OwnerScope::~OwnerScope() {
    builder_.defaultOwner_ = previous_;
}

Builder::DisplayNameScope::DisplayNameScope(Builder& builder, std::string_view prefix) noexcept
    : builder_(builder), previous_(builder.displayNamePrefix_) {
    builder_.displayNamePrefix_ = prefix;
}

Builder::DisplayNameScope::~DisplayNameScope() {
    builder_.displayNamePrefix_ = previous_;
}

auto Builder::BeginPass(const std::string& name, PassType type, ExecuteCallback execute,
                        PassOptions options) -> Result<void> {
    if (name.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::BeginPass: pass name must not be empty",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!execute) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::BeginPass: pass '" + name + "' has null callback",
                                 duct::ErrorSubsystem::Rendering);
    }

    PassDeclaration decl;
    decl.name = name;
    decl.type = type;
    decl.execute = std::move(execute);
    decl.owner = options.owner.value_or(defaultOwner_);
    if (options.displayName.empty())
        options.displayName = name;
    else if (!displayNamePrefix_.empty())
        options.displayName = std::string(displayNamePrefix_) + " · " + options.displayName;
    decl.options = std::move(options);
    declarations_.push_back(std::move(decl));
    Touch();
    return Result<void>::Ok();
}

void Builder::Reset() {
    releases_.clear();
    exports_.clear();
    scope_ = Scope{std::make_shared<const Scope::Epoch>()};
    declarations_.clear();
    resources_.clear();
    Touch();
}

auto Builder::NextResourceHandle() const noexcept -> ResourceHandle {
    ResourceHandle next = 0;
    for (const auto& resource : resources_) {
        if (resource.handle >= next && resource.handle != kInvalidResourceHandle) {
            next = resource.handle + 1;
        }
    }
    return next;
}

auto Builder::FindResourceDeclaration(ResourceHandle resource) const noexcept
    -> const ResourceDeclaration* {
    for (const auto& declaration : resources_) {
        if (declaration.handle == resource) {
            return &declaration;
        }
    }
    return nullptr;
}

auto Builder::IsResourceDeclared(ResourceHandle resource) const noexcept -> bool {
    return FindResourceDeclaration(resource) != nullptr;
}

auto Builder::FindResourceDeclarationFor(ResourceHandle resource) const noexcept
    -> const ResourceDeclaration* {
    return FindResourceDeclaration(resource);
}

auto Builder::ValidateResourceHandle(ResourceHandle resource, const char* accessKind) const
    -> Result<void> {
    const auto passName = declarations_.empty() ? std::string{} : declarations_.back().name;
    if (resource == kInvalidResourceHandle) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::" + std::string(accessKind) + ": pass '" + passName +
                                     "' references invalid resource handle",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (FindResourceDeclaration(resource) == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::" + std::string(accessKind) + ": pass '" + passName +
                                     "' references unknown resource handle " +
                                     std::to_string(resource),
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto Builder::ValidateAccess(ResourceHandle resource, rhi::ResourceState state,
                             const char* accessKind, FrameAccessStage stage,
                             FrameQueueIntent queue) const -> Result<void> {
    if (declarations_.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::" + std::string(accessKind) +
                                     ": no active pass for resource " + std::to_string(resource),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (state == rhi::ResourceState::Undefined) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Builder::" + std::string(accessKind) + ": pass '" + declarations_.back().name +
                "' uses undefined resource state for resource " + std::to_string(resource),
            duct::ErrorSubsystem::Rendering);
    }
    if (stage == FrameAccessStage::Unknown) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Builder::" + std::string(accessKind) + ": pass '" + declarations_.back().name +
                "' must declare a concrete access stage for resource " + std::to_string(resource),
            duct::ErrorSubsystem::Rendering);
    }
    if (queue == FrameQueueIntent::Unknown) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Builder::" + std::string(accessKind) + ": pass '" + declarations_.back().name +
                "' must declare a concrete queue intent for resource " + std::to_string(resource),
            duct::ErrorSubsystem::Rendering);
    }
    auto handleValidation = ValidateResourceHandle(resource, accessKind);
    if (handleValidation.IsErr()) {
        return handleValidation;
    }
    const auto& declaration = *FindResourceDeclaration(resource);
    if (state == rhi::ResourceState::ShaderWrite && IsTextureBarrierResource(declaration.kind) &&
        (!rhi::HasAnyFlag(declaration.desc.usage, rhi::TextureUsage::Storage) ||
         declarations_.back().type != PassType::Compute ||
         stage != FrameAccessStage::ComputeShader ||
         (queue != FrameQueueIntent::Graphics &&
          !(queue == FrameQueueIntent::Compute &&
            declarations_.back().options.preferredQueue == rhi::GpuQueueClass::Compute)))) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ShaderWrite texture access requires Storage usage and a compatible compute pass",
            ErrorSubsystem::Rendering);
    }
    return ValidateNoPassConflict(declarations_.back(), resource, accessKind);
}

auto Builder::ValidateNoPassConflict(const PassDeclaration& pass, ResourceHandle resource,
                                     const char* accessKind) const -> Result<void> {
    for (const auto& use : pass.uses) {
        if (use.resource != resource) {
            continue;
        }
        const char* existingKind = "Read";
        switch (use.kind) {
        case UseKind::Read:
            existingKind = "Read";
            break;
        case UseKind::Write:
            existingKind = "Write";
            break;
        case UseKind::ReadWrite:
            existingKind = "ReadWriteStorage";
            break;
        case UseKind::ColorAttachment:
            existingKind = "ColorAttachment";
            break;
        case UseKind::DepthAttachment:
            existingKind = "DepthAttachment";
            break;
        case UseKind::DepthReadAttachment:
            existingKind = "DepthReadAttachment";
            break;
        case UseKind::AccelerationStructureBuild:
            existingKind = "AccelerationStructureBuild";
            break;
        case UseKind::AccelerationStructureUpdate:
            existingKind = "AccelerationStructureUpdate";
            break;
        case UseKind::AccelerationStructureRead:
            existingKind = "AccelerationStructureRead";
            break;
        }
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Builder::" + std::string(accessKind) + ": pass '" + pass.name +
                                     "' already declares resource " + std::to_string(resource) +
                                     " as " + existingKind,
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

// ── FrameGraph ───────────────────────────────────────────────────

auto Graph::Compile(const rhi::QueueTopology& topology) -> Result<void> {
    exports_.clear();
    auto plan = BuildCompilePlan(builder_, topology);
    if (plan.IsErr()) {
        compiled_ = false;
        CompilePlan failedPlan;
        failedPlan.debugDump = DebugDump{
            .text = "DebugDump\nfailure: " + std::string(plan.GetError().Message()) + "\n"};
        compilePlan_ = failedPlan;
        lastDebugDump_ = failedPlan.debugDump;
        return Result<void>::Err(std::move(plan).TakeError());
    }

    compilePlan_ = std::move(plan).Unwrap();
    for (const auto& release : builder_.SubmittedReleases()) {
        const auto* resource = FindResourceRecord(compilePlan_, release.resource);
        if (resource == nullptr || release.point.value == 0 ||
            resource->lifetimeInterval.firstUsePassIndex == kInvalidPassIndex) {
            compiled_ = false;
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Submitted queue release requires a live resource and point",
                                     ErrorSubsystem::Rendering);
        }
    }
    for (const auto& outgoing : builder_.QueueExports()) {
        const auto* resource = FindResourceRecord(compilePlan_, outgoing.resource);
        const auto destination = QueueIndex(outgoing.destination);
        const auto fail = [&]() {
            compiled_ = false;
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Queue ownership export requires a live imported buffer, "
                                     "a distinct actual owner, and a submission receiver",
                                     ErrorSubsystem::Rendering);
        };
        if (!topology.exclusiveQueueOwnership || destination >= rhi::kGpuQueueCount ||
            topology.Resolve(outgoing.destination) != outgoing.destination || !resource ||
            resource->kind != ResourceKind::ImportedBuffer || !outgoing.onSubmitted ||
            resource->finalState != rhi::ResourceState::Undefined ||
            outgoing.state == rhi::ResourceState::Undefined)
            return fail();
        const auto& uses = compilePlan_.queuePlan.resources;
        auto use =
            std::ranges::lower_bound(uses, outgoing.resource, {}, &QueueResourceUse::resource);
        if (use == uses.end() || use->resource != outgoing.resource ||
            use->finalOwner == outgoing.destination ||
            std::ranges::any_of(exports_, [&](const auto& entry) {
                return entry.barrier.resource == outgoing.resource;
            }))
            return fail();
        exports_.push_back({
            .barrier = {.resource = outgoing.resource,
                        .srcState = use->finalState,
                        .dstState = outgoing.state,
                        .srcShaderReadStages = rhi::ShaderStageMask::Vertex |
                                               rhi::ShaderStageMask::Fragment |
                                               rhi::ShaderStageMask::Compute,
                        .reason = "external queue ownership release"},
            .lastPass = use->lastPass,
            .declaration = exports_.size(),
        });
    }
    lastDebugDump_ = compilePlan_.debugDump;
    compiled_ = true;
    compiledBuilderGeneration_ = builder_.GetMutationGeneration();
    return Result<void>::Ok();
}

auto Graph::GetCompilePlan() const -> Result<std::reference_wrapper<const CompilePlan>> {
    if (!compiled_) {
        return Result<std::reference_wrapper<const CompilePlan>>::Err(
            ErrorCode::InvalidData,
            "FrameGraph::GetCompilePlan: graph must be compiled before querying the plan",
            duct::ErrorSubsystem::Rendering);
    }
    if (compiledBuilderGeneration_ != builder_.GetMutationGeneration()) {
        return Result<std::reference_wrapper<const CompilePlan>>::Err(
            ErrorCode::InvalidData, "FrameGraph::GetCompilePlan: graph changed after compile",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<const CompilePlan>>::Ok(std::cref(compilePlan_));
}

auto Graph::RequiresTransientPhysicalization() const -> Result<bool> {
    if (!compiled_) {
        return Result<bool>::Err(
            ErrorCode::InvalidState,
            "FrameGraph physicalization requirement needs a successfully compiled graph",
            duct::ErrorSubsystem::Rendering);
    }
    if (compiledBuilderGeneration_ != builder_.GetMutationGeneration()) {
        return Result<bool>::Err(
            ErrorCode::InvalidState,
            "FrameGraph physicalization requirement is stale after graph mutation",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<bool>::Ok(!compilePlan_.aliasPlan.allocations.empty());
}

auto Graph::Execute(rhi::Device& device, rhi::CommandList& commandList,
                    const Physicalization& physicalization, PassTimestamps* timestamps)
    -> Result<void> {
    DUCT_TRY_ASSIGN(const auto ref, GetCompilePlan());
    const auto& plan = ref.get();
    if (!plan.queuePlan.batches.empty())
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraph::Execute: use ExecuteBatch for a queue sync plan",
                                 ErrorSubsystem::Rendering);
    return RecordPasses(device, commandList, physicalization, plan.execution.passes, nullptr,
                        timestamps);
}

auto Graph::ExecuteBatch(rhi::Device& device, std::uint32_t id, rhi::CommandList& commandList,
                         const Physicalization& physicalization, PassTimestamps* timestamps)
    -> Result<void> {
    DUCT_TRY_ASSIGN(const auto ref, GetCompilePlan());
    if (id >= ref.get().queuePlan.batches.size())
        return Result<void>::Err(ErrorCode::InvalidData, "Unknown FrameGraph batch",
                                 ErrorSubsystem::Rendering);
    const auto& batch = ref.get().queuePlan.batches[id];
    if (!batch.sameQueueEntries.empty()) {
        std::vector<rhi::ResourceBarrierDesc> entry;
        entry.reserve(batch.sameQueueEntries.size());
        for (const auto& barrier : batch.sameQueueEntries) {
            if (const auto* resource = FindResourceRecord(ref.get(), barrier.resource);
                resource->kind == ResourceKind::AccelerationStructure ||
                resource->kind == ResourceKind::ImportedPresentationTarget)
                continue;
            DUCT_TRY_ASSIGN(auto desc, ResolveBarrierDesc(ref.get(), physicalization, barrier));
            entry.push_back(desc);
        }
        if (!entry.empty())
            DUCT_TRY(commandList.ExpectBatchEntryStates(entry));
    }
    return RecordPasses(device, commandList, physicalization, batch.passes, &batch, timestamps);
}

auto Graph::NotifyBatchSubmitted(std::uint32_t id, rhi::QueuePoint point) -> Result<void> {
    const auto& batch = compilePlan_.queuePlan.batches[id];
    const auto& declarations = builder_.GetDeclarations();
    for (const auto pass : batch.passes) {
        const auto& onSubmitted =
            declarations[compilePlan_.passes[pass].declarationIndex].options.onSubmitted;
        if (onSubmitted)
            DUCT_TRY(onSubmitted(point));
    }
    for (const auto& outgoing : exports_) {
        if (compilePlan_.queuePlan.passBatches[outgoing.lastPass] == id)
            builder_.QueueExports()[outgoing.declaration].onSubmitted(
                {outgoing.barrier.resource, point, outgoing.barrier.srcState,
                 outgoing.barrier.dstState});
    }
    return Result<void>::Ok();
}

auto Graph::RecordPasses(rhi::Device& device, rhi::CommandList& commandList,
                         const Physicalization& physicalization,
                         std::span<const std::uint32_t> passes, const QueueBatch* batch,
                         PassTimestamps* timestamps) -> Result<void> {
    const auto& plan = compilePlan_;
    auto failWithDebugDump = [this, &plan](Error error) -> Result<void> {
        lastDebugDump_ = BuildDebugDump(plan, FormatError(error));
        return Result<void>::Err(std::move(error));
    };
    const auto& declarations = builder_.GetDeclarations();

    for (const auto passIndex : passes) {
        const auto& pass = plan.passes[passIndex];
        for (const auto& release : builder_.SubmittedReleases()) {
            const auto* resource = FindResourceRecord(plan, release.resource);
            if (resource->lifetimeInterval.firstUsePassIndex != passIndex)
                continue;
            if (device.GetBackend() == rhi::Backend::Vulkan) {
                DUCT_TRY_ASSIGN(
                    auto acquire,
                    ResolveBarrierDesc(plan, physicalization,
                                       {.resource = release.resource,
                                        .srcState = release.before,
                                        .dstState = release.after,
                                        .dstShaderReadStages = resource->initialShaderReadStages}));
                acquire.releaseQueue = release.point.queue;
                acquire.acquireQueue = pass.executionQueue;
                DUCT_TRY(commandList.TransitionResources({&acquire, 1}));
            }
        }
        const auto& declaration = declarations[pass.declarationIndex];
        DUCT_PROFILE_SCOPE("Record frame graph pass", declaration.owner);
        ExecuteContext ctx{device, commandList, plan, pass, physicalization};
        const bool timed =
            timestamps != nullptr && timestamps->passes->size() < timestamps->passLimit;
        std::uint32_t timestampIndex = 0;
        if (timed) {
            timestampIndex =
                timestamps->first + 1 + 2 * static_cast<std::uint32_t>(timestamps->passes->size());
            timestamps->passes->push_back(
                {pass.name, declaration.owner, declaration.options.displayName});
            DUCT_TRY(commandList.WriteTimestamp(timestamps->pool, timestampIndex));
        } else if (timestamps != nullptr) {
            *timestamps->truncated = true;
        }

        std::span<const AliasBarrier> activations;
        if (!physicalization.aliasBarriers.empty()) {
            const auto range = std::ranges::equal_range(
                physicalization.aliasBarriers, pass.passIndex, {}, &AliasBarrier::afterPassIndex);
            activations = {range.begin(), range.end()};
        }
        if (!activations.empty()) {
            std::vector<rhi::ResourceBarrierDesc> aliasBarriers;
            aliasBarriers.reserve(activations.size());
            for (const auto& alias : activations) {
                rhi::ResourceBarrierDesc desc{
                    .kind = rhi::ResourceBarrierKind::Aliasing,
                    .aliasing =
                        rhi::ResourceAliasingBarrierDesc{
                            .backingBlock = alias.backingBlock,
                            .offset = alias.offset,
                            .size = alias.size,
                            .before = alias.before,
                            .after = alias.after,
                            .debugName = alias.debugName,
                        },
                    .debugName = alias.debugName,
                };
                auto validation = rhi::ValidateResourceBarrierDesc(desc);
                if (validation.IsErr()) {
                    return failWithDebugDump(
                        std::move(validation)
                            .TakeError()
                            .WithContext("FrameGraph::Execute aliasing barrier validation failed"));
                }
                // Vulkan availability is memory-scoped and the destination layout
                // activates once. D3D12 still receives a native barrier for each predecessor.
                if (device.GetBackend() == rhi::Backend::Vulkan &&
                    std::ranges::any_of(aliasBarriers, [&](const auto& emitted) {
                        const auto& other = emitted.aliasing.after;
                        return other.kind == alias.after.kind &&
                               (other.kind == rhi::AliasedResourceKind::Texture
                                    ? other.texture == alias.after.texture
                                    : other.buffer == alias.after.buffer);
                    }))
                    continue;
                aliasBarriers.push_back(desc);
            }
            if (!aliasBarriers.empty()) {
                auto aliasTransition = commandList.TransitionResources(aliasBarriers);
                if (aliasTransition.IsErr()) {
                    return failWithDebugDump(
                        std::move(aliasTransition)
                            .TakeError()
                            .WithContext("FrameGraph::Execute aliasing barrier batch failed"));
                }
            }
        }

        const auto vulkanActivations = device.GetBackend() == rhi::Backend::Vulkan
                                           ? activations
                                           : std::span<const AliasBarrier>{};
        auto barriers =
            batch != nullptr
                ? ExecuteQueueBarriers(plan, physicalization, commandList, *batch, pass.passIndex,
                                       device.GetBackend(), false, vulkanActivations)
                : ExecuteBarrierBatch(plan, physicalization, commandList, pass.passIndex,
                                      vulkanActivations);
        if (barriers.IsErr()) {
            return failWithDebugDump(barriers.GetError());
        }

        auto result = declaration.execute(ctx);
        if (result.IsErr()) {
            DUCT_LOG_ERROR(duct::log::Category{"FrameGraph"}, "Pass '%s' failed: %.*s",
                           pass.name.c_str(), static_cast<int>(result.GetError().Message().size()),
                           result.GetError().Message().data());
            return failWithDebugDump(std::move(result).TakeError().WithContext(
                "FrameGraph pass '" + pass.name + "' failed"));
        }
        if (batch != nullptr) {
            DUCT_TRY(ExecuteQueueBarriers(plan, physicalization, commandList, *batch,
                                          pass.passIndex, device.GetBackend(), true));
            for (const auto& outgoing : exports_) {
                if (outgoing.lastPass != passIndex)
                    continue;
                DUCT_TRY_ASSIGN(auto release,
                                ResolveBarrierDesc(plan, physicalization, outgoing.barrier));
                release.releaseQueue = batch->queue;
                release.acquireQueue = builder_.QueueExports()[outgoing.declaration].destination;
                DUCT_TRY(commandList.TransitionResources({&release, 1}));
            }
        }
        if (timed) {
            DUCT_TRY(commandList.WriteTimestamp(timestamps->pool, timestampIndex + 1));
        }
    }

    if (batch == nullptr) {
        auto finalBarriers =
            ExecuteBarrierBatch(plan, physicalization, commandList, kInvalidPassIndex);
        if (finalBarriers.IsErr())
            return failWithDebugDump(std::move(finalBarriers).TakeError());
    }

    return Result<void>::Ok();
}

auto Graph::RetainExecutionOwner(std::shared_ptr<const void> owner) -> Result<void> {
    if (!owner) {
        return Result<void>::Err(ErrorCode::InvalidData, "FrameGraph execution owner is null",
                                 duct::ErrorSubsystem::Rendering);
    }
    executionOwners_.push_back(std::move(owner));
    return Result<void>::Ok();
}

void Graph::Reset() {
    builder_.Reset();
    exports_.clear();
    compilePlan_ = {};
    lastDebugDump_ = {};
    compiled_ = false;
    compiledBuilderGeneration_ = 0;
    executionOwners_.clear();
}

} // namespace duct::frame_graph
