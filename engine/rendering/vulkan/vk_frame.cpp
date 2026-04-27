#include "vk_frame.h"
#include "vk_common.h"

namespace duct {
namespace rhi {
namespace vulkan {

auto CreateFrameData(VkDevice device,
                     std::uint32_t queueFamilyIndex,
                     std::uint32_t count) -> Result<std::unique_ptr<VulkanFrameData[]>> {

    // Default-initialize all frames (VK_NULL_HANDLE for all handles).
    auto frames = std::make_unique<VulkanFrameData[]>(count);

    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = queueFamilyIndex;

    for (std::uint32_t i = 0; i < count; ++i) {
        // ── Command pool ────────────────────────────────────────
        VkResult result = vkCreateCommandPool(device, &poolInfo, nullptr,
                                              &frames[i].commandPool);
        if (result != VK_SUCCESS) {
            // Clean up all frames allocated so far (including partial i).
            DestroyFrameData(device, frames.get(), i + 1);
            return Result<std::unique_ptr<VulkanFrameData[]>>::Err(
                VkResultToErrorCode(result),
                BuildVkErrorMessage("vkCreateCommandPool", result));
        }

        // ── Command buffer ──────────────────────────────────────
        VkCommandBufferAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocInfo.commandPool = frames[i].commandPool;
        allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandBufferCount = 1;

        result = vkAllocateCommandBuffers(device, &allocInfo, &frames[i].commandBuffer);
        if (result != VK_SUCCESS) {
            DestroyFrameData(device, frames.get(), count);
            return Result<std::unique_ptr<VulkanFrameData[]>>::Err(
                VkResultToErrorCode(result),
                BuildVkErrorMessage("vkAllocateCommandBuffers", result));
        }

        // ── Sync primitives ─────────────────────────────────────
        VkSemaphoreCreateInfo semaphoreInfo{};
        semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

        result = vkCreateSemaphore(device, &semaphoreInfo, nullptr,
                                   &frames[i].imageAvailableSemaphore);
        if (result != VK_SUCCESS) {
            DestroyFrameData(device, frames.get(), count);
            return Result<std::unique_ptr<VulkanFrameData[]>>::Err(
                VkResultToErrorCode(result),
                BuildVkErrorMessage("vkCreateSemaphore(imageAvailable)", result));
        }

        result = vkCreateSemaphore(device, &semaphoreInfo, nullptr,
                                   &frames[i].renderFinishedSemaphore);
        if (result != VK_SUCCESS) {
            DestroyFrameData(device, frames.get(), count);
            return Result<std::unique_ptr<VulkanFrameData[]>>::Err(
                VkResultToErrorCode(result),
                BuildVkErrorMessage("vkCreateSemaphore(renderFinished)", result));
        }

        VkFenceCreateInfo fenceInfo{};
        fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

        result = vkCreateFence(device, &fenceInfo, nullptr, &frames[i].inFlightFence);
        if (result != VK_SUCCESS) {
            DestroyFrameData(device, frames.get(), count);
            return Result<std::unique_ptr<VulkanFrameData[]>>::Err(
                VkResultToErrorCode(result),
                BuildVkErrorMessage("vkCreateFence", result));
        }
    }

    return Result<std::unique_ptr<VulkanFrameData[]>>::Ok(std::move(frames));
}

void DestroyFrameData(VkDevice device, VulkanFrameData* frames, std::uint32_t count) {
    if (!frames || device == VK_NULL_HANDLE) return;

    for (std::uint32_t i = 0; i < count; ++i) {
        if (frames[i].inFlightFence != VK_NULL_HANDLE) {
            vkDestroyFence(device, frames[i].inFlightFence, nullptr);
            frames[i].inFlightFence = VK_NULL_HANDLE;
        }
        if (frames[i].renderFinishedSemaphore != VK_NULL_HANDLE) {
            vkDestroySemaphore(device, frames[i].renderFinishedSemaphore, nullptr);
            frames[i].renderFinishedSemaphore = VK_NULL_HANDLE;
        }
        if (frames[i].imageAvailableSemaphore != VK_NULL_HANDLE) {
            vkDestroySemaphore(device, frames[i].imageAvailableSemaphore, nullptr);
            frames[i].imageAvailableSemaphore = VK_NULL_HANDLE;
        }
        if (frames[i].commandPool != VK_NULL_HANDLE) {
            vkDestroyCommandPool(device, frames[i].commandPool, nullptr);
            frames[i].commandPool = VK_NULL_HANDLE;
        }
    }
}

} // namespace vulkan
} // namespace rhi
} // namespace duct
