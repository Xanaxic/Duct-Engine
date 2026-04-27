#pragma once

// Narrow bridge: Platform → Vulkan surface creation.
// This header includes Vulkan types — only include it from Vulkan-using code.
// platform.h does NOT depend on this; RHI depends on Platform via this bridge.

#include "engine/core/error/result.h"
#include "window.h"

#include <vulkan/vulkan.h>

#include <vector>

namespace duct {
namespace platform {

// Create a Vulkan surface for the given window using SDL3.
// The VkInstance must already exist.
// The caller is responsible for destroying the surface via vkDestroySurfaceKHR.
auto CreateVulkanSurface(VkInstance instance, const Window& window)
    -> Result<VkSurfaceKHR>;

// Get the required Vulkan instance extensions for SDL3 surface support
// (e.g. VK_KHR_surface, VK_KHR_win32_surface on Windows).
// Must be called before creating the VkInstance.
[[nodiscard]] auto GetRequiredVulkanInstanceExtensions(const Window& window)
    -> std::vector<const char*>;

} // namespace platform
} // namespace duct
