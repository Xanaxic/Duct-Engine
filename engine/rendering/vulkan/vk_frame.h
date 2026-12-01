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
struct DeviceFrameData {
    VkCommandPool commandPool = VK_NULL_HANDLE;
    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;

    [[nodiscard]] bool IsValid() const noexcept {
        return commandPool != VK_NULL_HANDLE && commandBuffer != VK_NULL_HANDLE;
    }
};

// Allocate the device-global frame ring.
auto CreateDeviceFrameData(VkDevice device, std::uint32_t queueFamilyIndex, std::uint32_t count)
    -> Result<std::vector<DeviceFrameData>>;

// Destroy the device-global frame ring.
void DestroyDeviceFrameData(VkDevice device, std::span<DeviceFrameData> frames);

} // namespace duct::rhi::vulkan
