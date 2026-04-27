#pragma once

#include "engine/core/error/result.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>

namespace duct {
namespace rhi {
namespace vulkan {

// Per-frame resources for one frame-in-flight.
// Created once per frame slot, reused each cycle.
struct VulkanFrameData {
    VkCommandPool commandPool = VK_NULL_HANDLE;
    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;

    // Synchronization primitives — one set per frame-in-flight.
    VkSemaphore imageAvailableSemaphore = VK_NULL_HANDLE;
    VkSemaphore renderFinishedSemaphore = VK_NULL_HANDLE;
    VkFence inFlightFence = VK_NULL_HANDLE;

    [[nodiscard]] bool IsValid() const noexcept {
        return commandPool != VK_NULL_HANDLE &&
               commandBuffer != VK_NULL_HANDLE &&
               imageAvailableSemaphore != VK_NULL_HANDLE &&
               renderFinishedSemaphore != VK_NULL_HANDLE &&
               inFlightFence != VK_NULL_HANDLE;
    }
};

// Allocate per-frame resources.
auto CreateFrameData(VkDevice device,
                     std::uint32_t queueFamilyIndex,
                     std::uint32_t count) -> Result<std::unique_ptr<VulkanFrameData[]>>;

// Destroy per-frame resources.
void DestroyFrameData(VkDevice device, VulkanFrameData* frames, std::uint32_t count);

} // namespace vulkan
} // namespace rhi
} // namespace duct
