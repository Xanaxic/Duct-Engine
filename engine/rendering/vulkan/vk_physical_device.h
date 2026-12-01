#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_adapter.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace duct::rhi::vulkan {

// Result of physical device selection.
struct PhysicalDeviceInfo {
    VkPhysicalDevice device = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties properties{};
    VkPhysicalDeviceFeatures features{};
    VkPhysicalDeviceVulkan12Features features12{};
    VkPhysicalDeviceVulkan13Features features13{};
    VkPhysicalDeviceDescriptorIndexingProperties descriptorIndexingProperties{};

    // Queue family indices.
    std::uint32_t graphicsQueueFamily = 0;
    std::uint32_t presentQueueFamily = 0;
    std::optional<std::uint32_t> copyQueueFamily;
    std::optional<std::uint32_t> computeQueueFamily;

    // Extension support.
    bool supportsSwapchain = false;
    bool supportsDynamicRendering = false;
    bool supportsSynchronization2 = false;

    // Preferred depth attachment format selected during device probing.
    // Format::Undefined keeps color-only paths available.
    Format preferredDepthFormat = Format::Undefined;

    [[nodiscard]] bool IsValid() const noexcept { return device != VK_NULL_HANDLE; }
};

namespace detail {

[[nodiscard]] constexpr bool SupportsInlineRayQuery(bool deviceAddress, bool extensions,
                                                    VkBool32 accelerationStructure,
                                                    VkBool32 rayQuery) noexcept {
    return deviceAddress && extensions && accelerationStructure == VK_TRUE && rayQuery == VK_TRUE;
}

using EnumerateDeviceExtensionPropertiesFunction =
    VkResult(VKAPI_PTR*)(VkPhysicalDevice physicalDevice, const char* layerName,
                         std::uint32_t* propertyCount, VkExtensionProperties* properties);

// True if the format-feature flags include depth-stencil attachment support.
// Format-agnostic: the caller selects which format's properties to pass.
[[nodiscard]] inline auto
SupportsDepthStencilAttachment(VkFormatFeatureFlags optimalTilingFeatures) noexcept -> bool {
    return (optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0;
}

// Probe whether the device can use `format` as an optimal-tiling depth attachment.
[[nodiscard]] auto ProbeDepthAttachmentSupport(VkPhysicalDevice device, Format format) noexcept
    -> bool;

// Enumerates the device extension list and distinguishes a successful miss from a Vulkan API
// failure. The injectable function is backend-private test infrastructure for the two-call Vulkan
// enumeration contract.
[[nodiscard]] auto
DeviceExtensionSupported(VkPhysicalDevice device, const char* extensionName,
                         EnumerateDeviceExtensionPropertiesFunction enumerateExtensions =
                             vkEnumerateDeviceExtensionProperties) -> Result<bool>;

} // namespace detail

// Select the best physical device for the given instance and surface.
// Preference: discrete GPU > integrated GPU > anything else.
// Returns an error if no suitable device is found.
auto SelectPhysicalDevice(VkInstance instance, VkSurfaceKHR surface) -> Result<PhysicalDeviceInfo>;
auto SelectPhysicalDevice(VkInstance instance, VkSurfaceKHR surface, const AdapterInfo& adapter)
    -> Result<PhysicalDeviceInfo>;

// Window-independent Vulkan adapter enumeration used by the public RHI adapter seam.
auto EnumeratePhysicalDeviceAdapters(VkInstance instance) -> Result<std::vector<AdapterInfo>>;
auto PhysicalDeviceSupportsPresentation(VkInstance instance, VkSurfaceKHR surface,
                                        const AdapterInfo& adapter) -> Result<bool>;

} // namespace duct::rhi::vulkan
