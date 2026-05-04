#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_command_list.h"

#include <vulkan/vulkan.h>

namespace duct::rhi::vulkan {

class VulkanDevice;
class VulkanBuffer;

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

  private:
    VulkanDevice& device_;
    VkCommandBuffer commandBuffer_ = VK_NULL_HANDLE;
    VkImage currentImage_ = VK_NULL_HANDLE;
    VkImageView currentImageView_ = VK_NULL_HANDLE;
    VkExtent2D swapchainExtent_{};
    bool isRecording_ = false;
    bool isInRendering_ = false;
};

} // namespace duct::rhi::vulkan
