#pragma once

#include "engine/core/error/result.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>
#include <vector>

namespace duct::rhi::vulkan {

// Per-frame resources for one frame-in-flight.
// Created once per frame slot, reused each cycle.
struct VulkanFrameData {
    VkCommandPool commandPool = VK_NULL_HANDLE;
    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;

    // Synchronization primitives — one set per frame-in-flight.
    VkSemaphore imageAvailableSemaphore = VK_NULL_HANDLE;
    VkFence inFlightFence = VK_NULL_HANDLE;

    [[nodiscard]] bool IsValid() const noexcept {
        return commandPool != VK_NULL_HANDLE && commandBuffer != VK_NULL_HANDLE &&
               imageAvailableSemaphore != VK_NULL_HANDLE && inFlightFence != VK_NULL_HANDLE;
    }
};

// Allocate per-frame resources.
auto CreateFrameData(VkDevice device, std::uint32_t queueFamilyIndex, std::uint32_t count)
    -> Result<std::vector<VulkanFrameData>>;

// Restore an unsubmitted frame slot to the same fence state as a fresh frame.
auto RecreateFrameFenceSignaled(VkDevice device, VulkanFrameData& frame) -> Result<void>;

// Destroy per-frame resources.
void DestroyFrameData(VkDevice device, std::span<VulkanFrameData> frames);

} // namespace duct::rhi::vulkan
