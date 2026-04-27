#pragma once

#include "engine/core/error/result.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace duct {
namespace rhi {
namespace vulkan {

// Result of physical device selection.
struct PhysicalDeviceInfo {
    VkPhysicalDevice device = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties properties{};
    VkPhysicalDeviceFeatures features{};
    VkPhysicalDeviceVulkan13Features features13{};

    // Queue family indices.
    std::uint32_t graphicsQueueFamily = 0;
    std::uint32_t presentQueueFamily = 0;
    bool hasDedicatedTransferQueue = false;
    bool hasDedicatedComputeQueue = false;

    // Extension support.
    bool supportsSwapchain = false;
    bool supportsDynamicRendering = false;
    bool supportsSynchronization2 = false;

    [[nodiscard]] bool IsValid() const noexcept { return device != VK_NULL_HANDLE; }
};

// Select the best physical device for the given instance and surface.
// Preference: discrete GPU > integrated GPU > anything else.
// Returns an error if no suitable device is found.
auto SelectPhysicalDevice(VkInstance instance, VkSurfaceKHR surface)
    -> Result<PhysicalDeviceInfo>;

} // namespace vulkan
} // namespace rhi
} // namespace duct
