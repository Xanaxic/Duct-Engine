#include "vk_physical_device.h"
#include "vk_common.h"

#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_depth_format.h"

#include <algorithm>
#include <set>
#include <string>

namespace duct::rhi::vulkan {

namespace detail {

auto ProbeDepthAttachmentSupport(VkPhysicalDevice device, Format format) noexcept -> bool {
    const VkFormat vkFormat = ToVkFormat(format);
    if (vkFormat == VK_FORMAT_UNDEFINED) {
        return false;
    }
    VkFormatProperties props{};
    vkGetPhysicalDeviceFormatProperties(device, vkFormat, &props);
    return SupportsDepthStencilAttachment(props.optimalTilingFeatures);
}

} // namespace detail

namespace {

// Score a physical device. Higher = better.
[[nodiscard]] auto ScorePhysicalDevice(const VkPhysicalDeviceProperties& props) -> int {
    int score = 0;

    if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
        score += 1000;
    } else if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) {
        score += 100;
    } else if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU) {
        score += 50;
    }

    // Prefer devices with more VRAM (approximate via limits)
    score += static_cast<int>(props.limits.maxImageDimension2D / 1024);

    return score;
}

// Check if the device supports the required extensions.
[[nodiscard]] auto CheckDeviceExtensions(VkPhysicalDevice device,
                                         const std::vector<const char*>& requiredExtensions)
    -> bool {
    std::uint32_t extCount = 0;
    vkEnumerateDeviceExtensionProperties(device, nullptr, &extCount, nullptr);

    std::vector<VkExtensionProperties> availableExtensions(extCount);
    vkEnumerateDeviceExtensionProperties(device, nullptr, &extCount, availableExtensions.data());

    std::set<std::string> required(requiredExtensions.begin(), requiredExtensions.end());
    for (const auto& ext : availableExtensions) {
        required.erase(ext.extensionName);
    }

    return required.empty();
}

// Find queue families for the given physical device and surface.
[[nodiscard]] auto FindQueueFamilies(VkPhysicalDevice device, VkSurfaceKHR surface)
    -> std::optional<std::pair<std::uint32_t, std::uint32_t>> {
    std::uint32_t queueFamilyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &queueFamilyCount, nullptr);

    std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &queueFamilyCount, queueFamilies.data());

    std::optional<std::uint32_t> graphicsFamily;
    std::optional<std::uint32_t> presentFamily;

    for (std::uint32_t i = 0; i < queueFamilyCount; ++i) {
        if (queueFamilies[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            graphicsFamily = i;
        }

        VkBool32 presentSupport = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(device, i, surface, &presentSupport);
        if (presentSupport) {
            presentFamily = i;
        }

        if (graphicsFamily.has_value() && presentFamily.has_value()) {
            break;
        }
    }

    if (!graphicsFamily.has_value() || !presentFamily.has_value()) {
        return std::nullopt;
    }

    return std::make_pair(*graphicsFamily, *presentFamily);
}

// Populate Vulkan 1.3 features struct.
[[nodiscard]] auto GetVulkan13Features(VkPhysicalDevice device)
    -> VkPhysicalDeviceVulkan13Features {
    VkPhysicalDeviceVulkan13Features features13{};
    features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;

    VkPhysicalDeviceFeatures2 features2{};
    features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features2.pNext = &features13;

    vkGetPhysicalDeviceFeatures2(device, &features2);

    return features13;
}

} // namespace

// ── SelectPhysicalDevice ─────────────────────────────────────────

auto SelectPhysicalDevice(VkInstance instance, VkSurfaceKHR surface) -> Result<PhysicalDeviceInfo> {

    std::uint32_t deviceCount = 0;
    const VkResult enumResult = vkEnumeratePhysicalDevices(instance, &deviceCount, nullptr);
    if (enumResult != VK_SUCCESS) {
        return Result<PhysicalDeviceInfo>::Err(
            VkResultToErrorCode(enumResult),
            BuildVkErrorMessage("vkEnumeratePhysicalDevices", enumResult));
    }

    if (deviceCount == 0) {
        return Result<PhysicalDeviceInfo>::Err(ErrorCode::Unknown,
                                               "No Vulkan-capable physical devices found");
    }

    std::vector<VkPhysicalDevice> devices(deviceCount);
    vkEnumeratePhysicalDevices(instance, &deviceCount, devices.data());

    const std::vector<const char*> requiredExtensions = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
    };

    // Evaluate and score each device.
    struct Candidate {
        VkPhysicalDevice device = VK_NULL_HANDLE;
        PhysicalDeviceInfo info;
        int score = 0;
    };

    std::vector<Candidate> candidates;

    for (const auto device : devices) {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(device, &props);

        // Must support Vulkan 1.3.
        if (props.apiVersion < VK_API_VERSION_1_3) {
            DUCT_LOG_DEBUG(
                log::Category{"Vulkan"},
                "Device '%s' does not support Vulkan 1.3 (apiVersion=%d.%d.%d), skipping",
                props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion),
                VK_API_VERSION_MINOR(props.apiVersion), VK_API_VERSION_PATCH(props.apiVersion));
            continue;
        }

        // Must support required device extensions.
        if (!CheckDeviceExtensions(device, requiredExtensions)) {
            DUCT_LOG_DEBUG(log::Category{"Vulkan"},
                           "Device '%s' does not support required extensions, skipping",
                           props.deviceName);
            continue;
        }

        // Must have graphics and present queue families.
        auto queues = FindQueueFamilies(device, surface);
        if (!queues.has_value()) {
            DUCT_LOG_DEBUG(log::Category{"Vulkan"},
                           "Device '%s' does not have required queue families, skipping",
                           props.deviceName);
            continue;
        }

        PhysicalDeviceInfo info;
        info.device = device;
        info.properties = props;
        vkGetPhysicalDeviceFeatures(device, &info.features);
        info.features13 = GetVulkan13Features(device);
        info.graphicsQueueFamily = queues->first;
        info.presentQueueFamily = queues->second;
        info.supportsSwapchain = true;

        // Check for dynamic rendering (Vulkan 1.3 core, but verify).
        info.supportsDynamicRendering = (info.features13.dynamicRendering == VK_TRUE);
        info.supportsSynchronization2 = (info.features13.synchronization2 == VK_TRUE);

        if (!info.supportsDynamicRendering || !info.supportsSynchronization2) {
            DUCT_LOG_DEBUG(log::Category{"Vulkan"},
                           "Device '%s' is missing dynamic rendering or synchronization2, skipping",
                           props.deviceName);
            continue;
        }

        // Select the preferred depth attachment format without gating color-only devices.
        {
            info.preferredDepthFormat = SelectDepthFormat([device](Format format) {
                return detail::ProbeDepthAttachmentSupport(device, format);
            });
            if (info.preferredDepthFormat == Format::Undefined) {
                DUCT_LOG_WARN(log::Category{"Vulkan"},
                              "Device '%s' supports no preferred depth attachment format; "
                              "color-only rendering remains available",
                              props.deviceName);
            }
        }

        // Check for optional dedicated queues.
        {
            std::uint32_t qfCount = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(device, &qfCount, nullptr);
            std::vector<VkQueueFamilyProperties> queueFamilies(qfCount);
            vkGetPhysicalDeviceQueueFamilyProperties(device, &qfCount, queueFamilies.data());

            for (std::uint32_t i = 0; i < qfCount; ++i) {
                if (i != info.graphicsQueueFamily && i != info.presentQueueFamily) {
                    const auto& qf = queueFamilies[i];
                    if ((qf.queueFlags & VK_QUEUE_COMPUTE_BIT) &&
                        !(qf.queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
                        info.hasDedicatedComputeQueue = true;
                    }
                    if ((qf.queueFlags & VK_QUEUE_TRANSFER_BIT) &&
                        !(qf.queueFlags & VK_QUEUE_GRAPHICS_BIT) &&
                        !(qf.queueFlags & VK_QUEUE_COMPUTE_BIT)) {
                        info.hasDedicatedTransferQueue = true;
                    }
                }
            }
        }

        const int score = ScorePhysicalDevice(props);
        candidates.push_back({device, info, score});

        DUCT_LOG_INFO(
            log::Category{"Vulkan"},
            "Device candidate: '%s' (type=%d, VRAM approx=%d MB, dynamicRendering=%d, "
            "preferredDepthFormat=%d, score=%d)",
            props.deviceName, static_cast<int>(props.deviceType),
            static_cast<int>(props.limits.maxImageDimension2D / 1024),
            info.supportsDynamicRendering ? 1 : 0,
            static_cast<int>(info.preferredDepthFormat), score);
    }

    if (candidates.empty()) {
        return Result<PhysicalDeviceInfo>::Err(
            ErrorCode::Unknown,
            "No suitable Vulkan physical device found (Vulkan 1.3 + swapchain required)");
    }

    // Select the highest-scoring device.
    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate& a, const Candidate& b) { return a.score > b.score; });

    const auto& best = candidates.front();
    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Selected device: '%s' (score=%d)",
                  best.info.properties.deviceName, best.score);

    return Result<PhysicalDeviceInfo>::Ok(best.info);
}

} // namespace duct::rhi::vulkan
