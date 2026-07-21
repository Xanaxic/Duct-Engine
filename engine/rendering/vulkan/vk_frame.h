#pragma once

#include "engine/core/error/result.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>
#include <vector>

namespace duct::rhi::vulkan {

// Device-owned resources for one global frame-in-flight slot. Presentation-target synchronization
// is deliberately excluded: each target owns its own acquire/present primitives indexed by this
// device slot.
struct VulkanDeviceFrameData {
    VkCommandPool commandPool = VK_NULL_HANDLE;
    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    VkFence inFlightFence = VK_NULL_HANDLE;

    [[nodiscard]] bool IsValid() const noexcept {
        return commandPool != VK_NULL_HANDLE && commandBuffer != VK_NULL_HANDLE &&
               inFlightFence != VK_NULL_HANDLE;
    }
};

// Allocate the device-global frame ring.
auto CreateDeviceFrameData(VkDevice device, std::uint32_t queueFamilyIndex, std::uint32_t count)
    -> Result<std::vector<VulkanDeviceFrameData>>;

// Restore an unsubmitted frame slot to the same fence state as a fresh frame.
auto RecreateDeviceFrameFenceSignaled(VkDevice device, VulkanDeviceFrameData& frame)
    -> Result<void>;

// Destroy the device-global frame ring.
void DestroyDeviceFrameData(VkDevice device, std::span<VulkanDeviceFrameData> frames);

} // namespace duct::rhi::vulkan
