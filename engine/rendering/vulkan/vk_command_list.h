#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_command_list.h"

#include <vulkan/vulkan.h>

#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace duct::rhi::vulkan {

class VulkanDevice;
class VulkanBuffer;

namespace detail {

[[nodiscard]] inline auto FindLatestPendingTextureLayout(
    std::span<const std::pair<TextureHandle, VkImageLayout>> layouts,
    TextureHandle texture) noexcept -> std::optional<VkImageLayout> {
    for (auto it = layouts.rbegin(); it != layouts.rend(); ++it) {
        if (it->first == texture) {
            return it->second;
        }
    }
    return std::nullopt;
}

} // namespace detail

// Vulkan implementation of RHICommandList.
// Borrows the current frame's VkCommandBuffer from the device/frame.
// Does NOT own the command buffer — the frame data owns it.
class VulkanCommandList final : public RHICommandList {
  public:
    VulkanCommandList(VulkanDevice& device, VkCommandBuffer commandBuffer, VkImage currentImage,
                      VkImageView currentImageView, VkExtent2D swapchainExtent);
    ~VulkanCommandList() override = default;

    VulkanCommandList(const VulkanCommandList&) = delete;
    auto operator=(const VulkanCommandList&) -> VulkanCommandList& = delete;

    // ── RHICommandList overrides ─────────────────────────────
    auto Begin() -> Result<void> override;
    auto End() -> Result<void> override;
    auto BeginRendering(const RenderingInfo& info) -> Result<void> override;
    auto EndRendering() -> Result<void> override;
    auto SetPipeline(PipelineHandle pipeline) -> Result<void> override;
    auto SetViewport(const Viewport& viewport) -> Result<void> override;
    auto SetScissor(const ScissorRect& rect) -> Result<void> override;
    auto SetVertexBuffer(BufferHandle buffer, std::uint64_t offset = 0) -> Result<void> override;
    auto SetIndexBuffer(BufferHandle buffer, std::uint64_t offset = 0) -> Result<void> override;
    auto BindDescriptorSet(std::uint32_t setIndex, PipelineHandle pipelineLayout,
                           DescriptorSetHandle set) -> Result<void> override;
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
    [[nodiscard]] const std::vector<std::pair<TextureHandle, VkImageLayout>>&
    GetPendingTextureLayouts() const noexcept {
        return pendingTextureLayouts_;
    }

  private:
    enum class ActiveTargetKind : std::uint8_t {
        None,
        Swapchain,
        Texture,
    };

    VulkanDevice& device_;
    VkCommandBuffer commandBuffer_ = VK_NULL_HANDLE;
    VkImage currentImage_ = VK_NULL_HANDLE;
    VkImageView currentImageView_ = VK_NULL_HANDLE;
    VkExtent2D swapchainExtent_{};
    ActiveTargetKind activeTargetKind_ = ActiveTargetKind::None;
    TextureHandle activeTexture_{};
    VkImage activeImage_ = VK_NULL_HANDLE;
    VkImageLayout activeFinalLayout_ = VK_IMAGE_LAYOUT_UNDEFINED;
    std::vector<std::pair<TextureHandle, VkImageLayout>> pendingTextureLayouts_;
    bool isRecording_ = false;
    bool isInRendering_ = false;
};

} // namespace duct::rhi::vulkan
