#pragma once

#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/core/error/result.h"

#include <vulkan/vulkan.h>

namespace duct {
namespace rhi {
namespace vulkan {

class VulkanDevice;
class VulkanBuffer;

// Vulkan implementation of RHICommandList.
// Borrows the current frame's VkCommandBuffer from the device/frame.
// Does NOT own the command buffer — the frame data owns it.
class VulkanCommandList final : public RHICommandList {
public:
    VulkanCommandList(VulkanDevice& device,
                      VkCommandBuffer commandBuffer,
                      VkImage currentImage,
                      VkImageView currentImageView,
                      VkExtent2D swapchainExtent,
                      VkFormat swapchainFormat);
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
    auto Draw(std::uint32_t vertexCount,
              std::uint32_t instanceCount = 1,
              std::uint32_t firstVertex = 0,
              std::uint32_t firstInstance = 0) -> Result<void> override;

    // Direct access for submit (internal use).
    [[nodiscard]] VkCommandBuffer GetVkCommandBuffer() const noexcept { return commandBuffer_; }

private:
    VulkanDevice& device_;
    VkCommandBuffer commandBuffer_ = VK_NULL_HANDLE;
    VkImage currentImage_ = VK_NULL_HANDLE;
    VkImageView currentImageView_ = VK_NULL_HANDLE;
    VkExtent2D swapchainExtent_{};
    VkFormat swapchainFormat_ = VK_FORMAT_UNDEFINED;
    bool isRecording_ = false;
    bool isInRendering_ = false;
};

} // namespace vulkan
} // namespace rhi
} // namespace duct
