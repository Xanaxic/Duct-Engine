#include "engine/rendering/vulkan/vk_physical_device.h"
#include "engine/rendering/vulkan/vk_common.h"

#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_depth_format.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <set>
#include <string>
#include <utility>

namespace duct::rhi::vulkan {

namespace detail {

[[nodiscard]] auto
EnumerateDeviceExtensions(VkPhysicalDevice device,
                          EnumerateDeviceExtensionPropertiesFunction enumerateExtensions)
    -> Result<std::vector<VkExtensionProperties>> {
    if (enumerateExtensions == nullptr) {
        return Result<std::vector<VkExtensionProperties>>::Err(
            ErrorCode::InvalidData, "Vulkan device extension enumeration requires a valid function",
            duct::ErrorSubsystem::Rendering);
    }

    std::uint32_t extensionCount = 0;
    const VkResult countResult = enumerateExtensions(device, nullptr, &extensionCount, nullptr);
    if (countResult != VK_SUCCESS) {
        return Result<std::vector<VkExtensionProperties>>::Err(
            MakeVkError("vkEnumerateDeviceExtensionProperties(count)", countResult));
    }
    if (extensionCount == 0) {
        return Result<std::vector<VkExtensionProperties>>::Ok({});
    }

    std::vector<VkExtensionProperties> extensions(extensionCount);
    const VkResult listResult =
        enumerateExtensions(device, nullptr, &extensionCount, extensions.data());
    if (listResult != VK_SUCCESS) {
        return Result<std::vector<VkExtensionProperties>>::Err(
            MakeVkError("vkEnumerateDeviceExtensionProperties(list)", listResult));
    }
    extensions.resize(extensionCount);
    return Result<std::vector<VkExtensionProperties>>::Ok(std::move(extensions));
}

auto DeviceExtensionSupported(VkPhysicalDevice device, const char* extensionName,
                              EnumerateDeviceExtensionPropertiesFunction enumerateExtensions)
    -> Result<bool> {
    if (extensionName == nullptr || extensionName[0] == '\0') {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "Vulkan device extension probe requires an extension name",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto extensionsResult = EnumerateDeviceExtensions(device, enumerateExtensions);
    if (extensionsResult.IsErr()) {
        return Result<bool>::Err(std::move(extensionsResult).TakeError());
    }
    const auto& extensions = extensionsResult.Unwrap();
    const bool supported =
        std::any_of(extensions.begin(), extensions.end(), [extensionName](const auto& extension) {
            return std::strcmp(extension.extensionName, extensionName) == 0;
        });
    return Result<bool>::Ok(supported);
}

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

[[nodiscard]] auto MapAdapterType(VkPhysicalDeviceType type) noexcept -> AdapterType {
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
        return AdapterType::DiscreteGpu;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
        return AdapterType::IntegratedGpu;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
        return AdapterType::VirtualGpu;
    case VK_PHYSICAL_DEVICE_TYPE_CPU:
        return AdapterType::Software;
    case VK_PHYSICAL_DEVICE_TYPE_OTHER:
    default:
        return AdapterType::Other;
    }
}

template <std::size_t Size>
[[nodiscard]] auto HasAnyNonZeroByte(const std::array<std::byte, Size>& bytes) noexcept -> bool {
    return std::any_of(bytes.begin(), bytes.end(),
                       [](std::byte value) noexcept { return value != std::byte{}; });
}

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
    -> Result<bool> {
    auto availableExtensionsResult =
        detail::EnumerateDeviceExtensions(device, vkEnumerateDeviceExtensionProperties);
    if (availableExtensionsResult.IsErr()) {
        return Result<bool>::Err(std::move(availableExtensionsResult).TakeError());
    }
    const auto& availableExtensions = availableExtensionsResult.Unwrap();

    std::set<std::string> required(requiredExtensions.begin(), requiredExtensions.end());
    for (const auto& ext : availableExtensions) {
        required.erase(ext.extensionName);
    }

    return Result<bool>::Ok(required.empty());
}

[[nodiscard]] auto FindGraphicsQueueFamily(VkPhysicalDevice device)
    -> std::optional<std::uint32_t> {
    std::uint32_t queueFamilyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &queueFamilyCount, nullptr);

    std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &queueFamilyCount, queueFamilies.data());

    for (std::uint32_t i = 0; i < queueFamilyCount; ++i) {
        if (queueFamilies[i].queueCount == 0)
            continue;
        if ((queueFamilies[i].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) ==
            (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) {
            return i;
        }
    }
    return std::nullopt;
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
        if (queueFamilies[i].queueCount == 0)
            continue;
        if ((queueFamilies[i].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) ==
            (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) {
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
[[nodiscard]] auto GetFeatures13(VkPhysicalDevice device) -> VkPhysicalDeviceVulkan13Features {
    VkPhysicalDeviceVulkan13Features features13{};
    features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;

    VkPhysicalDeviceFeatures2 features2{};
    features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features2.pNext = &features13;

    vkGetPhysicalDeviceFeatures2(device, &features2);

    return features13;
}

[[nodiscard]] auto GetFeatures12(VkPhysicalDevice device) -> VkPhysicalDeviceVulkan12Features {
    VkPhysicalDeviceVulkan12Features features12{};
    features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;

    VkPhysicalDeviceFeatures2 features2{};
    features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features2.pNext = &features12;

    vkGetPhysicalDeviceFeatures2(device, &features2);

    return features12;
}

[[nodiscard]] auto GetDescriptorIndexingProperties(VkPhysicalDevice device)
    -> VkPhysicalDeviceDescriptorIndexingProperties {
    VkPhysicalDeviceDescriptorIndexingProperties properties{};
    properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_PROPERTIES;

    VkPhysicalDeviceProperties2 properties2{};
    properties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    properties2.pNext = &properties;

    vkGetPhysicalDeviceProperties2(device, &properties2);

    return properties;
}

[[nodiscard]] auto GetDedicatedMemoryBytes(VkPhysicalDevice device) noexcept -> std::uint64_t {
    VkPhysicalDeviceMemoryProperties memoryProperties{};
    vkGetPhysicalDeviceMemoryProperties(device, &memoryProperties);

    std::uint64_t dedicatedMemoryBytes = 0;
    for (std::uint32_t i = 0; i < memoryProperties.memoryHeapCount; ++i) {
        if ((memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) {
            dedicatedMemoryBytes += memoryProperties.memoryHeaps[i].size;
        }
    }
    return dedicatedMemoryBytes;
}

[[nodiscard]] auto SupportsRequiredDeviceFeatures(VkPhysicalDevice device,
                                                  const VkPhysicalDeviceProperties& props)
    -> Result<bool> {
    if (props.apiVersion < VK_API_VERSION_1_3) {
        return Result<bool>::Ok(false);
    }

    const std::vector<const char*> requiredExtensions = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
    };
    auto extensionsSupported = CheckDeviceExtensions(device, requiredExtensions);
    if (extensionsSupported.IsErr()) {
        return Result<bool>::Err(std::move(extensionsSupported).TakeError());
    }
    if (!extensionsSupported.Unwrap()) {
        return Result<bool>::Ok(false);
    }

    if (!FindGraphicsQueueFamily(device).has_value()) {
        return Result<bool>::Ok(false);
    }

    const VkPhysicalDeviceVulkan13Features features13 = GetFeatures13(device);
    return Result<bool>::Ok(features13.dynamicRendering == VK_TRUE &&
                            features13.synchronization2 == VK_TRUE &&
                            GetFeatures12(device).timelineSemaphore == VK_TRUE);
}

[[nodiscard]] auto BuildAdapterInfo(VkPhysicalDevice device, std::uint32_t ordinal)
    -> Result<AdapterInfo> {
    VkPhysicalDeviceProperties2 props2{};
    props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;

    VkPhysicalDeviceIDProperties idProperties{};
    idProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
    props2.pNext = &idProperties;

    vkGetPhysicalDeviceProperties2(device, &props2);
    const VkPhysicalDeviceProperties& props = props2.properties;

    AdapterInfo adapter{};
    adapter.name = props.deviceName;
    adapter.dedicatedMemoryBytes = GetDedicatedMemoryBytes(device);
    adapter.runtimeOrdinal = ordinal;
    adapter.maxTexture2DDimension = props.limits.maxImageDimension2D;
    adapter.maxTexture3DDimension = props.limits.maxImageDimension3D;
    adapter.vendorId = props.vendorID;
    adapter.deviceId = props.deviceID;
    adapter.backend = Backend::Vulkan;
    adapter.type = MapAdapterType(props.deviceType);
    auto requiredFeatures = SupportsRequiredDeviceFeatures(device, props);
    if (requiredFeatures.IsErr()) {
        return Result<AdapterInfo>::Err(
            std::move(requiredFeatures)
                .TakeError()
                .WithContext("probing required Vulkan adapter extensions"));
    }
    adapter.supportsRequiredFeatures = requiredFeatures.Unwrap();

    std::memcpy(adapter.deviceUuid.data(), idProperties.deviceUUID, adapter.deviceUuid.size());
    adapter.hasDeviceUuid = HasAnyNonZeroByte(adapter.deviceUuid);

    if (idProperties.deviceLUIDValid == VK_TRUE) {
        std::memcpy(adapter.adapterLuid.data(), idProperties.deviceLUID,
                    adapter.adapterLuid.size());
        adapter.hasAdapterLuid = HasAnyNonZeroByte(adapter.adapterLuid);
    }

    return Result<AdapterInfo>::Ok(std::move(adapter));
}

[[nodiscard]] auto AdapterIdentityMatches(const AdapterInfo& requested,
                                          const AdapterInfo& candidate) noexcept -> bool {
    if (requested.backend != Backend::Vulkan || candidate.backend != Backend::Vulkan) {
        return false;
    }
    if (requested.hasAdapterLuid) {
        return candidate.hasAdapterLuid && requested.adapterLuid == candidate.adapterLuid;
    }
    if (requested.hasDeviceUuid) {
        return candidate.hasDeviceUuid && requested.deviceUuid == candidate.deviceUuid;
    }
    return requested.vendorId == candidate.vendorId && requested.deviceId == candidate.deviceId &&
           requested.runtimeOrdinal == candidate.runtimeOrdinal;
}

auto EnumeratePhysicalDevices(VkInstance instance) -> Result<std::vector<VkPhysicalDevice>> {
    std::uint32_t deviceCount = 0;
    const VkResult enumResult = vkEnumeratePhysicalDevices(instance, &deviceCount, nullptr);
    if (enumResult != VK_SUCCESS) {
        return Result<std::vector<VkPhysicalDevice>>::Err(
            MakeVkError("vkEnumeratePhysicalDevices", enumResult));
    }

    if (deviceCount == 0) {
        return Result<std::vector<VkPhysicalDevice>>::Err(
            ErrorCode::BackendFailure, "No Vulkan-capable physical devices found",
            duct::ErrorSubsystem::Rendering);
    }

    std::vector<VkPhysicalDevice> devices(deviceCount);
    const VkResult fillResult = vkEnumeratePhysicalDevices(instance, &deviceCount, devices.data());
    if (fillResult != VK_SUCCESS) {
        return Result<std::vector<VkPhysicalDevice>>::Err(
            MakeVkError("vkEnumeratePhysicalDevices", fillResult));
    }
    return Result<std::vector<VkPhysicalDevice>>::Ok(std::move(devices));
}

auto BuildPhysicalDeviceInfo(VkPhysicalDevice device, VkSurfaceKHR surface)
    -> Result<std::optional<PhysicalDeviceInfo>> {
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(device, &props);

    auto requiredFeatures = SupportsRequiredDeviceFeatures(device, props);
    if (requiredFeatures.IsErr()) {
        return Result<std::optional<PhysicalDeviceInfo>>::Err(
            std::move(requiredFeatures)
                .TakeError()
                .WithContext("probing selected Vulkan device extensions"));
    }
    if (!requiredFeatures.Unwrap()) {
        return Result<std::optional<PhysicalDeviceInfo>>::Ok(std::nullopt);
    }

    auto queues = FindQueueFamilies(device, surface);
    if (!queues.has_value()) {
        return Result<std::optional<PhysicalDeviceInfo>>::Ok(std::nullopt);
    }

    PhysicalDeviceInfo info;
    info.device = device;
    info.properties = props;
    vkGetPhysicalDeviceFeatures(device, &info.features);
    info.features12 = GetFeatures12(device);
    info.features13 = GetFeatures13(device);
    info.descriptorIndexingProperties = GetDescriptorIndexingProperties(device);
    info.graphicsQueueFamily = queues->first;
    info.presentQueueFamily = queues->second;
    info.supportsSwapchain = true;
    info.supportsDynamicRendering = (info.features13.dynamicRendering == VK_TRUE);
    info.supportsSynchronization2 = (info.features13.synchronization2 == VK_TRUE);

    info.preferredDepthFormat = SelectDepthFormat(
        [device](Format format) { return detail::ProbeDepthAttachmentSupport(device, format); });
    if (info.preferredDepthFormat == Format::Undefined) {
        DUCT_LOG_WARN(log::Category{"Vulkan"},
                      "Device '%s' supports no preferred depth attachment format; "
                      "color-only rendering remains available",
                      props.deviceName);
    }

    std::uint32_t qfCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &qfCount, nullptr);
    std::vector<VkQueueFamilyProperties> queueFamilies(qfCount);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &qfCount, queueFamilies.data());

    for (std::uint32_t i = 0; i < qfCount; ++i) {
        const auto& qf = queueFamilies[i];
        if (qf.queueCount == 0 || (qf.queueFlags & VK_QUEUE_GRAPHICS_BIT))
            continue;
        if ((qf.queueFlags & VK_QUEUE_COMPUTE_BIT) && !info.computeQueueFamily)
            info.computeQueueFamily = i;
        if ((qf.queueFlags & VK_QUEUE_TRANSFER_BIT) && !(qf.queueFlags & VK_QUEUE_COMPUTE_BIT) &&
            !info.copyQueueFamily)
            info.copyQueueFamily = i;
    }

    return Result<std::optional<PhysicalDeviceInfo>>::Ok(std::move(info));
}

} // namespace

// ── SelectPhysicalDevice ─────────────────────────────────────────

auto EnumeratePhysicalDeviceAdapters(VkInstance instance) -> Result<std::vector<AdapterInfo>> {
    auto devicesResult = EnumeratePhysicalDevices(instance);
    if (devicesResult.IsErr()) {
        return Result<std::vector<AdapterInfo>>::Err(std::move(devicesResult).TakeError());
    }

    const auto& devices = devicesResult.Unwrap();
    std::vector<AdapterInfo> adapters;
    adapters.reserve(devices.size());
    for (std::uint32_t ordinal = 0; ordinal < devices.size(); ++ordinal) {
        auto adapter = BuildAdapterInfo(devices[ordinal], ordinal);
        if (adapter.IsErr()) {
            return Result<std::vector<AdapterInfo>>::Err(std::move(adapter).TakeError());
        }
        adapters.push_back(std::move(adapter).Unwrap());
    }
    return Result<std::vector<AdapterInfo>>::Ok(std::move(adapters));
}

auto PhysicalDeviceSupportsPresentation(VkInstance instance, VkSurfaceKHR surface,
                                        const AdapterInfo& adapter) -> Result<bool> {
    if (adapter.backend != Backend::Vulkan) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "Vulkan presentation query received a non-Vulkan adapter",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto devicesResult = EnumeratePhysicalDevices(instance);
    if (devicesResult.IsErr()) {
        return Result<bool>::Err(std::move(devicesResult).TakeError());
    }

    const auto& devices = devicesResult.Unwrap();
    for (std::uint32_t ordinal = 0; ordinal < devices.size(); ++ordinal) {
        auto candidateResult = BuildAdapterInfo(devices[ordinal], ordinal);
        if (candidateResult.IsErr()) {
            return Result<bool>::Err(std::move(candidateResult).TakeError());
        }
        const AdapterInfo candidate = std::move(candidateResult).Unwrap();
        if (!AdapterIdentityMatches(adapter, candidate)) {
            continue;
        }
        if (!candidate.supportsRequiredFeatures) {
            return Result<bool>::Ok(false);
        }
        return Result<bool>::Ok(FindQueueFamilies(devices[ordinal], surface).has_value());
    }

    return Result<bool>::Err(ErrorCode::InvalidData,
                             "Vulkan presentation query could not find the selected adapter",
                             duct::ErrorSubsystem::Rendering);
}

auto SelectPhysicalDevice(VkInstance instance, VkSurfaceKHR surface, const AdapterInfo& adapter)
    -> Result<PhysicalDeviceInfo> {
    if (adapter.backend != Backend::Vulkan) {
        return Result<PhysicalDeviceInfo>::Err(
            ErrorCode::InvalidData, "Vulkan device creation received a non-Vulkan adapter",
            duct::ErrorSubsystem::Rendering);
    }

    auto devicesResult = EnumeratePhysicalDevices(instance);
    if (devicesResult.IsErr()) {
        return Result<PhysicalDeviceInfo>::Err(std::move(devicesResult).TakeError());
    }

    const auto& devices = devicesResult.Unwrap();
    for (std::uint32_t ordinal = 0; ordinal < devices.size(); ++ordinal) {
        auto candidateResult = BuildAdapterInfo(devices[ordinal], ordinal);
        if (candidateResult.IsErr()) {
            return Result<PhysicalDeviceInfo>::Err(std::move(candidateResult).TakeError());
        }
        const AdapterInfo candidate = std::move(candidateResult).Unwrap();
        if (!AdapterIdentityMatches(adapter, candidate)) {
            continue;
        }

        auto physicalInfoResult = BuildPhysicalDeviceInfo(devices[ordinal], surface);
        if (physicalInfoResult.IsErr()) {
            return Result<PhysicalDeviceInfo>::Err(std::move(physicalInfoResult).TakeError());
        }
        auto physicalInfo = std::move(physicalInfoResult).Unwrap();
        if (!physicalInfo.has_value()) {
            return Result<PhysicalDeviceInfo>::Err(
                ErrorCode::InvalidData,
                "Selected Vulkan adapter lacks required Vulkan 1.3 features (including timeline "
                "semaphores), or cannot present",
                duct::ErrorSubsystem::Rendering);
        }

        const int score = ScorePhysicalDevice(physicalInfo->properties);
        DUCT_LOG_INFO(log::Category{"Vulkan"}, "Selected device: '%s' (score=%d, ordinal=%u)",
                      physicalInfo->properties.deviceName, score, ordinal);
        return Result<PhysicalDeviceInfo>::Ok(*physicalInfo);
    }

    return Result<PhysicalDeviceInfo>::Err(
        ErrorCode::InvalidData, "Selected Vulkan adapter was not found during device creation",
        duct::ErrorSubsystem::Rendering);
}

auto SelectPhysicalDevice(VkInstance instance, VkSurfaceKHR surface) -> Result<PhysicalDeviceInfo> {
    auto adaptersResult = EnumeratePhysicalDeviceAdapters(instance);
    if (adaptersResult.IsErr()) {
        return Result<PhysicalDeviceInfo>::Err(std::move(adaptersResult).TakeError());
    }

    std::vector<AdapterInfo> presentCapableAdapters;
    const auto& adapters = adaptersResult.Unwrap();
    presentCapableAdapters.reserve(adapters.size());
    for (const AdapterInfo& adapter : adapters) {
        if (!adapter.supportsRequiredFeatures) {
            continue;
        }

        auto presentResult = PhysicalDeviceSupportsPresentation(instance, surface, adapter);
        if (presentResult.IsErr()) {
            return Result<PhysicalDeviceInfo>::Err(std::move(presentResult).TakeError());
        }
        if (presentResult.Unwrap()) {
            presentCapableAdapters.push_back(adapter);
        }
    }

    auto selectedAdapter = SelectDefaultAdapter(presentCapableAdapters);
    if (selectedAdapter.IsErr()) {
        return Result<PhysicalDeviceInfo>::Err(
            ErrorCode::BackendFailure,
            "No suitable Vulkan physical device found (Vulkan 1.3 + swapchain required)",
            duct::ErrorSubsystem::Rendering);
    }

    return SelectPhysicalDevice(instance, surface, selectedAdapter.Unwrap());
}

} // namespace duct::rhi::vulkan
