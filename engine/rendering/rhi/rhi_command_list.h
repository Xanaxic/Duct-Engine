#pragma once

#include "rhi_bind_group.h"
#include "rhi_handles.h"
#include "rhi_rendering.h"

#include "engine/core/error/result.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>

namespace duct::rhi {

// Validation helpers (free functions, usable without a Vulkan device).

[[nodiscard]] inline auto Validate(const Viewport& viewport) -> Result<void> {
    if (!std::isfinite(viewport.x) || !std::isfinite(viewport.y) ||
        !std::isfinite(viewport.width) || !std::isfinite(viewport.height) ||
        !std::isfinite(viewport.minDepth) || !std::isfinite(viewport.maxDepth) ||
        viewport.width <= 0.0f || viewport.height <= 0.0f || viewport.minDepth < 0.0f ||
        viewport.minDepth > 1.0f || viewport.maxDepth < 0.0f || viewport.maxDepth > 1.0f) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "SetViewport: requires finite values, positive extents and depth in [0, 1]",
            ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto ValidateDrawIndexedArgs(std::uint32_t indexCount,
                                                  std::uint32_t instanceCount) -> Result<void> {
    if (indexCount == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "DrawIndexed: indexCount must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (instanceCount == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "DrawIndexed: instanceCount must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto ValidatePushConstantsArgs(PipelineHandle pipelineLayout,
                                                    ShaderStageMask stages, std::uint32_t offset,
                                                    std::span<const std::byte> data,
                                                    std::uint32_t maxBytes) -> Result<void> {
    if (!pipelineLayout.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PushConstants: pipelineLayout must be valid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (stages == ShaderStageMask::None) {
        return Result<void>::Err(ErrorCode::InvalidData, "PushConstants: stages must not be None",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (data.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "PushConstants: data must not be empty",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (offset % 4 != 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PushConstants: offset must be 4-byte aligned",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (data.size() % 4 != 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PushConstants: data size must be a multiple of 4",
                                 duct::ErrorSubsystem::Rendering);
    }
    // Check offset + size does not exceed maxBytes and does not overflow.
    const auto off = static_cast<std::uint64_t>(offset);
    const auto sz = static_cast<std::uint64_t>(data.size());
    const auto max = static_cast<std::uint64_t>(maxBytes);
    if (off > max || sz > max - off) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PushConstants: offset + size exceeds maxBytes or overflows",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto ValidateIndexBufferBinding(BufferHandle buffer, std::uint64_t offset)
    -> Result<void> {
    if (!buffer.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "SetIndexBuffer: buffer must be valid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (offset % 4 != 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetIndexBuffer: offset must be 4-byte aligned "
                                 "(uint32-index only for v0)",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto ValidateTextureBarrierRange(const TextureSubresourceRange& range,
                                                      const TextureInfo& texture,
                                                      const char* operation) -> Result<void> {
    const bool defaultAll = range.baseMipLevel == 0 && range.mipLevelCount == 0 &&
                            range.baseArrayLayer == 0 && range.arrayLayerCount == 0;
    if (defaultAll) {
        return Result<void>::Ok();
    }
    const bool explicitAll = range.baseMipLevel == 0 && range.mipLevelCount == texture.mipLevels &&
                             range.baseArrayLayer == 0 &&
                             range.arrayLayerCount == texture.arrayLayers;
    if (explicitAll) {
        return Result<void>::Ok();
    }
    return Result<void>::Err(
        ErrorCode::InvalidData,
        std::string(operation) +
            ": texture barriers currently require all subresources; partial ranges need an "
            "explicit subresource state contract",
        duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] inline auto IsTextureBarrierState(ResourceState state, bool allowUndefined) noexcept
    -> bool {
    switch (state) {
    case ResourceState::Undefined:
        return allowUndefined;
    case ResourceState::Common:
    case ResourceState::Present:
    case ResourceState::CopySrc:
    case ResourceState::CopyDst:
    case ResourceState::ShaderRead:
    case ResourceState::ShaderWrite:
    case ResourceState::ColorAttachment:
    case ResourceState::DepthWrite:
    case ResourceState::DepthRead:
    case ResourceState::ResolveSrc:
    case ResourceState::ResolveDst:
        return true;
    case ResourceState::VertexBuffer:
    case ResourceState::IndexBuffer:
    case ResourceState::UniformBuffer:
    case ResourceState::AccelerationStructureBuild:
    case ResourceState::AccelerationStructureRead:
    case ResourceState::AccelerationStructureBuildInputRead:
    case ResourceState::AccelerationStructureScratch:
        return false;
    }
    return false;
}

[[nodiscard]] inline auto IsBufferBarrierState(ResourceState state, bool allowUndefined) noexcept
    -> bool {
    switch (state) {
    case ResourceState::Undefined:
        return allowUndefined;
    case ResourceState::Common:
    case ResourceState::CopySrc:
    case ResourceState::CopyDst:
    case ResourceState::VertexBuffer:
    case ResourceState::IndexBuffer:
    case ResourceState::UniformBuffer:
    case ResourceState::ShaderRead:
    case ResourceState::ShaderWrite:
    case ResourceState::AccelerationStructureBuildInputRead:
    case ResourceState::AccelerationStructureScratch:
        return true;
    case ResourceState::Present:
    case ResourceState::ColorAttachment:
    case ResourceState::DepthWrite:
    case ResourceState::DepthRead:
    case ResourceState::ResolveSrc:
    case ResourceState::ResolveDst:
    case ResourceState::AccelerationStructureBuild:
    case ResourceState::AccelerationStructureRead:
        return false;
    }
    return false;
}

[[nodiscard]] inline auto IsAccelerationStructureBarrierState(ResourceState state,
                                                              bool allowUndefined) noexcept
    -> bool {
    switch (state) {
    case ResourceState::Undefined:
        return allowUndefined;
    case ResourceState::AccelerationStructureBuild:
    case ResourceState::AccelerationStructureRead:
        return true;
    case ResourceState::Common:
    case ResourceState::Present:
    case ResourceState::CopySrc:
    case ResourceState::CopyDst:
    case ResourceState::VertexBuffer:
    case ResourceState::IndexBuffer:
    case ResourceState::UniformBuffer:
    case ResourceState::ShaderRead:
    case ResourceState::ShaderWrite:
    case ResourceState::ColorAttachment:
    case ResourceState::DepthWrite:
    case ResourceState::DepthRead:
    case ResourceState::ResolveSrc:
    case ResourceState::ResolveDst:
    case ResourceState::AccelerationStructureBuildInputRead:
    case ResourceState::AccelerationStructureScratch:
        return false;
    }
    return false;
}

[[nodiscard]] inline auto ValidateBarrierStates(ResourceBarrierKind kind, ResourceState before,
                                                ResourceState after, const char* resourceKindName)
    -> Result<void> {
    auto stateAllowed = [kind](ResourceState state, bool allowUndefined) {
        switch (kind) {
        case ResourceBarrierKind::Texture:
            return IsTextureBarrierState(state, allowUndefined);
        case ResourceBarrierKind::Buffer:
            return IsBufferBarrierState(state, allowUndefined);
        case ResourceBarrierKind::AccelerationStructure:
            return IsAccelerationStructureBarrierState(state, allowUndefined);
        case ResourceBarrierKind::Aliasing:
            return false;
        }
        return false;
    };
    if (!stateAllowed(before, true)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string("ResourceBarrierDesc: before state is invalid for ") +
                                     resourceKindName,
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!stateAllowed(after, false)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string("ResourceBarrierDesc: after state is invalid for ") +
                                     resourceKindName,
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto ValidateResourceBarrierDesc(const ResourceBarrierDesc& desc)
    -> Result<void> {
    switch (desc.kind) {
    case ResourceBarrierKind::Texture: {
        if (desc.buffer.IsValid() || desc.accelerationStructure.IsValid()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ResourceBarrierDesc: texture barrier must not carry buffer or acceleration "
                "structure handles",
                duct::ErrorSubsystem::Rendering);
        }
        if (desc.texture.kind == RenderingAttachmentTargetKind::PresentationTarget &&
            (!desc.texture.presentationTarget.IsValid() || desc.texture.texture.IsValid())) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ResourceBarrierDesc: presentation barrier requires only a presentation target",
                duct::ErrorSubsystem::Rendering);
        }
        if (desc.texture.kind == RenderingAttachmentTargetKind::Texture &&
            (!desc.texture.texture.IsValid() || desc.texture.presentationTarget.IsValid())) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ResourceBarrierDesc: texture barrier requires only a texture",
                                     duct::ErrorSubsystem::Rendering);
        }
        return ValidateBarrierStates(desc.kind, desc.before, desc.after, "texture");
    }
    case ResourceBarrierKind::Buffer:
        if (desc.texture.kind != RenderingAttachmentTargetKind::PresentationTarget ||
            desc.texture.presentationTarget.IsValid() || desc.texture.texture.IsValid() ||
            desc.accelerationStructure.IsValid()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ResourceBarrierDesc: buffer barrier must not carry texture or acceleration "
                "structure handles",
                duct::ErrorSubsystem::Rendering);
        }
        if (!desc.buffer.IsValid()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ResourceBarrierDesc: buffer handle is invalid",
                                     duct::ErrorSubsystem::Rendering);
        }
        return ValidateBarrierStates(desc.kind, desc.before, desc.after, "buffer");
    case ResourceBarrierKind::AccelerationStructure:
        if (desc.texture.kind != RenderingAttachmentTargetKind::PresentationTarget ||
            desc.texture.presentationTarget.IsValid() || desc.texture.texture.IsValid() ||
            desc.buffer.IsValid()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ResourceBarrierDesc: acceleration structure barrier must not carry texture or "
                "buffer handles",
                duct::ErrorSubsystem::Rendering);
        }
        if (!desc.accelerationStructure.IsValid()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ResourceBarrierDesc: acceleration structure handle is invalid",
                duct::ErrorSubsystem::Rendering);
        }
        return ValidateBarrierStates(desc.kind, desc.before, desc.after, "acceleration structure");
    case ResourceBarrierKind::Aliasing: {
        // Aliasing is a memory-reuse hazard, not a state transition. before/after ResourceState
        // must be left Undefined, and no Texture/Buffer/AccelerationStructure handle fields may
        // be set (the aliasing pair lives in desc.aliasing).
        if (desc.texture.kind != RenderingAttachmentTargetKind::PresentationTarget ||
            desc.texture.presentationTarget.IsValid() || desc.texture.texture.IsValid() ||
            desc.buffer.IsValid() || desc.accelerationStructure.IsValid()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ResourceBarrierDesc: aliasing barrier must not carry texture/buffer/acceleration "
                "structure handle fields",
                duct::ErrorSubsystem::Rendering);
        }
        if (desc.before != ResourceState::Undefined || desc.after != ResourceState::Undefined) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ResourceBarrierDesc: aliasing barrier must leave before/after state Undefined "
                "(aliasing is a memory hazard, not a state transition)",
                duct::ErrorSubsystem::Rendering);
        }
        const auto& a = desc.aliasing;
        if (!a.backingBlock.IsValid()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ResourceAliasingBarrierDesc: backing block handle is invalid",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (a.size == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ResourceAliasingBarrierDesc: size must be > 0",
                                     duct::ErrorSubsystem::Rendering);
        }
        // "before" is invalid-allowed (fresh slot). "after" must identify exactly one placed
        // resource.
        if (a.after.kind == AliasedResourceKind::None) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ResourceAliasingBarrierDesc: after resource kind must not be None",
                duct::ErrorSubsystem::Rendering);
        }
        if (a.after.kind == AliasedResourceKind::Buffer && !a.after.buffer.IsValid()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ResourceAliasingBarrierDesc: after buffer handle is invalid",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (a.after.kind == AliasedResourceKind::Texture && !a.after.texture.IsValid()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ResourceAliasingBarrierDesc: after texture handle is invalid",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (a.after.kind == AliasedResourceKind::Buffer && a.after.texture.IsValid()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ResourceAliasingBarrierDesc: after buffer ref must not carry a texture handle",
                duct::ErrorSubsystem::Rendering);
        }
        if (a.after.kind == AliasedResourceKind::Texture && a.after.buffer.IsValid()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ResourceAliasingBarrierDesc: after texture ref must not carry a buffer handle",
                duct::ErrorSubsystem::Rendering);
        }
        if (a.before.IsValid()) {
            if (a.before.kind == AliasedResourceKind::Buffer && !a.before.buffer.IsValid()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "ResourceAliasingBarrierDesc: before buffer handle is invalid",
                    duct::ErrorSubsystem::Rendering);
            }
            if (a.before.kind == AliasedResourceKind::Texture && !a.before.texture.IsValid()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "ResourceAliasingBarrierDesc: before texture handle is invalid",
                    duct::ErrorSubsystem::Rendering);
            }
            if (a.before.kind == AliasedResourceKind::Buffer && a.before.texture.IsValid()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "ResourceAliasingBarrierDesc: before buffer ref must not carry a texture "
                    "handle",
                    duct::ErrorSubsystem::Rendering);
            }
            if (a.before.kind == AliasedResourceKind::Texture && a.before.buffer.IsValid()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "ResourceAliasingBarrierDesc: before texture ref must not carry a buffer "
                    "handle",
                    duct::ErrorSubsystem::Rendering);
            }
        }
        return Result<void>::Ok();
    }
    }
    return Result<void>::Err(ErrorCode::InvalidData, "ResourceBarrierDesc: unknown barrier kind",
                             duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] inline auto
ValidateResourceBarrierBatch(std::span<const ResourceBarrierDesc> barriers) -> Result<void> {
    for (std::size_t index = 0; index < barriers.size(); ++index) {
        auto validation = ValidateResourceBarrierDesc(barriers[index]);
        if (validation.IsErr()) {
            return duct::PropagateError(std::move(validation).TakeError(),
                                        "ResourceBarrierDesc: barrier[" + std::to_string(index) +
                                            "] invalid");
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto ValidateTextureCopyRegion(const RenderingAttachmentTarget& source,
                                                    TextureHandle destination,
                                                    const TextureCopyRegion& region)
    -> Result<void> {
    if (source.kind == RenderingAttachmentTargetKind::Texture &&
        (!source.texture.IsValid() || source.presentationTarget.IsValid())) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureRegion: source texture handle is invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (source.kind == RenderingAttachmentTargetKind::PresentationTarget &&
        (!source.presentationTarget.IsValid() || source.texture.IsValid())) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureRegion: presentation source requires only a presentation target",
            duct::ErrorSubsystem::Rendering);
    }
    if (!destination.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureRegion: destination texture handle is invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (source.kind == RenderingAttachmentTargetKind::Texture && source.texture == destination) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureRegion: source and destination must differ",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (region.width == 0 || region.height == 0 || region.depth == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureRegion: copy extent must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (source.kind == RenderingAttachmentTargetKind::PresentationTarget &&
        (region.sourceSubresource.mipLevel != 0 || region.sourceSubresource.arrayLayer != 0 ||
         region.sourceOffsetZ != 0 || region.depth != 1)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureRegion: presentation source supports only its single 2D subresource",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

// Abstract command list interface.
// Commands are recorded in-order. Lifecycle: Initial -> Recording -> Executable -> Submitted.
// v0: single-threaded recording, primary command buffer only.
// The frame owner owns thread access: command lists are recorded on the active render owner thread
// unless a backend explicitly documents a wider contract.
// The command list does NOT own the underlying command buffer — it borrows it from the
// device/frame.
class CommandList {
  public:
    virtual ~CommandList() = default;

    // Begin recording commands. Must be called first.
    virtual auto Begin() -> Result<void> = 0;

    // End recording commands. After this, the command list can be submitted.
    virtual auto End() -> Result<void> = 0;

    // Reset/resolve are recorded outside rendering scopes. D3D12 reset is a validated no-op:
    // EndQuery overwrites timestamp slots. Vulkan resolve is a validated no-op: host query reads
    // already retrieve the native pool. Neither operation waits for the GPU.
    virtual auto ResetTimestamps(TimestampQueryPoolHandle pool, std::uint32_t first,
                                 std::uint32_t count) -> Result<void> = 0;
    virtual auto WriteTimestamp(TimestampQueryPoolHandle pool, std::uint32_t index)
        -> Result<void> = 0;
    virtual auto ResolveTimestamps(TimestampQueryPoolHandle pool, std::uint32_t first,
                                   std::uint32_t count) -> Result<void> = 0;

    // Begin a dynamic rendering pass.
    // v0: single color attachment.
    virtual auto BeginRendering(const RenderingInfo& info) -> Result<void> = 0;

    // End the current rendering pass.
    virtual auto EndRendering() -> Result<void> = 0;

    // Transition resources between backend-neutral resource states.
    // FrameGraph-managed passes use RenderingTransitionPolicy::External so these transitions are
    // owned by the compiled barrier plan. Non-FrameGraph/manual rendering may keep the default
    // Automatic policy and let BeginRendering/EndRendering perform their legacy attachment
    // transitions.
    [[nodiscard]] virtual auto BuildAccelerationStructure(const AccelerationStructureBuildDesc&)
        -> Result<void> {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CommandList does not support acceleration structure builds",
                                 ErrorSubsystem::Rendering);
    }
    virtual auto TransitionResources(std::span<const ResourceBarrierDesc> barriers)
        -> Result<void> = 0;

    // Declare states established by another list, in this batch or an earlier submission,
    // before recording operations that depend on them. Without a declaration, recording
    // uses the committed state. State-tracking backends validate declarations at submission.
    virtual auto ExpectBatchEntryStates(std::span<const ResourceBarrierDesc>) -> Result<void> {
        return Result<void>::Ok();
    }

    // Record a texture-to-texture copy. Source may be the current swapchain image or a texture;
    // destination is always a persistent/transient texture handle. FrameGraph callers must
    // declare CopySrc/CopyDst states before recording this command.
    virtual auto CopyTextureRegion(const RenderingAttachmentTarget& source,
                                   TextureHandle destination, const TextureCopyRegion& region)
        -> Result<void> = 0;

    // Records a buffer upload outside rendering scopes; never submits or waits. The caller owns
    // source lifetime and CopySrc / destination CopyDst transitions. Only destination fields of
    // dstRegion are used; its source subresource and offsets must be zero. Pitch is explicit bytes.
    virtual auto CopyBufferToTexture(BufferHandle src, std::uint64_t srcOffset,
                                     std::uint32_t srcRowPitchBytes, TextureHandle dst,
                                     const TextureCopyRegion& dstRegion) -> Result<void> = 0;

    // Record a complete, single-mip/layer 2D color or depth image into a readback buffer at offset
    // zero. Never submits or waits; FrameGraph declares CopySrc/CopyDst. Pitch is explicit bytes.
    virtual auto CopyTextureToBuffer(TextureHandle, BufferHandle, std::uint32_t) -> Result<void> {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Command list does not support texture readback",
                                 ErrorSubsystem::Rendering);
    }

    // Bind a graphics pipeline.
    virtual auto SetPipeline(PipelineHandle pipeline) -> Result<void> = 0;

    // Compute records on the existing graphics queue, outside rendering scopes.
    virtual auto SetComputePipeline(PipelineHandle) -> Result<void> {
        return Result<void>::Err(ErrorCode::InvalidState, "Compute pipeline binding unsupported",
                                 ErrorSubsystem::Rendering);
    }
    virtual auto SetComputeBindGroup(std::uint32_t, PipelineHandle, BindGroupHandle)
        -> Result<void> {
        return Result<void>::Err(ErrorCode::InvalidState, "Compute bind group binding unsupported",
                                 ErrorSubsystem::Rendering);
    }
    virtual auto Dispatch(std::uint32_t, std::uint32_t, std::uint32_t) -> Result<void> {
        return Result<void>::Err(ErrorCode::InvalidState, "Compute dispatch unsupported",
                                 ErrorSubsystem::Rendering);
    }
    // Records only. Distinct buffers require CopySrc/CopyDst. Disjoint self-copies accept either
    // state and preserve it; FrameGraph declares that compound write as Write/CopyDst. The backend
    // owns its internal read/write scopes and scratch until real submission retirement.
    virtual auto CopyBufferRegion(BufferHandle, std::uint64_t, BufferHandle, std::uint64_t,
                                  std::uint64_t) -> Result<void> {
        return Result<void>::Err(ErrorCode::InvalidState, "Buffer region copy unsupported",
                                 ErrorSubsystem::Rendering);
    }

    // Set the viewport.
    virtual auto SetViewport(const Viewport& viewport) -> Result<void> = 0;

    // Set the scissor rectangle.
    virtual auto SetScissor(const ScissorRect& rect) -> Result<void> = 0;

    // Bind a vertex buffer (v0: single binding, binding=0).
    auto SetVertexBuffer(BufferHandle buffer, std::uint64_t offset = 0) -> Result<void> {
        return SetVertexBufferAt(0, buffer, offset);
    }
    virtual auto SetVertexBufferAt(std::uint32_t slot, BufferHandle buffer,
                                   std::uint64_t offset = 0) -> Result<void> = 0;

    // Bind an index buffer (v0: uint32 index type only). Valid while recording.
    virtual auto SetIndexBuffer(BufferHandle buffer, std::uint64_t offset = 0) -> Result<void> = 0;

    // Bind a bind group (v0: group index maps to the backend's layout slot).
    virtual auto SetBindGroup(std::uint32_t groupIndex, PipelineHandle pipelineLayout,
                              BindGroupHandle bindGroup) -> Result<void> = 0;

    // Draw primitives. v0: non-indexed draw of vertices.
    // vertexCount: number of vertices to draw
    // instanceCount: number of instances (default 1)
    // firstVertex: index of first vertex (default 0)
    // firstInstance: instance ID of first instance (default 0)
    virtual auto Draw(std::uint32_t vertexCount, std::uint32_t instanceCount = 1,
                      std::uint32_t firstVertex = 0, std::uint32_t firstInstance = 0)
        -> Result<void> = 0;

    // Draw indexed primitives. Must be called inside an active rendering pass.
    // v0: uint32 index type only, no base vertex.
    virtual auto DrawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount = 1,
                             std::uint32_t firstIndex = 0, std::int32_t vertexOffset = 0,
                             std::uint32_t firstInstance = 0) -> Result<void> = 0;

    // Push constants to the pipeline. Valid while recording.
    virtual auto PushConstants(PipelineHandle pipelineLayout, ShaderStageMask stages,
                               std::uint32_t offset, std::span<const std::byte> data)
        -> Result<void> = 0;
};

} // namespace duct::rhi
