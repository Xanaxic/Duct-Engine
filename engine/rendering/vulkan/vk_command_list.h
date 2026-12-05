#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_presentation.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_timestamp.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <vulkan/vulkan.h>

#include <cmath>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace duct::rhi::vulkan {

class Device;
class Buffer;

namespace detail {

[[nodiscard]] inline auto
FindLatestPendingTextureLayout(std::span<const std::pair<TextureHandle, VkImageLayout>> layouts,
                               TextureHandle texture) noexcept -> std::optional<VkImageLayout> {
    for (auto it = layouts.rbegin(); it != layouts.rend(); ++it) {
        if (it->first == texture) {
            return it->second;
        }
    }
    return std::nullopt;
}

// Returns VK_IMAGE_ASPECT_DEPTH_BIT for depth formats, VK_IMAGE_ASPECT_COLOR_BIT otherwise.
[[nodiscard]] inline VkImageAspectFlags DepthAspectForFormat(Format format) noexcept {
    return IsDepthFormat(format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
}

[[nodiscard]] inline auto ValidateRenderingInfo(const RenderingInfo& info) -> Result<void> {
    if (info.renderWidth == 0 || info.renderHeight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: render extent must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!info.hasColor) {
        if (!info.hasDepth) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "BeginRendering: requires a color or depth attachment",
                                     ErrorSubsystem::Rendering);
        }
        return Result<void>::Ok();
    }
    if (info.colorAttachment.format == Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: color attachment format is undefined",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (IsDepthFormat(info.colorAttachment.format)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: color attachment format must be a color format",
                                 duct::ErrorSubsystem::Rendering);
    }

    if (info.colorAttachment.target.kind == RenderingAttachmentTargetKind::Texture &&
        info.colorAttachment.finalState == ResourceState::Present) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: texture target finalState must not be Present",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (info.colorAttachment.finalState == ResourceState::DepthWrite ||
        info.colorAttachment.finalState == ResourceState::DepthRead) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: color attachment finalState must not be "
                                 "DepthWrite or DepthRead",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

// Validate the depth attachment fields against an already-fetched TextureInfo.
// Does NOT require a live device — all checks are pure data comparisons.
[[nodiscard]] inline auto ValidateDepthAttachment(const RenderingInfo& info,
                                                  const TextureInfo& depthTextureInfo)
    -> Result<void> {
    // target.kind must be Texture (presentation targets are rejected).
    if (info.depthAttachment.target.kind != RenderingAttachmentTargetKind::Texture) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: depth attachment target must be Texture, "
                                 "not PresentationTarget",
                                 duct::ErrorSubsystem::Rendering);
    }
    // depthAttachment.format must be a depth format.
    if (!IsDepthFormat(info.depthAttachment.format)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: depth attachment format must be a depth format",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsAllowedDepthTextureUsage(depthTextureInfo.format, depthTextureInfo.usage)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: depth texture requires DepthStencilAttachment; "
                                 "only Sampled, TransferSrc and "
                                 "TransferDst may be added",
                                 duct::ErrorSubsystem::Rendering);
    }
    // depthTextureInfo.format must equal depthAttachment.format.
    if (depthTextureInfo.format != info.depthAttachment.format) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "BeginRendering: depth texture format does not match depth attachment format",
            duct::ErrorSubsystem::Rendering);
    }
    // renderWidth <= depthTextureInfo.width AND renderHeight <= depthTextureInfo.height.
    if (info.renderWidth > depthTextureInfo.width || info.renderHeight > depthTextureInfo.height) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: render extent exceeds depth texture extent",
                                 duct::ErrorSubsystem::Rendering);
    }
    // clearDepth must be finite and in [0.0, 1.0].
    if (!std::isfinite(info.depthAttachment.clearDepth)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: clearDepth must be finite",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (info.depthAttachment.clearDepth < 0.0f || info.depthAttachment.clearDepth > 1.0f) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: clearDepth must be in [0.0, 1.0]",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (info.depthAttachment.finalState != ResourceState::DepthWrite &&
        info.depthAttachment.finalState != ResourceState::DepthRead) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "BeginRendering: depth attachment finalState must be DepthWrite or DepthRead",
            duct::ErrorSubsystem::Rendering);
    }
    if (info.depthAttachment.finalState == ResourceState::DepthRead &&
        info.depthAttachment.loadOp != LoadOp::Load) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: read-only depth attachment requires Load",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (info.depthAttachment.finalState == ResourceState::DepthRead &&
        info.depthAttachment.storeOp != StoreOp::None) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: read-only depth attachment requires None storeOp",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto
ValidatePipelineAttachmentFormats(VkFormat renderingColorFormat, bool renderingHasDepth,
                                  VkFormat renderingDepthFormat, VkFormat pipelineColorFormat,
                                  VkFormat pipelineDepthFormat) -> Result<void> {
    if (renderingColorFormat != pipelineColorFormat) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "SetPipeline: pipeline color attachment format does not match active rendering",
            duct::ErrorSubsystem::Rendering);
    }
    if (renderingHasDepth) {
        if (pipelineDepthFormat == VK_FORMAT_UNDEFINED) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "SetPipeline: active rendering has depth but pipeline has no depth format",
                duct::ErrorSubsystem::Rendering);
        }
        if (renderingDepthFormat != pipelineDepthFormat) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "SetPipeline: pipeline depth attachment format does not match active rendering",
                duct::ErrorSubsystem::Rendering);
        }
    } else if (pipelineDepthFormat != VK_FORMAT_UNDEFINED) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "SetPipeline: pipeline declares depth but active rendering has no depth attachment",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

} // namespace detail

// Vulkan implementation of CommandList.
// Borrows the current frame's VkCommandBuffer from the device/frame.
// Does NOT own the command buffer — the frame data owns it.
struct QueueHandoff {
    TextureHandle texture{};
    BufferHandle buffer{};
    ResourceState before = ResourceState::Undefined;
    ResourceState after = ResourceState::Undefined;
    GpuQueueClass release = GpuQueueClass::Graphics;
    GpuQueueClass acquire = GpuQueueClass::Graphics;

    [[nodiscard]] auto operator==(const QueueHandoff&) const noexcept -> bool = default;
};

class CommandList final : public rhi::CommandList {
  public:
    CommandList(Device& device, VkCommandBuffer commandBuffer,
                GpuQueueClass channel = GpuQueueClass::Graphics, bool presentation = false);
    ~CommandList() override = default;

    CommandList(const CommandList&) = delete;
    auto operator=(const CommandList&) -> CommandList& = delete;

    // ── CommandList overrides ─────────────────────────────
    auto Begin() -> Result<void> override;
    auto End() -> Result<void> override;
    auto ResetTimestamps(TimestampQueryPoolHandle pool, std::uint32_t first, std::uint32_t count)
        -> Result<void> override;
    auto WriteTimestamp(TimestampQueryPoolHandle pool, std::uint32_t index)
        -> Result<void> override;
    auto ResolveTimestamps(TimestampQueryPoolHandle pool, std::uint32_t first, std::uint32_t count)
        -> Result<void> override;
    auto BeginRendering(const RenderingInfo& info) -> Result<void> override;
    auto EndRendering() -> Result<void> override;
    auto BuildAccelerationStructure(const AccelerationStructureBuildDesc& desc)
        -> Result<void> override;
    auto TransitionResources(std::span<const ResourceBarrierDesc> barriers)
        -> Result<void> override;
    auto ExpectBatchEntryStates(std::span<const ResourceBarrierDesc> states)
        -> Result<void> override;
    auto CopyTextureRegion(const RenderingAttachmentTarget& source, TextureHandle destination,
                           const TextureCopyRegion& region) -> Result<void> override;
    auto CopyBufferToTexture(BufferHandle src, std::uint64_t srcOffset,
                             std::uint32_t srcRowPitchBytes, TextureHandle dst,
                             const TextureCopyRegion& dstRegion) -> Result<void> override;
    auto CopyTextureToBuffer(TextureHandle src, BufferHandle dst, std::uint32_t rowPitch)
        -> Result<void> override;
    auto SetPipeline(PipelineHandle pipeline) -> Result<void> override;
    auto SetComputePipeline(PipelineHandle pipeline) -> Result<void> override;
    auto SetComputeBindGroup(std::uint32_t groupIndex, PipelineHandle pipelineLayout,
                             BindGroupHandle bindGroup) -> Result<void> override;
    auto Dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) -> Result<void> override;
    auto CopyBufferRegion(BufferHandle src, std::uint64_t srcOffset, BufferHandle dst,
                          std::uint64_t dstOffset, std::uint64_t size) -> Result<void> override;
    auto SetViewport(const Viewport& viewport) -> Result<void> override;
    auto SetScissor(const ScissorRect& rect) -> Result<void> override;
    auto SetVertexBufferAt(std::uint32_t slot, BufferHandle buffer, std::uint64_t offset = 0)
        -> Result<void> override;
    auto SetIndexBuffer(BufferHandle buffer, std::uint64_t offset = 0) -> Result<void> override;
    auto SetBindGroup(std::uint32_t groupIndex, PipelineHandle pipelineLayout,
                      BindGroupHandle bindGroup) -> Result<void> override;
    auto Draw(std::uint32_t vertexCount, std::uint32_t instanceCount = 1,
              std::uint32_t firstVertex = 0, std::uint32_t firstInstance = 0)
        -> Result<void> override;
    auto DrawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount = 1,
                     std::uint32_t firstIndex = 0, std::int32_t vertexOffset = 0,
                     std::uint32_t firstInstance = 0) -> Result<void> override;
    auto PushConstants(PipelineHandle pipelineLayout, ShaderStageMask stages, std::uint32_t offset,
                       std::span<const std::byte> data) -> Result<void> override;

    // Direct access for submit (internal use).
    [[nodiscard]] VkCommandBuffer GetVkCommandBuffer() const noexcept { return commandBuffer_; }
    [[nodiscard]] auto IsExecutable() const noexcept -> bool { return isExecutable_; }
    [[nodiscard]] const std::vector<std::pair<TextureHandle, VkImageLayout>>&
    GetPendingTextureLayouts() const noexcept {
        return pendingTextureLayouts_;
    }
    [[nodiscard]] auto TimestampRanges() const noexcept -> std::span<const TimestampQueryRange> {
        return timestampRanges_;
    }
    struct TextureHandleHash {
        auto operator()(TextureHandle texture) const noexcept -> std::size_t {
            return Hash(texture);
        }
    };
    using BatchTextureLayouts = std::unordered_map<TextureHandle, VkImageLayout, TextureHandleHash>;
    auto ValidateBatchEntryStates(const BatchTextureLayouts& priorLayouts = {}) const
        -> Result<void>;
    auto ValidateTimestampSubmission() const -> Result<void>;
    void ResetHostTimestamps() noexcept;
    void CommitTimestampSubmission(QueuePoint point) noexcept;

    [[nodiscard]] auto GetQueueHandoffs() const noexcept -> std::span<const QueueHandoff> {
        return queueHandoffs_;
    }
    [[nodiscard]] auto GetPendingPresentationLayouts() const noexcept
        -> const std::vector<std::pair<PresentationTargetHandle, VkImageLayout>>& {
        return pendingPresentationLayouts_;
    }

  private:
    using NativeBarrier =
        std::variant<VkImageMemoryBarrier2, VkBufferMemoryBarrier2, VkMemoryBarrier2>;
    [[nodiscard]] auto PrepareAliasingBarrier(const ResourceAliasingBarrierDesc& desc)
        -> Result<NativeBarrier>;
    [[nodiscard]] auto PredictedTextureLayout(TextureHandle texture) const noexcept
        -> std::optional<VkImageLayout>;
    enum class ActiveTargetKind : std::uint8_t {
        None,
        PresentationTarget,
        Texture,
    };

    Device& device_;
    VkCommandBuffer commandBuffer_ = VK_NULL_HANDLE;
    GpuQueueClass channel_;
    bool presentation_;
    // Color active target
    ActiveTargetKind activeTargetKind_ = ActiveTargetKind::None;
    PresentationTargetHandle activePresentationTarget_{};
    TextureHandle activeTexture_{};
    VkImage activeImage_ = VK_NULL_HANDLE;
    VkImageLayout activeFinalLayout_ = VK_IMAGE_LAYOUT_UNDEFINED;
    // Depth active target (independent of color)
    bool activeHasDepth_ = false;
    VkImage activeDepthImage_ = VK_NULL_HANDLE;
    TextureHandle activeDepthTexture_{};
    VkImageLayout activeDepthFinalLayout_ = VK_IMAGE_LAYOUT_UNDEFINED;
    std::vector<std::pair<TextureHandle, VkImageLayout>> pendingTextureLayouts_;
    std::vector<std::pair<TextureHandle, VkImageLayout>> entryTextureLayouts_;
    std::vector<QueueHandoff> queueHandoffs_;
    std::vector<TimestampQueryRange> timestampRanges_;
    std::vector<std::pair<PresentationTargetHandle, VkImageLayout>> pendingPresentationLayouts_;
    VkFormat activeColorAttachmentFormat_ = VK_FORMAT_UNDEFINED;
    VkFormat activeDepthAttachmentFormat_ = VK_FORMAT_UNDEFINED;
    bool boundPipelineWritesDepth_ = false;
    bool hasBoundGraphicsPipeline_ = false;
    VertexBufferStrides vertexStrides_{};
    std::array<std::uint64_t, kVertexBufferSlots> vertexBindingSizes_{};
    PipelineHandle computeLayout_{};
    VkFormat boundPipelineColorAttachmentFormat_ = VK_FORMAT_UNDEFINED;
    VkFormat boundPipelineDepthAttachmentFormat_ = VK_FORMAT_UNDEFINED;
    bool isRecording_ = false;
    bool isExecutable_ = false;
    bool isInRendering_ = false;
    bool activeExternalTransitions_ = false;

    [[nodiscard]] auto ValidateBoundGraphicsPipeline() const -> Result<void>;
};

} // namespace duct::rhi::vulkan
