#include "frame_graph.h"

#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace duct::frame_graph {

namespace {

[[nodiscard]] bool PassHasUseKind(const FrameGraphBuilder::PassDeclaration& pass,
                                  FrameGraphUseKind kind) noexcept {
    for (const auto& use : pass.uses) {
        if (use.kind == kind) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool
PassHasDepthAttachmentUse(const FrameGraphBuilder::PassDeclaration& pass) noexcept {
    return PassHasUseKind(pass, FrameGraphUseKind::DepthAttachment) ||
           PassHasUseKind(pass, FrameGraphUseKind::DepthReadAttachment);
}

[[nodiscard]] auto ValidateTransientTextureDesc(const FrameGraphTextureDesc& desc) -> Result<void> {
    if (desc.width == 0 || desc.height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::CreateTexture: extent must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.format == rhi::Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::CreateTexture: format must be defined",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.importedOwnership != ImportedResourceOwnership::Unknown) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "FrameGraphBuilder::CreateTexture: transient texture cannot declare imported "
            "ownership",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.lifetime != FrameResourceLifetime::Transient) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "FrameGraphBuilder::CreateTexture: transient texture must use Transient lifetime",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.depth == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::CreateTexture: depth must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.mipLevels == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::CreateTexture: mipLevels must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.arrayLayers == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::CreateTexture: arrayLayers must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.samples == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::CreateTexture: samples must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.usage == rhi::TextureUsage::None) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::CreateTexture: usage must not be None",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateTransientBufferDesc(const FrameGraphBufferDesc& desc) -> Result<void> {
    if (desc.sizeBytes == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::CreateBuffer: sizeBytes must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.usage == rhi::BufferUsage::None) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::CreateBuffer: usage must not be None",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.importedOwnership != ImportedResourceOwnership::Unknown) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "FrameGraphBuilder::CreateBuffer: transient buffer cannot declare imported ownership",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.lifetime != FrameResourceLifetime::Transient) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "FrameGraphBuilder::CreateBuffer: transient buffer must use Transient lifetime",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto IsTextureBarrierResource(FrameGraphResourceKind kind) noexcept -> bool {
    switch (kind) {
    case FrameGraphResourceKind::ImportedPresentationTarget:
    case FrameGraphResourceKind::ImportedTexture:
    case FrameGraphResourceKind::TransientTexture:
    case FrameGraphResourceKind::HistoryTexture:
        return true;
    case FrameGraphResourceKind::ImportedBuffer:
    case FrameGraphResourceKind::TransientBuffer:
    case FrameGraphResourceKind::HistoryBuffer:
    case FrameGraphResourceKind::AccelerationStructure:
    case FrameGraphResourceKind::ScratchBuffer:
        return false;
    }
    return false;
}

[[nodiscard]] auto IsBufferBarrierResource(FrameGraphResourceKind kind) noexcept -> bool {
    switch (kind) {
    case FrameGraphResourceKind::ImportedBuffer:
    case FrameGraphResourceKind::TransientBuffer:
    case FrameGraphResourceKind::HistoryBuffer:
    case FrameGraphResourceKind::ScratchBuffer:
        return true;
    case FrameGraphResourceKind::ImportedPresentationTarget:
    case FrameGraphResourceKind::ImportedTexture:
    case FrameGraphResourceKind::TransientTexture:
    case FrameGraphResourceKind::HistoryTexture:
    case FrameGraphResourceKind::AccelerationStructure:
        return false;
    }
    return false;
}

[[nodiscard]] auto ResolveBarrierDesc(const FrameGraphCompilePlan& plan,
                                      const FrameGraphPhysicalization& physicalization,
                                      const FrameGraphBarrier& barrier)
    -> Result<rhi::ResourceBarrierDesc> {
    const auto* record = FindResourceRecord(plan, barrier.resource);
    if (record == nullptr) {
        return Result<rhi::ResourceBarrierDesc>::Err(
            ErrorCode::InvalidData,
            "FrameGraph::Execute: barrier references unknown resource " +
                std::to_string(barrier.resource),
            duct::ErrorSubsystem::Rendering);
    }
    const std::string resourceName = record->name.empty() ? "<unnamed>" : record->name;
    rhi::ResourceState physicalBefore = ToRhiResourceState(barrier.srcState);
    if (barrier.srcState == FrameResourceState::Undefined) {
        const auto physicalInitial = physicalization.initialStates.find(barrier.resource);
        if (physicalInitial != physicalization.initialStates.end()) {
            physicalBefore = physicalInitial->second;
        }
    }
    if (IsTextureBarrierResource(record->kind)) {
        rhi::RenderingAttachmentTarget target{};
        if (record->kind == FrameGraphResourceKind::ImportedPresentationTarget) {
            target = rhi::RenderingAttachmentTarget{
                .kind = rhi::RenderingAttachmentTargetKind::PresentationTarget,
                .presentationTarget = record->presentationTarget,
            };
        } else {
            // Transient/history textures resolve their physical handle from the physicalization
            // map, matching ExecuteContext::ResolveTexture. Imported textures use the compile
            // plan's embedded handle.
            rhi::TextureHandle physicalTexture = record->texture;
            if (record->kind == FrameGraphResourceKind::TransientTexture ||
                record->kind == FrameGraphResourceKind::HistoryTexture) {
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
            .after = ToRhiResourceState(barrier.dstState),
            .debugName = barrier.reason.c_str(),
        });
    }

    if (IsBufferBarrierResource(record->kind)) {
        // Transient buffers resolve their physical handle from the physicalization map,
        // matching ExecuteContext::ResolveBuffer. Imported buffers use the compile plan's
        // embedded handle.
        rhi::BufferHandle physicalBuffer = record->buffer;
        if (record->kind == FrameGraphResourceKind::TransientBuffer ||
            record->kind == FrameGraphResourceKind::ScratchBuffer) {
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
            .after = ToRhiResourceState(barrier.dstState),
            .debugName = barrier.reason.c_str(),
        });
    }

    if (record->kind == FrameGraphResourceKind::AccelerationStructure) {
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

[[nodiscard]] auto ExecuteBarrierBatch(const FrameGraphCompilePlan& plan,
                                       const FrameGraphPhysicalization& physicalization,
                                       rhi::RHICommandList& commandList,
                                       std::span<const FrameGraphBarrier> barriers)
    -> Result<void> {
    if (barriers.empty()) {
        return Result<void>::Ok();
    }

    std::vector<rhi::ResourceBarrierDesc> resolved;
    resolved.reserve(barriers.size());
    for (const auto& barrier : barriers) {
        auto desc = ResolveBarrierDesc(plan, physicalization, barrier);
        if (desc.IsErr()) {
            return Result<void>::Err(std::move(desc).TakeError());
        }
        resolved.push_back(desc.Unwrap());
    }

    auto transition = commandList.TransitionResources(resolved);
    if (transition.IsErr()) {
        return duct::PropagateError(std::move(transition).TakeError(),
                                    "FrameGraph::Execute: resource barrier batch failed");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ExecuteBarriersBeforePass(const FrameGraphCompilePlan& plan,
                                             const FrameGraphPhysicalization& physicalization,
                                             rhi::RHICommandList& commandList,
                                             std::uint32_t passIndex) -> Result<void> {
    std::vector<FrameGraphBarrier> barriers;
    for (const auto& barrier : plan.barriers) {
        if (barrier.beforePassIndex != passIndex) {
            continue;
        }
        barriers.push_back(barrier);
    }
    return ExecuteBarrierBatch(plan, physicalization, commandList, barriers);
}

[[nodiscard]] auto ExecuteFinalBarriers(const FrameGraphCompilePlan& plan,
                                        const FrameGraphPhysicalization& physicalization,
                                        rhi::RHICommandList& commandList) -> Result<void> {
    std::vector<FrameGraphBarrier> barriers;
    for (const auto& barrier : plan.barriers) {
        if (barrier.beforePassIndex != kInvalidPassIndex) {
            continue;
        }
        barriers.push_back(barrier);
    }
    return ExecuteBarrierBatch(plan, physicalization, commandList, barriers);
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
        if (record->kind == FrameGraphResourceKind::ImportedPresentationTarget) {
            return Result<rhi::TextureHandle>::Err(
                ErrorCode::InvalidData,
                "FrameGraph ExecuteContext: presentation target has no persistent texture handle",
                duct::ErrorSubsystem::Rendering);
        }
        // Transient textures must be resolved from physicalization. If the physicalization is
        // empty or does not contain this resource, fail explicitly.
        if (record->kind == FrameGraphResourceKind::TransientTexture ||
            record->kind == FrameGraphResourceKind::HistoryTexture) {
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

auto ExecuteContext::ResolveBuffer(ResourceHandle resource, FrameAccessIntent intent) const
    -> Result<rhi::BufferHandle> {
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
        return Result<rhi::BufferHandle>::Err(ErrorCode::InvalidData,
                                              "FrameGraph ExecuteContext: pass '" + pass.name +
                                                  "' attempted undeclared buffer access " +
                                                  std::to_string(resource),
                                              duct::ErrorSubsystem::Rendering);
    }
    if (const auto* record = FindResourceRecord(plan, resource)) {
        if (record->kind != FrameGraphResourceKind::ImportedBuffer &&
            record->kind != FrameGraphResourceKind::TransientBuffer &&
            record->kind != FrameGraphResourceKind::HistoryBuffer &&
            record->kind != FrameGraphResourceKind::ScratchBuffer) {
            return Result<rhi::BufferHandle>::Err(ErrorCode::InvalidData,
                                                  "FrameGraph ExecuteContext: resource " +
                                                      std::to_string(resource) + " is not a buffer",
                                                  duct::ErrorSubsystem::Rendering);
        }
        // Transient/scratch buffers must be resolved from physicalization.
        if (record->kind == FrameGraphResourceKind::TransientBuffer ||
            record->kind == FrameGraphResourceKind::ScratchBuffer) {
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
    const FrameGraphResourceUse* currentUse = nullptr;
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
            return Result<rhi::ResourceState>::Ok(ToRhiResourceState(barrier.dstState));
        }
    }

    if (const auto* record = FindResourceRecord(plan, resource);
        record != nullptr && record->finalState != FrameResourceState::Undefined) {
        return Result<rhi::ResourceState>::Ok(ToRhiResourceState(record->finalState));
    }

    return Result<rhi::ResourceState>::Ok(ToRhiResourceState(currentUse->state));
}

// ── FrameGraphBuilder ─────────────────────────────────────────────

auto FrameGraphBuilder::CreateTexture(const FrameGraphTextureDesc& desc) -> Result<ResourceHandle> {
    auto validation = ValidateTransientTextureDesc(desc);
    if (validation.IsErr()) {
        return Result<ResourceHandle>::Err(std::move(validation).TakeError());
    }
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = FrameGraphResourceKind::TransientTexture,
        .name = desc.debugName ? desc.debugName : "",
        .desc = desc,
    });
    Touch();
    return Result<ResourceHandle>::Ok(handle);
}

auto FrameGraphBuilder::CreateBuffer(const FrameGraphBufferDesc& desc) -> Result<ResourceHandle> {
    auto validation = ValidateTransientBufferDesc(desc);
    if (validation.IsErr()) {
        return Result<ResourceHandle>::Err(std::move(validation).TakeError());
    }
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = FrameGraphResourceKind::TransientBuffer,
        .name = desc.debugName ? desc.debugName : "",
        .bufferDesc = desc,
    });
    Touch();
    return Result<ResourceHandle>::Ok(handle);
}

auto FrameGraphBuilder::CreateAccelerationStructure(const AccelerationStructureResourceDesc& desc)
    -> Result<ResourceHandle> {
    if (desc.sizeBytes == 0) {
        return Result<ResourceHandle>::Err(
            ErrorCode::InvalidData,
            "FrameGraphBuilder::CreateAccelerationStructure: sizeBytes must be non-zero",
            duct::ErrorSubsystem::Rendering);
    }
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = FrameGraphResourceKind::AccelerationStructure,
        .name = desc.debugName ? desc.debugName : "",
        .accelerationStructureDesc = desc,
    });
    Touch();
    return Result<ResourceHandle>::Ok(handle);
}

auto FrameGraphBuilder::CreateScratchBuffer(const ScratchBufferLifetime& desc)
    -> Result<ResourceHandle> {
    if (desc.sizeBytes == 0) {
        return Result<ResourceHandle>::Err(
            ErrorCode::InvalidData,
            "FrameGraphBuilder::CreateScratchBuffer: sizeBytes must be non-zero",
            duct::ErrorSubsystem::Rendering);
    }
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = FrameGraphResourceKind::ScratchBuffer,
        .name = desc.debugName ? desc.debugName : "",
        .scratchDesc = desc,
    });
    Touch();
    return Result<ResourceHandle>::Ok(handle);
}

auto FrameGraphBuilder::ImportPresentationTarget(const char* name,
                                                 rhi::PresentationTargetHandle target,
                                                 const rhi::PresentationTargetInfo& acquiredInfo,
                                                 rhi::FrameResourceContext frameResource)
    -> Result<ResourceHandle> {
    if (!target.IsValid()) {
        return Result<ResourceHandle>::Err(
            ErrorCode::InvalidData,
            "FrameGraphBuilder::ImportPresentationTarget requires a valid target",
            duct::ErrorSubsystem::Rendering);
    }
    if (!acquiredInfo.windowId.IsValid() || acquiredInfo.width == 0 || acquiredInfo.height == 0 ||
        acquiredInfo.colorFormat == rhi::Format::Undefined) {
        return Result<ResourceHandle>::Err(
            ErrorCode::InvalidData,
            "FrameGraphBuilder::ImportPresentationTarget requires exact acquired target info",
            duct::ErrorSubsystem::Rendering);
    }
    if (frameResource.framesInFlight == 0 || frameResource.frameSerial == 0 ||
        frameResource.frameSlot >= frameResource.framesInFlight) {
        return Result<ResourceHandle>::Err(
            ErrorCode::InvalidData,
            "FrameGraphBuilder::ImportPresentationTarget requires a valid device frame context",
            duct::ErrorSubsystem::Rendering);
    }
    for (const auto& resource : resources_) {
        if (resource.kind == FrameGraphResourceKind::ImportedPresentationTarget &&
            resource.presentationTarget == target) {
            return Result<ResourceHandle>::Err(
                ErrorCode::AlreadyExists,
                "FrameGraphBuilder::ImportPresentationTarget rejects duplicate target imports",
                duct::ErrorSubsystem::Rendering);
        }
    }

    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = FrameGraphResourceKind::ImportedPresentationTarget,
        .name = name ? name : "",
        .desc =
            FrameGraphTextureDesc{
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
    if (record == nullptr || record->kind != FrameGraphResourceKind::ImportedPresentationTarget ||
        !record->presentationTarget.IsValid()) {
        return Result<rhi::PresentationTargetHandle>::Err(
            ErrorCode::InvalidData,
            "FrameGraph ExecuteContext: resource " + std::to_string(resource) +
                " is not an imported presentation target",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<rhi::PresentationTargetHandle>::Ok(record->presentationTarget);
}

auto FrameGraphBuilder::ImportTexture(const char* name, rhi::TextureHandle texture,
                                      const FrameGraphTextureDesc& desc) -> ResourceHandle {
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = FrameGraphResourceKind::ImportedTexture,
        .name = name ? name : "",
        .desc = desc,
        .texture = texture,
    });
    Touch();
    return handle;
}

auto FrameGraphBuilder::ImportBuffer(const char* name, rhi::BufferHandle buffer,
                                     const FrameGraphBufferDesc& desc) -> ResourceHandle {
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = FrameGraphResourceKind::ImportedBuffer,
        .name = name ? name : "",
        .bufferDesc = desc,
        .buffer = buffer,
    });
    Touch();
    return handle;
}

auto FrameGraphBuilder::ImportHistoryTexture(const char* name, rhi::TextureHandle texture,
                                             const FrameGraphTextureDesc& desc,
                                             const HistoryResourceDesc& history) -> ResourceHandle {
    auto historyDesc = desc;
    historyDesc.lifetime = FrameResourceLifetime::HistoryPersistent;
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = FrameGraphResourceKind::HistoryTexture,
        .name = name ? name : "",
        .desc = historyDesc,
        .historyDesc = history,
        .texture = texture,
    });
    Touch();
    return handle;
}

auto FrameGraphBuilder::ImportHistoryBuffer(const char* name, rhi::BufferHandle buffer,
                                            const FrameGraphBufferDesc& desc,
                                            const HistoryResourceDesc& history) -> ResourceHandle {
    auto historyDesc = desc;
    historyDesc.lifetime = FrameResourceLifetime::HistoryPersistent;
    const auto handle = NextResourceHandle();
    resources_.push_back(ResourceDeclaration{
        .handle = handle,
        .kind = FrameGraphResourceKind::HistoryBuffer,
        .name = name ? name : "",
        .bufferDesc = historyDesc,
        .historyDesc = history,
        .buffer = buffer,
    });
    Touch();
    return handle;
}

auto FrameGraphBuilder::Read(ResourceHandle resource, rhi::ResourceState state,
                             FrameAccessStage stage, FrameQueueIntent queue) -> Result<void> {
    return Read(resource, ToFrameResourceState(state), stage, queue);
}

auto FrameGraphBuilder::Read(ResourceHandle resource, FrameResourceState state,
                             FrameAccessStage stage, FrameQueueIntent queue) -> Result<void> {
    auto validation = ValidateAccess(resource, state, "Read", stage, queue);
    if (validation.IsErr()) {
        return validation;
    }
    declarations_.back().uses.push_back(FrameGraphResourceUse{
        .resource = resource,
        .state = state,
        .kind = FrameGraphUseKind::Read,
        .intent = FrameAccessIntent::Read,
        .stage = stage,
        .queue = queue,
    });
    Touch();
    return Result<void>::Ok();
}

auto FrameGraphBuilder::Write(ResourceHandle resource, rhi::ResourceState state,
                              FrameAccessStage stage, FrameQueueIntent queue) -> Result<void> {
    return Write(resource, ToFrameResourceState(state), stage, queue);
}

auto FrameGraphBuilder::Write(ResourceHandle resource, FrameResourceState state,
                              FrameAccessStage stage, FrameQueueIntent queue) -> Result<void> {
    auto validation = ValidateAccess(resource, state, "Write", stage, queue);
    if (validation.IsErr()) {
        return validation;
    }
    declarations_.back().uses.push_back(FrameGraphResourceUse{
        .resource = resource,
        .state = state,
        .kind = FrameGraphUseKind::Write,
        .intent = FrameAccessIntent::Write,
        .stage = stage,
        .queue = queue,
    });
    Touch();
    return Result<void>::Ok();
}

auto FrameGraphBuilder::BuildAccelerationStructure(ResourceHandle accelerationStructure,
                                                   ResourceHandle scratch) -> Result<void> {
    auto validation = ValidateAccess(
        accelerationStructure, FrameResourceState::AccelerationStructureBuild,
        "BuildAccelerationStructure", FrameAccessStage::ComputeShader, FrameQueueIntent::Compute);
    if (validation.IsErr()) {
        return validation;
    }
    auto scratchValidation = ValidateResourceHandle(scratch, "BuildAccelerationStructureScratch");
    if (scratchValidation.IsErr()) {
        return scratchValidation;
    }
    declarations_.back().uses.push_back(FrameGraphResourceUse{
        .resource = accelerationStructure,
        .state = FrameResourceState::AccelerationStructureBuild,
        .kind = FrameGraphUseKind::AccelerationStructureBuild,
        .intent = FrameAccessIntent::Write,
        .stage = FrameAccessStage::ComputeShader,
        .queue = FrameQueueIntent::Compute,
        .scratch = scratch,
    });
    Touch();
    return Result<void>::Ok();
}

auto FrameGraphBuilder::UpdateAccelerationStructure(ResourceHandle accelerationStructure,
                                                    ResourceHandle scratch) -> Result<void> {
    auto validation = ValidateAccess(
        accelerationStructure, FrameResourceState::AccelerationStructureBuild,
        "UpdateAccelerationStructure", FrameAccessStage::ComputeShader, FrameQueueIntent::Compute);
    if (validation.IsErr()) {
        return validation;
    }
    auto scratchValidation = ValidateResourceHandle(scratch, "UpdateAccelerationStructureScratch");
    if (scratchValidation.IsErr()) {
        return scratchValidation;
    }
    declarations_.back().uses.push_back(FrameGraphResourceUse{
        .resource = accelerationStructure,
        .state = FrameResourceState::AccelerationStructureBuild,
        .kind = FrameGraphUseKind::AccelerationStructureUpdate,
        .intent = FrameAccessIntent::Write,
        .stage = FrameAccessStage::ComputeShader,
        .queue = FrameQueueIntent::Compute,
        .scratch = scratch,
    });
    Touch();
    return Result<void>::Ok();
}

auto FrameGraphBuilder::ReadAccelerationStructure(ResourceHandle accelerationStructure,
                                                  FrameAccessStage stage, FrameQueueIntent queue)
    -> Result<void> {
    auto validation =
        ValidateAccess(accelerationStructure, FrameResourceState::AccelerationStructureRead,
                       "ReadAccelerationStructure", stage, queue);
    if (validation.IsErr()) {
        return validation;
    }
    declarations_.back().uses.push_back(FrameGraphResourceUse{
        .resource = accelerationStructure,
        .state = FrameResourceState::AccelerationStructureRead,
        .kind = FrameGraphUseKind::AccelerationStructureRead,
        .intent = FrameAccessIntent::Read,
        .stage = stage,
        .queue = queue,
    });
    Touch();
    return Result<void>::Ok();
}

auto FrameGraphBuilder::SetColorAttachment(ResourceHandle resource, rhi::LoadOp loadOp,
                                           rhi::StoreOp storeOp) -> Result<void> {
    if (declarations_.empty()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "FrameGraphBuilder::SetColorAttachment: no active pass for resource " +
                std::to_string(resource),
            duct::ErrorSubsystem::Rendering);
    }
    auto& pass = declarations_.back();
    if (PassHasUseKind(pass, FrameGraphUseKind::ColorAttachment)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::SetColorAttachment: pass '" + pass.name +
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
    pass.uses.push_back(FrameGraphResourceUse{
        .resource = resource,
        .state = FrameResourceState::ColorAttachment,
        .kind = FrameGraphUseKind::ColorAttachment,
        .intent = FrameAccessIntent::Write,
        .stage = FrameAccessStage::ColorAttachment,
        .queue = FrameQueueIntent::Graphics,
        .loadOp = loadOp,
        .storeOp = storeOp,
    });
    Touch();
    return Result<void>::Ok();
}

auto FrameGraphBuilder::SetDepthAttachment(ResourceHandle resource, rhi::LoadOp loadOp,
                                           rhi::StoreOp storeOp) -> Result<void> {
    if (declarations_.empty()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "FrameGraphBuilder::SetDepthAttachment: no active pass for resource " +
                std::to_string(resource),
            duct::ErrorSubsystem::Rendering);
    }
    auto& pass = declarations_.back();
    if (PassHasDepthAttachmentUse(pass)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::SetDepthAttachment: pass '" + pass.name +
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
    pass.uses.push_back(FrameGraphResourceUse{
        .resource = resource,
        .state = FrameResourceState::DepthWrite,
        .kind = FrameGraphUseKind::DepthAttachment,
        .intent = FrameAccessIntent::Write,
        .stage = FrameAccessStage::DepthStencilAttachment,
        .queue = FrameQueueIntent::Graphics,
        .loadOp = loadOp,
        .storeOp = storeOp,
    });
    Touch();
    return Result<void>::Ok();
}

auto FrameGraphBuilder::SetDepthReadAttachment(ResourceHandle resource, rhi::LoadOp loadOp,
                                               rhi::StoreOp storeOp) -> Result<void> {
    if (declarations_.empty()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "FrameGraphBuilder::SetDepthReadAttachment: no active pass for resource " +
                std::to_string(resource),
            duct::ErrorSubsystem::Rendering);
    }
    if (loadOp != rhi::LoadOp::Load) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "FrameGraphBuilder::SetDepthReadAttachment: read-only depth requires Load",
            duct::ErrorSubsystem::Rendering);
    }
    if (storeOp != rhi::StoreOp::None) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "FrameGraphBuilder::SetDepthReadAttachment: read-only depth requires None storeOp",
            duct::ErrorSubsystem::Rendering);
    }

    auto& pass = declarations_.back();
    if (PassHasDepthAttachmentUse(pass)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::SetDepthReadAttachment: pass '" + pass.name +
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
    pass.uses.push_back(FrameGraphResourceUse{
        .resource = resource,
        .state = FrameResourceState::DepthRead,
        .kind = FrameGraphUseKind::DepthReadAttachment,
        .intent = FrameAccessIntent::Read,
        .stage = FrameAccessStage::DepthStencilAttachment,
        .queue = FrameQueueIntent::Graphics,
        .loadOp = loadOp,
        .storeOp = storeOp,
    });
    Touch();
    return Result<void>::Ok();
}

auto FrameGraphBuilder::BeginPass(const std::string& name, PassType type, ExecuteCallback execute)
    -> Result<void> {
    return BeginPass(name, type, std::move(execute), {});
}

auto FrameGraphBuilder::BeginPass(const std::string& name, PassType type, ExecuteCallback execute,
                                  PassOptions options) -> Result<void> {
    if (name.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::BeginPass: pass name must not be empty",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!execute) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::BeginPass: pass '" + name +
                                     "' has null callback",
                                 duct::ErrorSubsystem::Rendering);
    }

    PassDeclaration decl;
    decl.name = name;
    decl.type = type;
    decl.execute = std::move(execute);
    decl.options = options;
    declarations_.push_back(std::move(decl));
    Touch();
    return Result<void>::Ok();
}

void FrameGraphBuilder::Reset() {
    scope_ = FrameGraphScope{std::make_shared<const FrameGraphScope::Epoch>()};
    declarations_.clear();
    resources_.clear();
    Touch();
}

auto FrameGraphBuilder::NextResourceHandle() const noexcept -> ResourceHandle {
    ResourceHandle next = 0;
    for (const auto& resource : resources_) {
        if (resource.handle >= next && resource.handle != kInvalidResourceHandle) {
            next = resource.handle + 1;
        }
    }
    return next;
}

auto FrameGraphBuilder::FindResourceDeclaration(ResourceHandle resource) const noexcept
    -> const ResourceDeclaration* {
    for (const auto& declaration : resources_) {
        if (declaration.handle == resource) {
            return &declaration;
        }
    }
    return nullptr;
}

auto FrameGraphBuilder::IsResourceDeclared(ResourceHandle resource) const noexcept -> bool {
    return FindResourceDeclaration(resource) != nullptr;
}

auto FrameGraphBuilder::FindResourceDeclarationFor(ResourceHandle resource) const noexcept
    -> const ResourceDeclaration* {
    return FindResourceDeclaration(resource);
}

auto FrameGraphBuilder::ValidateResourceHandle(ResourceHandle resource,
                                               const char* accessKind) const -> Result<void> {
    const auto passName = declarations_.empty() ? std::string{} : declarations_.back().name;
    if (resource == kInvalidResourceHandle) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) + ": pass '" +
                                     passName + "' references invalid resource handle",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (FindResourceDeclaration(resource) == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) + ": pass '" +
                                     passName + "' references unknown resource handle " +
                                     std::to_string(resource),
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto FrameGraphBuilder::ValidateAccess(ResourceHandle resource, FrameResourceState state,
                                       const char* accessKind, FrameAccessStage stage,
                                       FrameQueueIntent queue) const -> Result<void> {
    if (declarations_.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) +
                                     ": no active pass for resource " + std::to_string(resource),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (state == FrameResourceState::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) + ": pass '" +
                                     declarations_.back().name +
                                     "' uses undefined resource state for resource " +
                                     std::to_string(resource),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (stage == FrameAccessStage::Unknown) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) + ": pass '" +
                                     declarations_.back().name +
                                     "' must declare a concrete access stage for resource " +
                                     std::to_string(resource),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (queue == FrameQueueIntent::Unknown) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) + ": pass '" +
                                     declarations_.back().name +
                                     "' must declare a concrete queue intent for resource " +
                                     std::to_string(resource),
                                 duct::ErrorSubsystem::Rendering);
    }
    auto handleValidation = ValidateResourceHandle(resource, accessKind);
    if (handleValidation.IsErr()) {
        return handleValidation;
    }
    return ValidateNoPassConflict(declarations_.back(), resource, accessKind);
}

auto FrameGraphBuilder::ValidateNoPassConflict(const PassDeclaration& pass, ResourceHandle resource,
                                               const char* accessKind) const -> Result<void> {
    for (const auto& use : pass.uses) {
        if (use.resource != resource) {
            continue;
        }
        const char* existingKind = "Read";
        switch (use.kind) {
        case FrameGraphUseKind::Read:
            existingKind = "Read";
            break;
        case FrameGraphUseKind::Write:
            existingKind = "Write";
            break;
        case FrameGraphUseKind::ColorAttachment:
            existingKind = "ColorAttachment";
            break;
        case FrameGraphUseKind::DepthAttachment:
            existingKind = "DepthAttachment";
            break;
        case FrameGraphUseKind::DepthReadAttachment:
            existingKind = "DepthReadAttachment";
            break;
        case FrameGraphUseKind::AccelerationStructureBuild:
            existingKind = "AccelerationStructureBuild";
            break;
        case FrameGraphUseKind::AccelerationStructureUpdate:
            existingKind = "AccelerationStructureUpdate";
            break;
        case FrameGraphUseKind::AccelerationStructureRead:
            existingKind = "AccelerationStructureRead";
            break;
        }
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FrameGraphBuilder::" + std::string(accessKind) + ": pass '" +
                                     pass.name + "' already declares resource " +
                                     std::to_string(resource) + " as " + existingKind,
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

// ── FrameGraph ───────────────────────────────────────────────────

auto FrameGraph::Compile() -> Result<void> {
    auto plan = BuildFrameGraphCompilePlan(builder_);
    if (plan.IsErr()) {
        compiled_ = false;
        FrameGraphCompilePlan failedPlan;
        failedPlan.debugDump = FrameGraphDebugDump{
            .text =
                "FrameGraphDebugDump\nfailure: " + std::string(plan.GetError().Message()) + "\n"};
        compilePlan_ = failedPlan;
        lastDebugDump_ = failedPlan.debugDump;
        return Result<void>::Err(std::move(plan).TakeError());
    }

    compilePlan_ = std::move(plan).Unwrap();
    lastDebugDump_ = compilePlan_.debugDump;
    compiled_ = true;
    compiledBuilderGeneration_ = builder_.GetMutationGeneration();
    return Result<void>::Ok();
}

auto FrameGraph::GetCompilePlan() const
    -> Result<std::reference_wrapper<const FrameGraphCompilePlan>> {
    if (!compiled_) {
        return Result<std::reference_wrapper<const FrameGraphCompilePlan>>::Err(
            ErrorCode::InvalidData,
            "FrameGraph::GetCompilePlan: graph must be compiled before querying the plan",
            duct::ErrorSubsystem::Rendering);
    }
    if (compiledBuilderGeneration_ != builder_.GetMutationGeneration()) {
        return Result<std::reference_wrapper<const FrameGraphCompilePlan>>::Err(
            ErrorCode::InvalidData, "FrameGraph::GetCompilePlan: graph changed after compile",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<const FrameGraphCompilePlan>>::Ok(std::cref(compilePlan_));
}

auto FrameGraph::RequiresTransientPhysicalization() const -> Result<bool> {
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

auto FrameGraph::Execute(rhi::RHIDevice& device, rhi::RHICommandList& commandList,
                         const FrameGraphPhysicalization& physicalization) -> Result<void> {
    auto planResult = GetCompilePlan();
    if (planResult.IsErr()) {
        return Result<void>::Err(std::move(planResult).TakeError());
    }

    const auto& plan = planResult.Unwrap().get();
    if (plan.passes.empty()) {
        return Result<void>::Ok();
    }
    auto failWithDebugDump = [this, &plan](Error error) -> Result<void> {
        lastDebugDump_ = BuildFrameGraphDebugDump(plan, FormatError(error));
        return Result<void>::Err(std::move(error));
    };
    if (!plan.queuePlan.syncPoints.empty()) {
        return failWithDebugDump(
            Error(ErrorCode::InvalidData,
                  "FrameGraph::Execute: queue sync plan requires an async queue consumer before "
                  "execution",
                  ErrorSubsystem::Rendering));
    }

    const auto& declarations = builder_.GetDeclarations();

    for (const auto passIndex : plan.execution.passes) {
        const auto& pass = plan.passes[passIndex];
        const auto& declaration = declarations[pass.declarationIndex];
        ExecuteContext ctx{device, commandList, plan, pass, physicalization};

        // Emit aliasing barriers for any reused backing range whose after-resource first
        // becomes live in this pass. The physicalize step produced these; Execute is the
        // correctness path (the alias hazard record in the plan is diagnostic-only).
        if (!physicalization.aliasBarriers.empty()) {
            std::vector<rhi::ResourceBarrierDesc> aliasBarriers;
            for (const auto& alias : physicalization.aliasBarriers) {
                if (alias.afterPassIndex != pass.passIndex) {
                    continue;
                }
                rhi::ResourceBarrierDesc desc{
                    .kind = rhi::ResourceBarrierKind::Aliasing,
                    .aliasing =
                        rhi::ResourceAliasingBarrierDesc{
                            .backingBlock = alias.backingBlock,
                            .offset = alias.offset,
                            .size = alias.size,
                            .before = alias.before,
                            .after = alias.after,
                            .debugName = alias.reason.c_str(),
                        },
                    .debugName = alias.reason.c_str(),
                };
                auto validation = rhi::ValidateResourceBarrierDesc(desc);
                if (validation.IsErr()) {
                    return failWithDebugDump(
                        std::move(validation)
                            .TakeError()
                            .WithContext("FrameGraph::Execute aliasing barrier validation failed"));
                }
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

        auto barriers =
            ExecuteBarriersBeforePass(plan, physicalization, commandList, pass.passIndex);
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
    }

    auto finalBarriers = ExecuteFinalBarriers(plan, physicalization, commandList);
    if (finalBarriers.IsErr()) {
        return failWithDebugDump(finalBarriers.GetError());
    }

    return Result<void>::Ok();
}

auto FrameGraph::RetainExecutionOwner(std::shared_ptr<const void> owner) -> Result<void> {
    if (!owner) {
        return Result<void>::Err(ErrorCode::InvalidData, "FrameGraph execution owner is null",
                                 duct::ErrorSubsystem::Rendering);
    }
    executionOwners_.push_back(std::move(owner));
    return Result<void>::Ok();
}

void FrameGraph::Reset() {
    builder_.Reset();
    compilePlan_ = {};
    lastDebugDump_ = {};
    compiled_ = false;
    compiledBuilderGeneration_ = 0;
    executionOwners_.clear();
}

} // namespace duct::frame_graph
