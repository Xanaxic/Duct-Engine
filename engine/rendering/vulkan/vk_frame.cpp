#include "vk_frame.h"
#include "vk_common.h"

namespace duct::rhi::vulkan {

auto CreateFrameData(VkDevice device, std::uint32_t queueFamilyIndex, std::uint32_t count)
    -> Result<std::vector<VulkanFrameData>> {

    // Default-initialize all frames (VK_NULL_HANDLE for all handles).
    std::vector<VulkanFrameData> frames(count);

    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = queueFamilyIndex;

    for (std::uint32_t i = 0; i < count; ++i) {
        // ── Command pool ────────────────────────────────────────
        VkResult result = vkCreateCommandPool(device, &poolInfo, nullptr, &frames[i].commandPool);
        if (result != VK_SUCCESS) {
            // Clean up all frames allocated so far (including partial i).
            DestroyFrameData(device, frames);
            return Result<std::vector<VulkanFrameData>>::Err(
                VkResultToErrorCode(result), BuildVkErrorMessage("vkCreateCommandPool", result));
        }

        // ── Command buffer ──────────────────────────────────────
        VkCommandBufferAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocInfo.commandPool = frames[i].commandPool;
        allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandBufferCount = 1;

        result = vkAllocateCommandBuffers(device, &allocInfo, &frames[i].commandBuffer);
        if (result != VK_SUCCESS) {
            DestroyFrameData(device, frames);
            return Result<std::vector<VulkanFrameData>>::Err(
                VkResultToErrorCode(result),
                BuildVkErrorMessage("vkAllocateCommandBuffers", result));
        }

        // ── Sync primitives ─────────────────────────────────────
        VkSemaphoreCreateInfo semaphoreInfo{};
        semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

        result =
            vkCreateSemaphore(device, &semaphoreInfo, nullptr, &frames[i].imageAvailableSemaphore);
        if (result != VK_SUCCESS) {
            DestroyFrameData(device, frames);
            return Result<std::vector<VulkanFrameData>>::Err(
                VkResultToErrorCode(result),
                BuildVkErrorMessage("vkCreateSemaphore(imageAvailable)", result));
        }

        VkFenceCreateInfo fenceInfo{};
        fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

        result = vkCreateFence(device, &fenceInfo, nullptr, &frames[i].inFlightFence);
        if (result != VK_SUCCESS) {
            DestroyFrameData(device, frames);
            return Result<std::vector<VulkanFrameData>>::Err(
                VkResultToErrorCode(result), BuildVkErrorMessage("vkCreateFence", result));
        }
    }

    return Result<std::vector<VulkanFrameData>>::Ok(std::move(frames));
}

auto RecreateFrameFenceSignaled(VkDevice device, VulkanFrameData& frame) -> Result<void> {
    if (device == VK_NULL_HANDLE) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RecreateFrameFenceSignaled: device is null");
    }

    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    VkFence replacementFence = VK_NULL_HANDLE;
    const VkResult result = vkCreateFence(device, &fenceInfo, nullptr, &replacementFence);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkCreateFence(signaled frame recovery)",
                                                     result));
    }

    if (frame.inFlightFence != VK_NULL_HANDLE) {
        vkDestroyFence(device, frame.inFlightFence, nullptr);
    }
    frame.inFlightFence = replacementFence;

    return Result<void>::Ok();
}

void DestroyFrameData(VkDevice device, std::span<VulkanFrameData> frames) {
    if (frames.empty() || device == VK_NULL_HANDLE)
        return;

    for (auto& frame : frames) {
        if (frame.inFlightFence != VK_NULL_HANDLE) {
            vkDestroyFence(device, frame.inFlightFence, nullptr);
            frame.inFlightFence = VK_NULL_HANDLE;
        }
        if (frame.imageAvailableSemaphore != VK_NULL_HANDLE) {
            vkDestroySemaphore(device, frame.imageAvailableSemaphore, nullptr);
            frame.imageAvailableSemaphore = VK_NULL_HANDLE;
        }
        if (frame.commandPool != VK_NULL_HANDLE) {
            vkDestroyCommandPool(device, frame.commandPool, nullptr);
            frame.commandPool = VK_NULL_HANDLE;
        }
    }
}

} // namespace duct::rhi::vulkan
