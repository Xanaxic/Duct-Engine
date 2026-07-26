#include "vulkan_multi_window_probe.h"

#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"

#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace duct::multi_window_probe {

namespace {

constexpr char kValidationLayer[] = "VK_LAYER_KHRONOS_validation";
constexpr std::uint32_t kMaximumTargets = 4;
constexpr std::uint32_t kEnumerationAttemptLimit = 8;
constexpr std::uint64_t kFenceTimeoutNanoseconds = 10'000'000'000ULL;

struct ValidationMessage final {
    VkDebugUtilsMessageSeverityFlagBitsEXT severity =
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT;
    VkDebugUtilsMessageTypeFlagsEXT type = 0;
    std::int32_t idNumber = 0;
    std::string idName;
    std::string message;
};

struct ValidationSink final {
    mutable std::mutex mutex;
    std::vector<ValidationMessage> messages;
};

struct VulkanEnvironment final {
    std::string deviceName;
    std::string driverName;
    std::string driverInfo;
    std::vector<std::string> instanceExtensions;
    std::vector<std::string> deviceExtensions;
    std::vector<std::string> layers;
    std::uint32_t vendorId = 0;
    std::uint32_t deviceId = 0;
    std::uint32_t driverVersion = 0;
    std::uint32_t driverId = 0;
    std::uint32_t loaderVersion = 0;
    std::uint32_t deviceApiVersion = 0;
    std::uint32_t queueFamily = 0;
    VkPhysicalDeviceType deviceType = VK_PHYSICAL_DEVICE_TYPE_OTHER;
    VkFormat sharedFormat = VK_FORMAT_UNDEFINED;
    VkColorSpaceKHR sharedColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    bool validationEnabled = false;
    bool presentFenceEnabled = false;
};

struct PhysicalDeviceCandidate final {
    VkPhysicalDevice device = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties properties{};
    std::uint32_t queueFamily = 0;
    std::vector<VkExtensionProperties> extensions;
    std::int32_t score = 0;
};

[[nodiscard]] auto VulkanResultName(VkResult result) noexcept -> const char* {
    switch (result) {
    case VK_SUCCESS:
        return "VK_SUCCESS";
    case VK_NOT_READY:
        return "VK_NOT_READY";
    case VK_TIMEOUT:
        return "VK_TIMEOUT";
    case VK_EVENT_SET:
        return "VK_EVENT_SET";
    case VK_EVENT_RESET:
        return "VK_EVENT_RESET";
    case VK_INCOMPLETE:
        return "VK_INCOMPLETE";
    case VK_SUBOPTIMAL_KHR:
        return "VK_SUBOPTIMAL_KHR";
    case VK_ERROR_OUT_OF_HOST_MEMORY:
        return "VK_ERROR_OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY:
        return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_INITIALIZATION_FAILED:
        return "VK_ERROR_INITIALIZATION_FAILED";
    case VK_ERROR_DEVICE_LOST:
        return "VK_ERROR_DEVICE_LOST";
    case VK_ERROR_LAYER_NOT_PRESENT:
        return "VK_ERROR_LAYER_NOT_PRESENT";
    case VK_ERROR_EXTENSION_NOT_PRESENT:
        return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_FEATURE_NOT_PRESENT:
        return "VK_ERROR_FEATURE_NOT_PRESENT";
    case VK_ERROR_INCOMPATIBLE_DRIVER:
        return "VK_ERROR_INCOMPATIBLE_DRIVER";
    case VK_ERROR_SURFACE_LOST_KHR:
        return "VK_ERROR_SURFACE_LOST_KHR";
    case VK_ERROR_NATIVE_WINDOW_IN_USE_KHR:
        return "VK_ERROR_NATIVE_WINDOW_IN_USE_KHR";
    case VK_ERROR_OUT_OF_DATE_KHR:
        return "VK_ERROR_OUT_OF_DATE_KHR";
    case VK_ERROR_VALIDATION_FAILED_EXT:
        return "VK_ERROR_VALIDATION_FAILED_EXT";
    default:
        return "VK_RESULT_UNKNOWN";
    }
}

[[nodiscard]] auto MakeVulkanError(const char* operation, VkResult result,
                                   ErrorCode fallback = ErrorCode::BackendFailure) -> Error {
    ErrorCode code = fallback;
    switch (result) {
    case VK_ERROR_OUT_OF_HOST_MEMORY:
        code = ErrorCode::OutOfMemory;
        break;
    case VK_ERROR_OUT_OF_DEVICE_MEMORY:
        code = ErrorCode::OutOfGPUMemory;
        break;
    case VK_ERROR_DEVICE_LOST:
        code = ErrorCode::DeviceLost;
        break;
    case VK_ERROR_OUT_OF_DATE_KHR:
        code = ErrorCode::SwapchainOutOfDate;
        break;
    default:
        break;
    }
    return Error(code,
                 std::string(operation) + " failed: " + VulkanResultName(result) + " (" +
                     std::to_string(static_cast<std::int32_t>(result)) + ")",
                 ErrorSubsystem::Rendering,
                 NativeErrorCode{.domain = NativeErrorDomain::Vulkan,
                                 .value = static_cast<std::int64_t>(result)});
}

[[nodiscard]] auto MakeSdlError(const char* operation) -> Error {
    return Error(ErrorCode::PlatformFailure, std::string(operation) + " failed: " + SDL_GetError(),
                 ErrorSubsystem::Platform);
}

[[nodiscard]] auto VersionText(std::uint32_t version) -> std::string {
    return std::to_string(VK_API_VERSION_MAJOR(version)) + "." +
           std::to_string(VK_API_VERSION_MINOR(version)) + "." +
           std::to_string(VK_API_VERSION_PATCH(version));
}

[[nodiscard]] auto DeviceTypeName(VkPhysicalDeviceType type) noexcept -> const char* {
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
        return "discrete";
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
        return "integrated";
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
        return "virtual";
    case VK_PHYSICAL_DEVICE_TYPE_CPU:
        return "cpu";
    case VK_PHYSICAL_DEVICE_TYPE_OTHER:
    default:
        return "other";
    }
}

[[nodiscard]] auto FormatName(VkFormat format) noexcept -> const char* {
    switch (format) {
    case VK_FORMAT_B8G8R8A8_UNORM:
        return "VK_FORMAT_B8G8R8A8_UNORM";
    case VK_FORMAT_R8G8B8A8_UNORM:
        return "VK_FORMAT_R8G8B8A8_UNORM";
    case VK_FORMAT_B8G8R8A8_SRGB:
        return "VK_FORMAT_B8G8R8A8_SRGB";
    case VK_FORMAT_R8G8B8A8_SRGB:
        return "VK_FORMAT_R8G8B8A8_SRGB";
    default:
        return "VK_FORMAT_OTHER";
    }
}

[[nodiscard]] auto PresentModeName(VkPresentModeKHR mode) noexcept -> const char* {
    switch (mode) {
    case VK_PRESENT_MODE_IMMEDIATE_KHR:
        return "immediate";
    case VK_PRESENT_MODE_MAILBOX_KHR:
        return "mailbox";
    case VK_PRESENT_MODE_FIFO_KHR:
        return "fifo";
    case VK_PRESENT_MODE_FIFO_RELAXED_KHR:
        return "fifo-relaxed";
    default:
        return "unknown";
    }
}

[[nodiscard]] auto SeverityName(VkDebugUtilsMessageSeverityFlagBitsEXT severity) noexcept -> const
    char* {
    if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0) {
        return "error";
    }
    if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) != 0) {
        return "warning";
    }
    if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT) != 0) {
        return "info";
    }
    return "verbose";
}

auto VKAPI_CALL ValidationCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                   VkDebugUtilsMessageTypeFlagsEXT type,
                                   const VkDebugUtilsMessengerCallbackDataEXT* callbackData,
                                   void* userData) noexcept -> VkBool32 {
    auto* sink = static_cast<ValidationSink*>(userData);
    if (sink == nullptr || callbackData == nullptr) {
        return VK_FALSE;
    }
    try {
        ValidationMessage message;
        message.severity = severity;
        message.type = type;
        message.idNumber = callbackData->messageIdNumber;
        message.idName =
            callbackData->pMessageIdName != nullptr ? callbackData->pMessageIdName : "";
        message.message = callbackData->pMessage != nullptr ? callbackData->pMessage : "";
        std::scoped_lock lock(sink->mutex);
        sink->messages.push_back(std::move(message));
    } catch (...) {
        // Vulkan callbacks cannot allow exceptions to cross the driver boundary.
    }
    return VK_FALSE;
}

[[nodiscard]] auto DebugMessengerInfo(ValidationSink& sink) -> VkDebugUtilsMessengerCreateInfoEXT {
    VkDebugUtilsMessengerCreateInfoEXT info{};
    info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    info.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
                           VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                           VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT;
    info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    info.pfnUserCallback = ValidationCallback;
    info.pUserData = &sink;
    return info;
}

template <typename Properties>
[[nodiscard]] auto HasNamedProperty(std::span<const Properties> properties,
                                    const char* name) noexcept -> bool {
    return std::any_of(properties.begin(), properties.end(), [&](const Properties& property) {
        if constexpr (std::is_same_v<Properties, VkExtensionProperties>) {
            return std::strcmp(property.extensionName, name) == 0;
        } else {
            return std::strcmp(property.layerName, name) == 0;
        }
    });
}

template <typename Item, typename Query>
[[nodiscard]] auto EnumerateVulkanVector(const char* operation, Query&& query)
    -> Result<std::vector<Item>> {
    for (std::uint32_t attempt = 0; attempt < kEnumerationAttemptLimit; ++attempt) {
        std::uint32_t count = 0;
        VkResult result = query(&count, nullptr);
        if (result != VK_SUCCESS) {
            return Result<std::vector<Item>>::Err(MakeVulkanError(operation, result));
        }
        if (count == 0) {
            return Result<std::vector<Item>>::Ok({});
        }

        std::vector<Item> items(count);
        result = query(&count, items.data());
        if (result == VK_SUCCESS) {
            items.resize(count);
            return Result<std::vector<Item>>::Ok(std::move(items));
        }
        if (result != VK_INCOMPLETE) {
            return Result<std::vector<Item>>::Err(MakeVulkanError(operation, result));
        }
    }
    return Result<std::vector<Item>>::Err(
        Error(ErrorCode::BackendFailure,
              std::string(operation) + " did not stabilize after " +
                  std::to_string(kEnumerationAttemptLimit) + " attempts",
              ErrorSubsystem::Rendering));
}

[[nodiscard]] auto EnumerateInstanceExtensions() -> Result<std::vector<VkExtensionProperties>> {
    return EnumerateVulkanVector<VkExtensionProperties>(
        "vkEnumerateInstanceExtensionProperties",
        [](std::uint32_t* count, VkExtensionProperties* properties) {
            return vkEnumerateInstanceExtensionProperties(nullptr, count, properties);
        });
}

[[nodiscard]] auto EnumerateInstanceLayers() -> Result<std::vector<VkLayerProperties>> {
    return EnumerateVulkanVector<VkLayerProperties>(
        "vkEnumerateInstanceLayerProperties",
        [](std::uint32_t* count, VkLayerProperties* properties) {
            return vkEnumerateInstanceLayerProperties(count, properties);
        });
}

[[nodiscard]] auto EnumerateDeviceExtensions(VkPhysicalDevice device)
    -> Result<std::vector<VkExtensionProperties>> {
    return EnumerateVulkanVector<VkExtensionProperties>(
        "vkEnumerateDeviceExtensionProperties",
        [device](std::uint32_t* count, VkExtensionProperties* properties) {
            return vkEnumerateDeviceExtensionProperties(device, nullptr, count, properties);
        });
}

[[nodiscard]] auto EnumeratePhysicalDevices(VkInstance instance)
    -> Result<std::vector<VkPhysicalDevice>> {
    auto devices = EnumerateVulkanVector<VkPhysicalDevice>(
        "vkEnumeratePhysicalDevices", [instance](std::uint32_t* count, VkPhysicalDevice* values) {
            return vkEnumeratePhysicalDevices(instance, count, values);
        });
    if (devices.IsErr()) {
        return devices;
    }
    if (devices.Unwrap().empty()) {
        return Result<std::vector<VkPhysicalDevice>>::Err(
            Error(ErrorCode::BackendFailure, "Vulkan exposed no physical devices",
                  ErrorSubsystem::Rendering));
    }
    return devices;
}

[[nodiscard]] auto QuerySurfaceFormats(VkPhysicalDevice device, VkSurfaceKHR surface)
    -> Result<std::vector<VkSurfaceFormatKHR>> {
    auto formats = EnumerateVulkanVector<VkSurfaceFormatKHR>(
        "vkGetPhysicalDeviceSurfaceFormatsKHR",
        [device, surface](std::uint32_t* count, VkSurfaceFormatKHR* values) {
            return vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface, count, values);
        });
    if (formats.IsErr()) {
        return formats;
    }
    if (formats.Unwrap().empty()) {
        return Result<std::vector<VkSurfaceFormatKHR>>::Err(
            Error(ErrorCode::SwapchainCreationFailed, "Vulkan surface has no formats",
                  ErrorSubsystem::Rendering));
    }
    return formats;
}

[[nodiscard]] auto QueryPresentModes(VkPhysicalDevice device, VkSurfaceKHR surface)
    -> Result<std::vector<VkPresentModeKHR>> {
    auto modes = EnumerateVulkanVector<VkPresentModeKHR>(
        "vkGetPhysicalDeviceSurfacePresentModesKHR",
        [device, surface](std::uint32_t* count, VkPresentModeKHR* values) {
            return vkGetPhysicalDeviceSurfacePresentModesKHR(device, surface, count, values);
        });
    if (modes.IsErr()) {
        return modes;
    }
    if (modes.Unwrap().empty()) {
        return Result<std::vector<VkPresentModeKHR>>::Err(
            Error(ErrorCode::SwapchainCreationFailed, "Vulkan surface has no present modes",
                  ErrorSubsystem::Rendering));
    }
    return modes;
}

[[nodiscard]] auto ScoreDevice(VkPhysicalDeviceType type) noexcept -> std::int32_t {
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
        return 400;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
        return 300;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
        return 200;
    case VK_PHYSICAL_DEVICE_TYPE_CPU:
        return 100;
    default:
        return 0;
    }
}

[[nodiscard]] auto SelectPhysicalDevice(VkInstance instance, std::span<const VkSurfaceKHR> surfaces)
    -> Result<PhysicalDeviceCandidate> {
    auto devices = EnumeratePhysicalDevices(instance);
    if (devices.IsErr()) {
        return Result<PhysicalDeviceCandidate>::Err(std::move(devices).TakeError());
    }
    std::optional<PhysicalDeviceCandidate> selected;
    for (VkPhysicalDevice device : devices.Unwrap()) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(device, &properties);
        if (properties.apiVersion < VK_API_VERSION_1_3) {
            continue;
        }
        auto extensions = EnumerateDeviceExtensions(device);
        if (extensions.IsErr()) {
            return Result<PhysicalDeviceCandidate>::Err(std::move(extensions).TakeError());
        }
        if (!HasNamedProperty<VkExtensionProperties>(extensions.Unwrap(),
                                                     VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
            continue;
        }

        std::uint32_t queueCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(device, &queueCount, nullptr);
        std::vector<VkQueueFamilyProperties> queues(queueCount);
        vkGetPhysicalDeviceQueueFamilyProperties(device, &queueCount, queues.data());
        std::optional<std::uint32_t> commonQueue;
        for (std::uint32_t queueIndex = 0; queueIndex < queueCount; ++queueIndex) {
            if (queues[queueIndex].queueCount == 0 ||
                (queues[queueIndex].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0) {
                continue;
            }
            bool supportsEverySurface = true;
            for (VkSurfaceKHR surface : surfaces) {
                VkBool32 supported = VK_FALSE;
                const VkResult supportResult =
                    vkGetPhysicalDeviceSurfaceSupportKHR(device, queueIndex, surface, &supported);
                if (supportResult != VK_SUCCESS) {
                    return Result<PhysicalDeviceCandidate>::Err(
                        MakeVulkanError("vkGetPhysicalDeviceSurfaceSupportKHR", supportResult));
                }
                supportsEverySurface = supportsEverySurface && supported == VK_TRUE;
            }
            if (supportsEverySurface) {
                commonQueue = queueIndex;
                break;
            }
        }
        if (!commonQueue.has_value()) {
            continue;
        }

        bool validSurfaces = true;
        for (VkSurfaceKHR surface : surfaces) {
            auto formats = QuerySurfaceFormats(device, surface);
            auto modes = QueryPresentModes(device, surface);
            if (formats.IsErr() || modes.IsErr()) {
                validSurfaces = false;
                break;
            }
        }
        if (!validSurfaces) {
            continue;
        }
        PhysicalDeviceCandidate candidate{
            .device = device,
            .properties = properties,
            .queueFamily = *commonQueue,
            .extensions = std::move(extensions).Unwrap(),
            .score = ScoreDevice(properties.deviceType),
        };
        if (!selected.has_value() || candidate.score > selected->score) {
            selected = std::move(candidate);
        }
    }
    if (!selected.has_value()) {
        return Result<PhysicalDeviceCandidate>::Err(
            ErrorCode::BackendFailure,
            "no Vulkan 1.3 device exposes one graphics queue that presents to every window",
            ErrorSubsystem::Rendering);
    }
    return Result<PhysicalDeviceCandidate>::Ok(std::move(*selected));
}

[[nodiscard]] auto ChooseSurfaceFormat(std::span<const VkSurfaceFormatKHR> formats)
    -> VkSurfaceFormatKHR {
    constexpr std::array preferred = {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM,
                                      VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB};
    for (VkFormat format : preferred) {
        const auto found = std::find_if(formats.begin(), formats.end(), [&](const auto& candidate) {
            return candidate.format == format &&
                   candidate.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        });
        if (found != formats.end()) {
            return *found;
        }
    }
    return formats.front();
}

[[nodiscard]] auto ChooseCompositeAlpha(VkCompositeAlphaFlagsKHR supported) noexcept
    -> VkCompositeAlphaFlagBitsKHR {
    constexpr std::array choices = {
        VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR};
    for (VkCompositeAlphaFlagBitsKHR choice : choices) {
        if ((supported & choice) != 0) {
            return choice;
        }
    }
    return VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
}

[[nodiscard]] auto ChooseExtent(const VkSurfaceCapabilitiesKHR& capabilities,
                                PixelExtent requested) noexcept -> VkExtent2D {
    if (capabilities.currentExtent.width != std::numeric_limits<std::uint32_t>::max()) {
        return capabilities.currentExtent;
    }
    return VkExtent2D{
        .width = std::clamp(requested.width, capabilities.minImageExtent.width,
                            capabilities.maxImageExtent.width),
        .height = std::clamp(requested.height, capabilities.minImageExtent.height,
                             capabilities.maxImageExtent.height),
    };
}

[[nodiscard]] auto Join(std::span<const std::string> values) -> std::string {
    std::string joined;
    for (std::size_t index = 0; index < values.size(); ++index) {
        if (index != 0) {
            joined += ';';
        }
        joined += values[index];
    }
    return joined;
}

class VulkanMultiWindowProbe final : public ProbePresentationBackend {
  public:
    [[nodiscard]] static auto Create(std::span<ProbeWindow> windows, bool enableValidation)
        -> Result<std::unique_ptr<ProbePresentationBackend>>;

    ~VulkanMultiWindowProbe() override;

    [[nodiscard]] auto PresentFrame(std::uint64_t frameIndex, std::span<const bool> eligibleTargets,
                                    bool injectLastFollowerUnavailable)
        -> Result<BatchFrameObservation> override;
    [[nodiscard]] auto ResizeTarget(std::uint32_t targetIndex, PixelExtent extent)
        -> Result<RetirementObservation> override;
    [[nodiscard]] auto ReleaseTarget(std::uint32_t targetIndex)
        -> Result<RetirementObservation> override;
    [[nodiscard]] auto AddTarget(std::uint32_t targetIndex, ProbeWindow& window)
        -> Result<void> override;
    [[nodiscard]] auto RecordRetirementCapabilityEvidence(ProbeEvidence& evidence)
        -> Result<void> override;
    [[nodiscard]] auto FinalizeForValidation() -> Result<void> override;
    [[nodiscard]] auto RecordEnvironment(ProbeEvidence& evidence) const -> Result<void> override;
    [[nodiscard]] auto WriteDebugArtifacts(ProbeEvidence& evidence) const -> Result<void> override;
    [[nodiscard]] auto CapabilityDecision() const -> std::string override;
    [[nodiscard]] auto ValidationIssueCount() const noexcept -> std::uint32_t override;

  private:
    struct Target final {
        SDL_Window* window = nullptr;
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        VkSwapchainKHR swapchain = VK_NULL_HANDLE;
        VkFormat format = VK_FORMAT_UNDEFINED;
        VkColorSpaceKHR colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
        VkExtent2D extent{};
        std::vector<VkImage> images;
        std::vector<VkImageView> imageViews;
        std::vector<VkFramebuffer> framebuffers;
        std::vector<VkSemaphore> presentWaitSemaphores;
        VkSemaphore imageAvailable = VK_NULL_HANDLE;
#if defined(VK_EXT_swapchain_maintenance1)
        VkFence presentFence = VK_NULL_HANDLE;
#endif
        bool presentFenceSignaled = false;
        bool hasPresented = false;
    };

    VulkanMultiWindowProbe() = default;

    [[nodiscard]] auto InitializeInstance(bool enableValidation) -> Result<void>;
    [[nodiscard]] auto InitializeDevice(std::span<const VkSurfaceKHR> initialSurfaces)
        -> Result<void>;
    [[nodiscard]] auto InitializeGlobalResources() -> Result<void>;
    [[nodiscard]] auto CreateSurface(std::uint32_t targetIndex, ProbeWindow& window)
        -> Result<void>;
    [[nodiscard]] auto CreateSwapchainResources(std::uint32_t targetIndex, PixelExtent requested)
        -> Result<void>;
    [[nodiscard]] auto CreateRenderPass(VkFormat format) -> Result<void>;
    [[nodiscard]] auto WaitForGpu() -> Result<std::chrono::nanoseconds>;
    [[nodiscard]] auto WaitForWsi(Target& target) -> Result<std::chrono::nanoseconds>;
    void DestroySwapchainResources(Target& target) noexcept;
    void DestroyTarget(std::uint32_t targetIndex) noexcept;

    ValidationSink validationSink_;
    VkInstance instance_ = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT debugMessenger_ = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    std::uint32_t queueFamily_ = 0;
    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    VkCommandBuffer commandBuffer_ = VK_NULL_HANDLE;
    VkFence frameFence_ = VK_NULL_HANDLE;
    std::array<std::optional<Target>, kMaximumTargets> targets_;
    VulkanEnvironment environment_;
    bool validationEnabled_ = false;
    bool surfaceMaintenanceEnabled_ = false;
    bool presentFenceEnabled_ = false;
};

auto VulkanMultiWindowProbe::InitializeInstance(bool enableValidation) -> Result<void> {
    validationEnabled_ = enableValidation;
    std::uint32_t loaderVersion = VK_API_VERSION_1_0;
    auto enumerateVersion = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
        vkGetInstanceProcAddr(VK_NULL_HANDLE, "vkEnumerateInstanceVersion"));
    if (enumerateVersion != nullptr) {
        const VkResult versionResult = enumerateVersion(&loaderVersion);
        if (versionResult != VK_SUCCESS) {
            return Result<void>::Err(MakeVulkanError("vkEnumerateInstanceVersion", versionResult));
        }
    }
    if (loaderVersion < VK_API_VERSION_1_3) {
        return Result<void>::Err(ErrorCode::BackendFailure,
                                 "multi-window probe requires a Vulkan 1.3 loader",
                                 ErrorSubsystem::Rendering);
    }

    std::uint32_t sdlExtensionCount = 0;
    const char* const* sdlExtensions = SDL_Vulkan_GetInstanceExtensions(&sdlExtensionCount);
    if (sdlExtensions == nullptr || sdlExtensionCount == 0) {
        return Result<void>::Err(MakeSdlError("SDL_Vulkan_GetInstanceExtensions"));
    }
    auto availableExtensions = EnumerateInstanceExtensions();
    if (availableExtensions.IsErr()) {
        return Result<void>::Err(std::move(availableExtensions).TakeError());
    }
    std::vector<const char*> extensions(sdlExtensions, sdlExtensions + sdlExtensionCount);
    for (const char* extension : extensions) {
        if (!HasNamedProperty<VkExtensionProperties>(availableExtensions.Unwrap(), extension)) {
            return Result<void>::Err(
                ErrorCode::BackendFailure,
                std::string("required Vulkan instance extension is unavailable: ") + extension,
                ErrorSubsystem::Rendering);
        }
    }
#if defined(VK_EXT_surface_maintenance1)
    const bool hasSurfaceMaintenance = HasNamedProperty<VkExtensionProperties>(
        availableExtensions.Unwrap(), VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
    const bool hasSurfaceCapabilities2 = HasNamedProperty<VkExtensionProperties>(
        availableExtensions.Unwrap(), VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
    surfaceMaintenanceEnabled_ = hasSurfaceMaintenance && hasSurfaceCapabilities2;
    if (surfaceMaintenanceEnabled_) {
        const auto addIfMissing = [&](const char* name) {
            const bool found =
                std::any_of(extensions.begin(), extensions.end(),
                            [&](const char* value) { return std::strcmp(value, name) == 0; });
            if (!found) {
                extensions.push_back(name);
            }
        };
        addIfMissing(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
        addIfMissing(VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
    }
#endif
    std::vector<const char*> layers;
    if (enableValidation) {
        auto availableLayers = EnumerateInstanceLayers();
        if (availableLayers.IsErr()) {
            return Result<void>::Err(std::move(availableLayers).TakeError());
        }
        if (!HasNamedProperty<VkLayerProperties>(availableLayers.Unwrap(), kValidationLayer) ||
            !HasNamedProperty<VkExtensionProperties>(availableExtensions.Unwrap(),
                                                     VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
            return Result<void>::Err(
                ErrorCode::BackendFailure,
                "Vulkan validation requested but Khronos validation/debug utils are unavailable",
                ErrorSubsystem::Rendering);
        }
        layers.push_back(kValidationLayer);
        const bool hasDebugUtils =
            std::any_of(extensions.begin(), extensions.end(), [](const char* value) {
                return std::strcmp(value, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0;
            });
        if (!hasDebugUtils) {
            extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        }
    }

    VkApplicationInfo applicationInfo{};
    applicationInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    applicationInfo.pApplicationName = "Duct M1-0 Multi-Window Probe";
    applicationInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    applicationInfo.pEngineName = "Duct Engine";
    applicationInfo.engineVersion = VK_MAKE_VERSION(1, 0, 0);
    applicationInfo.apiVersion = VK_API_VERSION_1_3;

    VkDebugUtilsMessengerCreateInfoEXT debugInfo = DebugMessengerInfo(validationSink_);
    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pNext = enableValidation ? &debugInfo : nullptr;
    createInfo.pApplicationInfo = &applicationInfo;
    createInfo.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    createInfo.ppEnabledExtensionNames = extensions.data();
    createInfo.enabledLayerCount = static_cast<std::uint32_t>(layers.size());
    createInfo.ppEnabledLayerNames = layers.data();
    const VkResult createResult = vkCreateInstance(&createInfo, nullptr, &instance_);
    if (createResult != VK_SUCCESS) {
        return Result<void>::Err(MakeVulkanError("vkCreateInstance", createResult));
    }
    if (enableValidation) {
        auto createMessenger = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance_, "vkCreateDebugUtilsMessengerEXT"));
        if (createMessenger == nullptr) {
            return Result<void>::Err(ErrorCode::BackendFailure,
                                     "vkCreateDebugUtilsMessengerEXT is unavailable",
                                     ErrorSubsystem::Rendering);
        }
        const VkResult messengerResult =
            createMessenger(instance_, &debugInfo, nullptr, &debugMessenger_);
        if (messengerResult != VK_SUCCESS) {
            return Result<void>::Err(
                MakeVulkanError("vkCreateDebugUtilsMessengerEXT", messengerResult));
        }
    }
    environment_.loaderVersion = loaderVersion;
    environment_.validationEnabled = enableValidation;
    for (const char* extension : extensions) {
        environment_.instanceExtensions.emplace_back(extension);
    }
    for (const char* layer : layers) {
        environment_.layers.emplace_back(layer);
    }
    return Result<void>::Ok();
}

auto VulkanMultiWindowProbe::CreateSurface(std::uint32_t targetIndex, ProbeWindow& window)
    -> Result<void> {
    if (targetIndex >= targets_.size() || targets_[targetIndex].has_value()) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "Vulkan target slot is invalid or already occupied",
                                 ErrorSubsystem::Rendering);
    }
    targets_[targetIndex].emplace();
    Target& target = *targets_[targetIndex];
    target.window = window.SdlWindow();
    if (target.window == nullptr ||
        !SDL_Vulkan_CreateSurface(target.window, instance_, nullptr, &target.surface)) {
        targets_[targetIndex].reset();
        return Result<void>::Err(MakeSdlError("SDL_Vulkan_CreateSurface"));
    }
    return Result<void>::Ok();
}

auto VulkanMultiWindowProbe::InitializeDevice(std::span<const VkSurfaceKHR> initialSurfaces)
    -> Result<void> {
    auto candidateResult = SelectPhysicalDevice(instance_, initialSurfaces);
    if (candidateResult.IsErr()) {
        return Result<void>::Err(std::move(candidateResult).TakeError());
    }
    PhysicalDeviceCandidate candidate = std::move(candidateResult).Unwrap();
    physicalDevice_ = candidate.device;
    queueFamily_ = candidate.queueFamily;

    std::vector<const char*> deviceExtensions = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
#if defined(VK_EXT_swapchain_maintenance1)
    const bool hasPresentFenceExtension = HasNamedProperty<VkExtensionProperties>(
        candidate.extensions, VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);
    VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT supportedMaintenance{};
    supportedMaintenance.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT;
    VkPhysicalDeviceFeatures2 supportedFeatures{};
    supportedFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    supportedFeatures.pNext = hasPresentFenceExtension ? &supportedMaintenance : nullptr;
    vkGetPhysicalDeviceFeatures2(physicalDevice_, &supportedFeatures);
    presentFenceEnabled_ = surfaceMaintenanceEnabled_ && hasPresentFenceExtension &&
                           supportedMaintenance.swapchainMaintenance1 == VK_TRUE;
    VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT enabledMaintenance{};
    enabledMaintenance.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT;
    enabledMaintenance.swapchainMaintenance1 = presentFenceEnabled_ ? VK_TRUE : VK_FALSE;
    if (presentFenceEnabled_) {
        deviceExtensions.push_back(VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);
    }
#else
    presentFenceEnabled_ = false;
#endif

    const float priority = 1.0F;
    VkDeviceQueueCreateInfo queueInfo{};
    queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queueInfo.queueFamilyIndex = queueFamily_;
    queueInfo.queueCount = 1;
    queueInfo.pQueuePriorities = &priority;
    VkDeviceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
#if defined(VK_EXT_swapchain_maintenance1)
    createInfo.pNext = presentFenceEnabled_ ? &enabledMaintenance : nullptr;
#endif
    createInfo.queueCreateInfoCount = 1;
    createInfo.pQueueCreateInfos = &queueInfo;
    createInfo.enabledExtensionCount = static_cast<std::uint32_t>(deviceExtensions.size());
    createInfo.ppEnabledExtensionNames = deviceExtensions.data();
    const VkResult result = vkCreateDevice(physicalDevice_, &createInfo, nullptr, &device_);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVulkanError("vkCreateDevice", result));
    }
    vkGetDeviceQueue(device_, queueFamily_, 0, &queue_);

    environment_.deviceName = candidate.properties.deviceName;
    environment_.vendorId = candidate.properties.vendorID;
    environment_.deviceId = candidate.properties.deviceID;
    environment_.driverVersion = candidate.properties.driverVersion;
    environment_.deviceApiVersion = candidate.properties.apiVersion;
    environment_.deviceType = candidate.properties.deviceType;
    environment_.queueFamily = queueFamily_;
    environment_.presentFenceEnabled = presentFenceEnabled_;
    for (const char* extension : deviceExtensions) {
        environment_.deviceExtensions.emplace_back(extension);
    }
    VkPhysicalDeviceDriverProperties driverProperties{};
    driverProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
    VkPhysicalDeviceProperties2 properties{};
    properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    properties.pNext = &driverProperties;
    vkGetPhysicalDeviceProperties2(physicalDevice_, &properties);
    environment_.driverName = driverProperties.driverName;
    environment_.driverInfo = driverProperties.driverInfo;
    environment_.driverId = static_cast<std::uint32_t>(driverProperties.driverID);
    return Result<void>::Ok();
}

auto VulkanMultiWindowProbe::InitializeGlobalResources() -> Result<void> {
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = queueFamily_;
    VkResult result = vkCreateCommandPool(device_, &poolInfo, nullptr, &commandPool_);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVulkanError("vkCreateCommandPool", result));
    }
    VkCommandBufferAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocation.commandPool = commandPool_;
    allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocation.commandBufferCount = 1;
    result = vkAllocateCommandBuffers(device_, &allocation, &commandBuffer_);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVulkanError("vkAllocateCommandBuffers", result));
    }
    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    result = vkCreateFence(device_, &fenceInfo, nullptr, &frameFence_);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVulkanError("vkCreateFence(frame)", result));
    }
    return Result<void>::Ok();
}

auto VulkanMultiWindowProbe::CreateRenderPass(VkFormat format) -> Result<void> {
    VkAttachmentDescription attachment{};
    attachment.format = format;
    attachment.samples = VK_SAMPLE_COUNT_1_BIT;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    attachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    VkAttachmentReference colorReference{};
    colorReference.attachment = 0;
    colorReference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &colorReference;
    VkSubpassDependency dependency{};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass = 0;
    dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkRenderPassCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    info.attachmentCount = 1;
    info.pAttachments = &attachment;
    info.subpassCount = 1;
    info.pSubpasses = &subpass;
    info.dependencyCount = 1;
    info.pDependencies = &dependency;
    const VkResult result = vkCreateRenderPass(device_, &info, nullptr, &renderPass_);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVulkanError("vkCreateRenderPass", result));
    }
    return Result<void>::Ok();
}

auto VulkanMultiWindowProbe::CreateSwapchainResources(std::uint32_t targetIndex,
                                                      PixelExtent requested) -> Result<void> {
    if (targetIndex >= targets_.size() || !targets_[targetIndex].has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Vulkan target surface is not live",
                                 ErrorSubsystem::Rendering);
    }
    Target& target = *targets_[targetIndex];
    VkBool32 supportsPresent = VK_FALSE;
    VkResult result = vkGetPhysicalDeviceSurfaceSupportKHR(physicalDevice_, queueFamily_,
                                                           target.surface, &supportsPresent);
    if (result != VK_SUCCESS || supportsPresent != VK_TRUE) {
        return Result<void>::Err(
            result != VK_SUCCESS ? MakeVulkanError("vkGetPhysicalDeviceSurfaceSupportKHR", result)
                                 : Error(ErrorCode::BackendFailure,
                                         "selected Vulkan queue cannot present to recreated target",
                                         ErrorSubsystem::Rendering));
    }
    VkSurfaceCapabilitiesKHR capabilities{};
    result =
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice_, target.surface, &capabilities);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(
            MakeVulkanError("vkGetPhysicalDeviceSurfaceCapabilitiesKHR", result));
    }
    if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) == 0) {
        return Result<void>::Err(ErrorCode::SwapchainCreationFailed,
                                 "Vulkan surface does not support color attachments",
                                 ErrorSubsystem::Rendering);
    }
    auto formats = QuerySurfaceFormats(physicalDevice_, target.surface);
    if (formats.IsErr()) {
        return Result<void>::Err(std::move(formats).TakeError());
    }
    VkSurfaceFormatKHR selectedFormat = ChooseSurfaceFormat(formats.Unwrap());
    if (environment_.sharedFormat != VK_FORMAT_UNDEFINED) {
        const auto compatible =
            std::find_if(formats.Unwrap().begin(), formats.Unwrap().end(), [&](const auto& format) {
                return format.format == environment_.sharedFormat &&
                       format.colorSpace == environment_.sharedColorSpace;
            });
        if (compatible == formats.Unwrap().end()) {
            return Result<void>::Err(
                ErrorCode::SwapchainCreationFailed,
                "Vulkan target cannot use the batch render-pass surface format",
                ErrorSubsystem::Rendering);
        }
        selectedFormat = *compatible;
    }
    auto modes = QueryPresentModes(physicalDevice_, target.surface);
    if (modes.IsErr()) {
        return Result<void>::Err(std::move(modes).TakeError());
    }
    const auto fifo =
        std::find(modes.Unwrap().begin(), modes.Unwrap().end(), VK_PRESENT_MODE_FIFO_KHR);
    if (fifo == modes.Unwrap().end()) {
        return Result<void>::Err(ErrorCode::SwapchainCreationFailed,
                                 "Vulkan target does not expose required FIFO present mode",
                                 ErrorSubsystem::Rendering);
    }
    target.format = selectedFormat.format;
    target.colorSpace = selectedFormat.colorSpace;
    target.presentMode = *fifo;
    target.extent = ChooseExtent(capabilities, requested);
    if (target.extent.width == 0 || target.extent.height == 0) {
        return Result<void>::Err(ErrorCode::SwapchainCreationFailed,
                                 "Vulkan target resolved to zero extent",
                                 ErrorSubsystem::Rendering);
    }
    if (environment_.sharedFormat == VK_FORMAT_UNDEFINED) {
        environment_.sharedFormat = target.format;
        environment_.sharedColorSpace = target.colorSpace;
        environment_.presentMode = target.presentMode;
        auto renderPass = CreateRenderPass(target.format);
        if (renderPass.IsErr()) {
            return renderPass;
        }
    }

    std::uint32_t imageCount = capabilities.minImageCount + 1;
    if (capabilities.maxImageCount > 0) {
        imageCount = std::min(imageCount, capabilities.maxImageCount);
    }
    VkSwapchainCreateInfoKHR swapchainInfo{};
    swapchainInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    swapchainInfo.surface = target.surface;
    swapchainInfo.minImageCount = imageCount;
    swapchainInfo.imageFormat = target.format;
    swapchainInfo.imageColorSpace = target.colorSpace;
    swapchainInfo.imageExtent = target.extent;
    swapchainInfo.imageArrayLayers = 1;
    swapchainInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    swapchainInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    swapchainInfo.preTransform = capabilities.currentTransform;
    swapchainInfo.compositeAlpha = ChooseCompositeAlpha(capabilities.supportedCompositeAlpha);
    swapchainInfo.presentMode = target.presentMode;
    swapchainInfo.clipped = VK_TRUE;
    result = vkCreateSwapchainKHR(device_, &swapchainInfo, nullptr, &target.swapchain);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(
            MakeVulkanError("vkCreateSwapchainKHR", result, ErrorCode::SwapchainCreationFailed));
    }

    auto images = EnumerateVulkanVector<VkImage>(
        "vkGetSwapchainImagesKHR", [this, &target](std::uint32_t* count, VkImage* values) {
            return vkGetSwapchainImagesKHR(device_, target.swapchain, count, values);
        });
    if (images.IsErr()) {
        return Result<void>::Err(std::move(images).TakeError());
    }
    if (images.Unwrap().empty()) {
        return Result<void>::Err(ErrorCode::SwapchainCreationFailed,
                                 "Vulkan target swapchain exposed no images",
                                 ErrorSubsystem::Rendering);
    }
    target.images = std::move(images).Unwrap();

    VkSemaphoreCreateInfo semaphoreInfo{};
    semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    target.presentWaitSemaphores.reserve(target.images.size());
    for (std::size_t imageIndex = 0; imageIndex < target.images.size(); ++imageIndex) {
        VkSemaphore semaphore = VK_NULL_HANDLE;
        result = vkCreateSemaphore(device_, &semaphoreInfo, nullptr, &semaphore);
        if (result != VK_SUCCESS) {
            return Result<void>::Err(
                MakeVulkanError("vkCreateSemaphore(present wait per image)", result));
        }
        target.presentWaitSemaphores.push_back(semaphore);
    }
    for (VkImage image : target.images) {
        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image = image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = target.format;
        viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewInfo.subresourceRange.levelCount = 1;
        viewInfo.subresourceRange.layerCount = 1;
        VkImageView view = VK_NULL_HANDLE;
        result = vkCreateImageView(device_, &viewInfo, nullptr, &view);
        if (result != VK_SUCCESS) {
            return Result<void>::Err(MakeVulkanError("vkCreateImageView", result));
        }
        target.imageViews.push_back(view);
    }
    for (VkImageView view : target.imageViews) {
        VkFramebufferCreateInfo framebufferInfo{};
        framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        framebufferInfo.renderPass = renderPass_;
        framebufferInfo.attachmentCount = 1;
        framebufferInfo.pAttachments = &view;
        framebufferInfo.width = target.extent.width;
        framebufferInfo.height = target.extent.height;
        framebufferInfo.layers = 1;
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
        result = vkCreateFramebuffer(device_, &framebufferInfo, nullptr, &framebuffer);
        if (result != VK_SUCCESS) {
            return Result<void>::Err(MakeVulkanError("vkCreateFramebuffer", result));
        }
        target.framebuffers.push_back(framebuffer);
    }
    if (target.imageAvailable == VK_NULL_HANDLE) {
        result = vkCreateSemaphore(device_, &semaphoreInfo, nullptr, &target.imageAvailable);
        if (result != VK_SUCCESS) {
            return Result<void>::Err(MakeVulkanError("vkCreateSemaphore(image available)", result));
        }
    }
#if defined(VK_EXT_swapchain_maintenance1)
    if (presentFenceEnabled_ && target.presentFence == VK_NULL_HANDLE) {
        VkFenceCreateInfo fenceInfo{};
        fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        result = vkCreateFence(device_, &fenceInfo, nullptr, &target.presentFence);
        if (result != VK_SUCCESS) {
            return Result<void>::Err(MakeVulkanError("vkCreateFence(present)", result));
        }
    }
#endif
    target.hasPresented = false;
    target.presentFenceSignaled = false;
    return Result<void>::Ok();
}

auto VulkanMultiWindowProbe::Create(std::span<ProbeWindow> windows, bool enableValidation)
    -> Result<std::unique_ptr<ProbePresentationBackend>> {
    if (windows.empty() || windows.size() > kMaximumTargets) {
        return Result<std::unique_ptr<ProbePresentationBackend>>::Err(
            ErrorCode::InvalidData, "Vulkan probe requires between one and four windows",
            ErrorSubsystem::Rendering);
    }
    auto probe = std::unique_ptr<VulkanMultiWindowProbe>(new VulkanMultiWindowProbe());
    auto instance = probe->InitializeInstance(enableValidation);
    if (instance.IsErr()) {
        return Result<std::unique_ptr<ProbePresentationBackend>>::Err(
            std::move(instance).TakeError());
    }
    for (std::uint32_t index = 0; index < windows.size(); ++index) {
        auto surface = probe->CreateSurface(index, windows[index]);
        if (surface.IsErr()) {
            return Result<std::unique_ptr<ProbePresentationBackend>>::Err(
                std::move(surface).TakeError());
        }
    }
    std::vector<VkSurfaceKHR> surfaces;
    surfaces.reserve(windows.size());
    for (std::uint32_t index = 0; index < windows.size(); ++index) {
        surfaces.push_back(probe->targets_[index]->surface);
    }
    auto device = probe->InitializeDevice(surfaces);
    if (device.IsErr()) {
        return Result<std::unique_ptr<ProbePresentationBackend>>::Err(
            std::move(device).TakeError());
    }
    auto globals = probe->InitializeGlobalResources();
    if (globals.IsErr()) {
        return Result<std::unique_ptr<ProbePresentationBackend>>::Err(
            std::move(globals).TakeError());
    }
    for (std::uint32_t index = 0; index < windows.size(); ++index) {
        auto extent = windows[index].PixelSize();
        if (extent.IsErr()) {
            return Result<std::unique_ptr<ProbePresentationBackend>>::Err(
                std::move(extent).TakeError());
        }
        auto swapchain = probe->CreateSwapchainResources(index, extent.Unwrap());
        if (swapchain.IsErr()) {
            return Result<std::unique_ptr<ProbePresentationBackend>>::Err(
                std::move(swapchain).TakeError());
        }
    }
    return Result<std::unique_ptr<ProbePresentationBackend>>::Ok(std::move(probe));
}

VulkanMultiWindowProbe::~VulkanMultiWindowProbe() {
    if (device_ != VK_NULL_HANDLE) {
        (void)vkDeviceWaitIdle(device_);
        for (std::uint32_t index = 0; index < targets_.size(); ++index) {
            if (targets_[index].has_value()) {
                (void)WaitForWsi(*targets_[index]);
            }
            DestroyTarget(index);
        }
        if (frameFence_ != VK_NULL_HANDLE) {
            vkDestroyFence(device_, frameFence_, nullptr);
        }
        if (commandPool_ != VK_NULL_HANDLE) {
            vkDestroyCommandPool(device_, commandPool_, nullptr);
        }
        if (renderPass_ != VK_NULL_HANDLE) {
            vkDestroyRenderPass(device_, renderPass_, nullptr);
        }
        vkDestroyDevice(device_, nullptr);
    } else if (instance_ != VK_NULL_HANDLE) {
        for (std::uint32_t index = 0; index < targets_.size(); ++index) {
            DestroyTarget(index);
        }
    }
    if (debugMessenger_ != VK_NULL_HANDLE && instance_ != VK_NULL_HANDLE) {
        auto destroyMessenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance_, "vkDestroyDebugUtilsMessengerEXT"));
        if (destroyMessenger != nullptr) {
            destroyMessenger(instance_, debugMessenger_, nullptr);
        }
    }
    if (instance_ != VK_NULL_HANDLE) {
        vkDestroyInstance(instance_, nullptr);
    }
}

void VulkanMultiWindowProbe::DestroySwapchainResources(Target& target) noexcept {
    for (VkSemaphore semaphore : target.presentWaitSemaphores) {
        vkDestroySemaphore(device_, semaphore, nullptr);
    }
    target.presentWaitSemaphores.clear();
    for (VkFramebuffer framebuffer : target.framebuffers) {
        vkDestroyFramebuffer(device_, framebuffer, nullptr);
    }
    target.framebuffers.clear();
    for (VkImageView view : target.imageViews) {
        vkDestroyImageView(device_, view, nullptr);
    }
    target.imageViews.clear();
    target.images.clear();
    if (target.swapchain != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(device_, target.swapchain, nullptr);
        target.swapchain = VK_NULL_HANDLE;
    }
}

void VulkanMultiWindowProbe::DestroyTarget(std::uint32_t targetIndex) noexcept {
    if (targetIndex >= targets_.size() || !targets_[targetIndex].has_value()) {
        return;
    }
    Target& target = *targets_[targetIndex];
    if (device_ != VK_NULL_HANDLE) {
        DestroySwapchainResources(target);
#if defined(VK_EXT_swapchain_maintenance1)
        if (target.presentFence != VK_NULL_HANDLE) {
            vkDestroyFence(device_, target.presentFence, nullptr);
        }
#endif
        if (target.imageAvailable != VK_NULL_HANDLE) {
            vkDestroySemaphore(device_, target.imageAvailable, nullptr);
        }
    }
    if (target.surface != VK_NULL_HANDLE && instance_ != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(instance_, target.surface, nullptr);
    }
    targets_[targetIndex].reset();
}

auto VulkanMultiWindowProbe::WaitForGpu() -> Result<std::chrono::nanoseconds> {
    const auto start = std::chrono::steady_clock::now();
    const VkResult result =
        vkWaitForFences(device_, 1, &frameFence_, VK_TRUE, kFenceTimeoutNanoseconds);
    if (result != VK_SUCCESS) {
        return Result<std::chrono::nanoseconds>::Err(
            MakeVulkanError("vkWaitForFences(frame)", result));
    }
    return Result<std::chrono::nanoseconds>::Ok(std::chrono::steady_clock::now() - start);
}

auto VulkanMultiWindowProbe::WaitForWsi(Target& target) -> Result<std::chrono::nanoseconds> {
    const auto start = std::chrono::steady_clock::now();
    if (!target.hasPresented) {
        return Result<std::chrono::nanoseconds>::Ok(std::chrono::steady_clock::now() - start);
    }
#if defined(VK_EXT_swapchain_maintenance1)
    if (presentFenceEnabled_ && target.presentFenceSignaled) {
        VkResult result =
            vkWaitForFences(device_, 1, &target.presentFence, VK_TRUE, kFenceTimeoutNanoseconds);
        if (result != VK_SUCCESS) {
            return Result<std::chrono::nanoseconds>::Err(
                MakeVulkanError("vkWaitForFences(present)", result));
        }
        result = vkResetFences(device_, 1, &target.presentFence);
        if (result != VK_SUCCESS) {
            return Result<std::chrono::nanoseconds>::Err(
                MakeVulkanError("vkResetFences(present)", result));
        }
        target.presentFenceSignaled = false;
    } else
#endif
    {
        const VkResult result = vkQueueWaitIdle(queue_);
        if (result != VK_SUCCESS) {
            return Result<std::chrono::nanoseconds>::Err(
                MakeVulkanError("vkQueueWaitIdle(explicit retirement safe point)", result));
        }
    }
    return Result<std::chrono::nanoseconds>::Ok(std::chrono::steady_clock::now() - start);
}

auto VulkanMultiWindowProbe::PresentFrame(std::uint64_t frameIndex,
                                          std::span<const bool> eligibleTargets,
                                          bool injectLastFollowerUnavailable)
    -> Result<BatchFrameObservation> {
    if (eligibleTargets.size() < targets_.size()) {
        return Result<BatchFrameObservation>::Err(
            ErrorCode::InvalidData, "eligible-target span must contain four stable slots",
            ErrorSubsystem::Rendering);
    }
    const auto frameStart = std::chrono::steady_clock::now();
    BatchFrameObservation observation;
    observation.frameIndex = frameIndex;
    auto priorGpu = WaitForGpu();
    if (priorGpu.IsErr()) {
        return Result<BatchFrameObservation>::Err(std::move(priorGpu).TakeError());
    }

    std::optional<std::uint32_t> injectedTarget;
    if (injectLastFollowerUnavailable) {
        for (std::uint32_t index = 1; index < targets_.size(); ++index) {
            if (targets_[index].has_value() && eligibleTargets[index]) {
                injectedTarget = index;
            }
        }
    }
    std::optional<std::uint32_t> pacingTarget;
    for (std::uint32_t index = 0; index < targets_.size(); ++index) {
        if (targets_[index].has_value() && eligibleTargets[index] && injectedTarget != index) {
            pacingTarget = index;
            break;
        }
    }

    struct AcquiredTarget final {
        std::uint32_t targetIndex = 0;
        std::uint32_t imageIndex = 0;
        std::size_t observationIndex = 0;
    };
    std::vector<AcquiredTarget> acquired;
    std::vector<VkSemaphore> waitSemaphores;
    std::vector<VkPipelineStageFlags> waitStages;
    std::vector<VkSemaphore> signalSemaphores;
    for (std::uint32_t targetIndex = 0; targetIndex < targets_.size(); ++targetIndex) {
        if (!targets_[targetIndex].has_value()) {
            continue;
        }
        Target& target = *targets_[targetIndex];
        TargetFrameObservation targetObservation{
            .targetIndex = targetIndex,
            .requested = eligibleTargets[targetIndex],
            .extent = PixelExtent{.width = target.extent.width, .height = target.extent.height},
        };
        if (!eligibleTargets[targetIndex]) {
            targetObservation.acquireResult = "EXCLUDED";
            targetObservation.presentResult = "EXCLUDED";
            observation.targets.push_back(std::move(targetObservation));
            continue;
        }
        if (injectedTarget == targetIndex) {
            targetObservation.injectedUnavailable = true;
            targetObservation.acquireResult = "VK_NOT_READY(injected)";
            targetObservation.presentResult = "NOT_REQUESTED";
            observation.targets.push_back(std::move(targetObservation));
            continue;
        }
        std::uint32_t imageIndex = 0;
        const auto acquireStart = std::chrono::steady_clock::now();
        const std::uint64_t timeout = pacingTarget == targetIndex ? UINT64_MAX : 0;
        const VkResult acquireResult = vkAcquireNextImageKHR(
            device_, target.swapchain, timeout, target.imageAvailable, VK_NULL_HANDLE, &imageIndex);
        targetObservation.acquireDuration = std::chrono::steady_clock::now() - acquireStart;
        targetObservation.acquireResult = VulkanResultName(acquireResult);
        if (acquireResult == VK_NOT_READY || acquireResult == VK_TIMEOUT) {
            targetObservation.presentResult = "NOT_REQUESTED";
            observation.targets.push_back(std::move(targetObservation));
            continue;
        }
        if (acquireResult != VK_SUCCESS && acquireResult != VK_SUBOPTIMAL_KHR) {
            return Result<BatchFrameObservation>::Err(
                MakeVulkanError("vkAcquireNextImageKHR", acquireResult));
        }
        if (imageIndex >= target.framebuffers.size() ||
            imageIndex >= target.presentWaitSemaphores.size()) {
            return Result<BatchFrameObservation>::Err(
                ErrorCode::InvalidState,
                "Vulkan acquired image is outside its framebuffer or present-semaphore set",
                ErrorSubsystem::Rendering);
        }
        targetObservation.rendered = true;
        const std::size_t observationIndex = observation.targets.size();
        observation.targets.push_back(std::move(targetObservation));
        acquired.push_back(AcquiredTarget{.targetIndex = targetIndex,
                                          .imageIndex = imageIndex,
                                          .observationIndex = observationIndex});
        waitSemaphores.push_back(target.imageAvailable);
        waitStages.push_back(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        signalSemaphores.push_back(target.presentWaitSemaphores[imageIndex]);
    }
    if (acquired.empty()) {
        return Result<BatchFrameObservation>::Err(
            ErrorCode::InvalidState, "Vulkan frame has no acquired presentation target",
            ErrorSubsystem::Rendering);
    }

    VkResult result = vkResetCommandBuffer(commandBuffer_, 0);
    if (result != VK_SUCCESS) {
        return Result<BatchFrameObservation>::Err(MakeVulkanError("vkResetCommandBuffer", result));
    }
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    result = vkBeginCommandBuffer(commandBuffer_, &beginInfo);
    if (result != VK_SUCCESS) {
        return Result<BatchFrameObservation>::Err(MakeVulkanError("vkBeginCommandBuffer", result));
    }
    for (const AcquiredTarget& item : acquired) {
        const Target& target = *targets_[item.targetIndex];
        const ProbeColor color = ProbeColorForTarget(item.targetIndex, frameIndex);
        VkClearValue clear{};
        clear.color.float32[0] = color.red;
        clear.color.float32[1] = color.green;
        clear.color.float32[2] = color.blue;
        clear.color.float32[3] = color.alpha;
        VkRenderPassBeginInfo passInfo{};
        passInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        passInfo.renderPass = renderPass_;
        passInfo.framebuffer = target.framebuffers[item.imageIndex];
        passInfo.renderArea.extent = target.extent;
        passInfo.clearValueCount = 1;
        passInfo.pClearValues = &clear;
        vkCmdBeginRenderPass(commandBuffer_, &passInfo, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdEndRenderPass(commandBuffer_);
    }
    result = vkEndCommandBuffer(commandBuffer_);
    if (result != VK_SUCCESS) {
        return Result<BatchFrameObservation>::Err(MakeVulkanError("vkEndCommandBuffer", result));
    }
    result = vkResetFences(device_, 1, &frameFence_);
    if (result != VK_SUCCESS) {
        return Result<BatchFrameObservation>::Err(MakeVulkanError("vkResetFences(frame)", result));
    }

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.waitSemaphoreCount = static_cast<std::uint32_t>(waitSemaphores.size());
    submitInfo.pWaitSemaphores = waitSemaphores.data();
    submitInfo.pWaitDstStageMask = waitStages.data();
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &commandBuffer_;
    submitInfo.signalSemaphoreCount = static_cast<std::uint32_t>(signalSemaphores.size());
    submitInfo.pSignalSemaphores = signalSemaphores.data();
    const auto submitStart = std::chrono::steady_clock::now();
    result = vkQueueSubmit(queue_, 1, &submitInfo, frameFence_);
    observation.submitDuration = std::chrono::steady_clock::now() - submitStart;
    if (result != VK_SUCCESS) {
        return Result<BatchFrameObservation>::Err(MakeVulkanError("vkQueueSubmit", result));
    }
    observation.graphicsSubmissionCount = 1;

    std::vector<VkSwapchainKHR> swapchains;
    std::vector<std::uint32_t> imageIndices;
    std::vector<VkResult> targetResults(acquired.size(), VK_SUCCESS);
#if defined(VK_EXT_swapchain_maintenance1)
    std::vector<VkFence> presentFences;
#endif
    for (const AcquiredTarget& item : acquired) {
        Target& target = *targets_[item.targetIndex];
        swapchains.push_back(target.swapchain);
        imageIndices.push_back(item.imageIndex);
#if defined(VK_EXT_swapchain_maintenance1)
        if (presentFenceEnabled_) {
            if (target.presentFenceSignaled) {
                result = vkResetFences(device_, 1, &target.presentFence);
                if (result != VK_SUCCESS) {
                    return Result<BatchFrameObservation>::Err(
                        MakeVulkanError("vkResetFences(present)", result));
                }
                target.presentFenceSignaled = false;
            }
            presentFences.push_back(target.presentFence);
        }
#endif
    }

#if defined(VK_EXT_swapchain_maintenance1)
    VkSwapchainPresentFenceInfoEXT presentFenceInfo{};
    if (presentFenceEnabled_) {
        presentFenceInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT;
        presentFenceInfo.swapchainCount = static_cast<std::uint32_t>(presentFences.size());
        presentFenceInfo.pFences = presentFences.data();
    }
#endif
    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
#if defined(VK_EXT_swapchain_maintenance1)
    presentInfo.pNext = presentFenceEnabled_ ? &presentFenceInfo : nullptr;
#endif
    presentInfo.waitSemaphoreCount = static_cast<std::uint32_t>(signalSemaphores.size());
    presentInfo.pWaitSemaphores = signalSemaphores.data();
    presentInfo.swapchainCount = static_cast<std::uint32_t>(swapchains.size());
    presentInfo.pSwapchains = swapchains.data();
    presentInfo.pImageIndices = imageIndices.data();
    presentInfo.pResults = targetResults.data();
    const auto presentStart = std::chrono::steady_clock::now();
    const VkResult overallPresent = vkQueuePresentKHR(queue_, &presentInfo);
    const auto presentDuration = std::chrono::steady_clock::now() - presentStart;
    observation.overallPresentResult = VulkanResultName(overallPresent);

    bool allPresented = overallPresent == VK_SUCCESS || overallPresent == VK_SUBOPTIMAL_KHR;
    for (std::size_t index = 0; index < acquired.size(); ++index) {
        const AcquiredTarget& item = acquired[index];
        TargetFrameObservation& targetObservation = observation.targets[item.observationIndex];
        targetObservation.presentDuration = presentDuration;
        targetObservation.presentResult = VulkanResultName(targetResults[index]);
        targetObservation.presented =
            targetResults[index] == VK_SUCCESS || targetResults[index] == VK_SUBOPTIMAL_KHR;
        Target& target = *targets_[item.targetIndex];
        target.hasPresented = target.hasPresented || targetObservation.presented;
#if defined(VK_EXT_swapchain_maintenance1)
        target.presentFenceSignaled = presentFenceEnabled_ && targetObservation.presented;
#endif
        allPresented = allPresented && targetObservation.presented;
    }

    auto gpuCompletion = WaitForGpu();
    if (gpuCompletion.IsErr()) {
        return Result<BatchFrameObservation>::Err(std::move(gpuCompletion).TakeError());
    }
    observation.gpuCompletionDuration = gpuCompletion.Unwrap();

#if defined(VK_EXT_swapchain_maintenance1)
    if (presentFenceEnabled_ && allPresented) {
        const auto wsiStart = std::chrono::steady_clock::now();
        result = vkWaitForFences(device_, static_cast<std::uint32_t>(presentFences.size()),
                                 presentFences.data(), VK_TRUE, kFenceTimeoutNanoseconds);
        observation.wsiCompletionDuration = std::chrono::steady_clock::now() - wsiStart;
        if (result != VK_SUCCESS) {
            return Result<BatchFrameObservation>::Err(
                MakeVulkanError("vkWaitForFences(batch present)", result));
        }
    }
#endif
    if (overallPresent != VK_SUCCESS && overallPresent != VK_SUBOPTIMAL_KHR) {
        return Result<BatchFrameObservation>::Err(
            MakeVulkanError("vkQueuePresentKHR(overall)", overallPresent));
    }
    for (VkResult targetResult : targetResults) {
        if (targetResult != VK_SUCCESS && targetResult != VK_SUBOPTIMAL_KHR) {
            return Result<BatchFrameObservation>::Err(
                MakeVulkanError("vkQueuePresentKHR(target)", targetResult));
        }
    }
    if (!allPresented || injectedTarget.has_value()) {
        observation.overallPresentResult += "+target-local-unavailable";
    }
    observation.cpuFrameDuration = std::chrono::steady_clock::now() - frameStart;
    return Result<BatchFrameObservation>::Ok(std::move(observation));
}

auto VulkanMultiWindowProbe::ResizeTarget(std::uint32_t targetIndex, PixelExtent extent)
    -> Result<RetirementObservation> {
    if (targetIndex >= targets_.size() || !targets_[targetIndex].has_value() || extent.width == 0 ||
        extent.height == 0) {
        return Result<RetirementObservation>::Err(
            ErrorCode::InvalidData, "Vulkan resize requires a live target and non-zero extent",
            ErrorSubsystem::Rendering);
    }
    Target& target = *targets_[targetIndex];
    auto gpu = WaitForGpu();
    if (gpu.IsErr()) {
        return Result<RetirementObservation>::Err(std::move(gpu).TakeError());
    }
    auto wsi = WaitForWsi(target);
    if (wsi.IsErr()) {
        return Result<RetirementObservation>::Err(std::move(wsi).TakeError());
    }
    DestroySwapchainResources(target);
    auto create = CreateSwapchainResources(targetIndex, extent);
    if (create.IsErr()) {
        return Result<RetirementObservation>::Err(std::move(create).TakeError());
    }
    return Result<RetirementObservation>::Ok(RetirementObservation{
        .targetIndex = targetIndex,
        .gpuCompletionMode = "Vulkan graphics submission fence",
        .wsiCompletionMode = presentFenceEnabled_
                                 ? "VK_EXT_swapchain_maintenance1 present fence"
                                 : "vkQueueWaitIdle at explicit retirement safe point",
        .gpuCompletionDuration = gpu.Unwrap(),
        .wsiCompletionDuration = wsi.Unwrap(),
    });
}

auto VulkanMultiWindowProbe::ReleaseTarget(std::uint32_t targetIndex)
    -> Result<RetirementObservation> {
    if (targetIndex >= targets_.size() || !targets_[targetIndex].has_value()) {
        return Result<RetirementObservation>::Err(
            ErrorCode::InvalidData, "Vulkan target is not live", ErrorSubsystem::Rendering);
    }
    Target& target = *targets_[targetIndex];
    auto gpu = WaitForGpu();
    if (gpu.IsErr()) {
        return Result<RetirementObservation>::Err(std::move(gpu).TakeError());
    }
    auto wsi = WaitForWsi(target);
    if (wsi.IsErr()) {
        return Result<RetirementObservation>::Err(std::move(wsi).TakeError());
    }
    RetirementObservation observation{
        .targetIndex = targetIndex,
        .gpuCompletionMode = "Vulkan graphics submission fence",
        .wsiCompletionMode = presentFenceEnabled_
                                 ? "VK_EXT_swapchain_maintenance1 present fence"
                                 : "vkQueueWaitIdle at explicit retirement safe point",
        .gpuCompletionDuration = gpu.Unwrap(),
        .wsiCompletionDuration = wsi.Unwrap(),
    };
    DestroyTarget(targetIndex);
    return Result<RetirementObservation>::Ok(std::move(observation));
}

auto VulkanMultiWindowProbe::AddTarget(std::uint32_t targetIndex, ProbeWindow& window)
    -> Result<void> {
    auto surface = CreateSurface(targetIndex, window);
    if (surface.IsErr()) {
        return surface;
    }
    auto extent = window.PixelSize();
    if (extent.IsErr()) {
        DestroyTarget(targetIndex);
        return Result<void>::Err(std::move(extent).TakeError());
    }
    auto swapchain = CreateSwapchainResources(targetIndex, extent.Unwrap());
    if (swapchain.IsErr()) {
        DestroyTarget(targetIndex);
        return swapchain;
    }
    return Result<void>::Ok();
}

auto VulkanMultiWindowProbe::RecordRetirementCapabilityEvidence(ProbeEvidence& evidence)
    -> Result<void> {
    auto gpu = WaitForGpu();
    if (gpu.IsErr()) {
        return Result<void>::Err(std::move(gpu).TakeError());
    }
    std::uint32_t pollReady = 0;
    std::uint32_t pollPending = 0;
#if defined(VK_EXT_swapchain_maintenance1)
    if (presentFenceEnabled_) {
        for (const auto& targetSlot : targets_) {
            if (!targetSlot.has_value() || !targetSlot->presentFenceSignaled) {
                continue;
            }
            const VkResult status = vkGetFenceStatus(device_, targetSlot->presentFence);
            if (status == VK_SUCCESS) {
                ++pollReady;
            } else if (status == VK_NOT_READY) {
                ++pollPending;
            } else {
                return Result<void>::Err(MakeVulkanError("vkGetFenceStatus(present)", status));
            }
        }
    }
#endif
    const auto drainStart = std::chrono::steady_clock::now();
    const VkResult drainResult = vkQueueWaitIdle(queue_);
    const auto drainDuration = std::chrono::steady_clock::now() - drainStart;
    if (drainResult != VK_SUCCESS) {
        return Result<void>::Err(
            MakeVulkanError("vkQueueWaitIdle(retirement capability probe)", drainResult));
    }
    auto event = evidence.Record(
        "vulkan.retirement_capability",
        {{"pollOnlyAvailable", ToString(presentFenceEnabled_)},
         {"pollReady", std::to_string(pollReady)},
         {"pollPending", std::to_string(pollPending)},
         {"presentFenceGuarantee",
          presentFenceEnabled_ ? "swapchain destruction-safe, not scanout" : "unavailable"},
         {"explicitQueueDrainDuration", ToString(drainDuration)},
         {"explicitQueueDrainPolicy", "lifecycle safe points only"},
         {"perFrameQueueWaitIdle", "rejected; measured drain is not hidden in frame path"}});
    if (event.IsErr()) {
        return event;
    }
    return evidence.RecordTiming("retirement-capability", 0,
                                 std::numeric_limits<std::uint32_t>::max(), "present-queue-drain",
                                 drainDuration, "explicit-safe-point");
}

auto VulkanMultiWindowProbe::FinalizeForValidation() -> Result<void> {
    if (std::any_of(targets_.begin(), targets_.end(),
                    [](const auto& target) { return target.has_value(); })) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Vulkan validation finalization requires all presentation targets released",
            ErrorSubsystem::Rendering);
    }
    const VkResult idleResult = vkDeviceWaitIdle(device_);
    if (idleResult != VK_SUCCESS) {
        return Result<void>::Err(MakeVulkanError("vkDeviceWaitIdle(finalize)", idleResult));
    }
    if (frameFence_ != VK_NULL_HANDLE) {
        vkDestroyFence(device_, frameFence_, nullptr);
        frameFence_ = VK_NULL_HANDLE;
    }
    if (commandPool_ != VK_NULL_HANDLE) {
        vkDestroyCommandPool(device_, commandPool_, nullptr);
        commandPool_ = VK_NULL_HANDLE;
        commandBuffer_ = VK_NULL_HANDLE;
    }
    if (renderPass_ != VK_NULL_HANDLE) {
        vkDestroyRenderPass(device_, renderPass_, nullptr);
        renderPass_ = VK_NULL_HANDLE;
    }
    vkDestroyDevice(device_, nullptr);
    device_ = VK_NULL_HANDLE;
    queue_ = VK_NULL_HANDLE;
    return Result<void>::Ok();
}

auto VulkanMultiWindowProbe::RecordEnvironment(ProbeEvidence& evidence) const -> Result<void> {
    auto environment = evidence.Record(
        "vulkan.environment", {{"device", environment_.deviceName},
                               {"deviceType", DeviceTypeName(environment_.deviceType)},
                               {"vendorId", Hex(environment_.vendorId)},
                               {"deviceId", Hex(environment_.deviceId)},
                               {"driverVersion", std::to_string(environment_.driverVersion)},
                               {"driverId", std::to_string(environment_.driverId)},
                               {"driverName", environment_.driverName},
                               {"driverInfo", environment_.driverInfo},
                               {"loaderApi", VersionText(environment_.loaderVersion)},
                               {"deviceApi", VersionText(environment_.deviceApiVersion)},
                               {"headerApi", VersionText(VK_HEADER_VERSION_COMPLETE)},
                               {"queueFamily", std::to_string(environment_.queueFamily)},
                               {"format", FormatName(environment_.sharedFormat)},
                               {"colorSpace", std::to_string(environment_.sharedColorSpace)},
                               {"presentMode", PresentModeName(environment_.presentMode)},
                               {"presentWaitSemaphorePolicy", "per-swapchain-image"},
                               {"instanceExtensions", Join(environment_.instanceExtensions)},
                               {"deviceExtensions", Join(environment_.deviceExtensions)},
                               {"layers", Join(environment_.layers)},
                               {"presentFence", ToString(environment_.presentFenceEnabled)},
                               {"validation", ToString(environment_.validationEnabled)}});
    if (environment.IsErr()) {
        return environment;
    }
    for (std::uint32_t targetIndex = 0; targetIndex < targets_.size(); ++targetIndex) {
        if (!targets_[targetIndex].has_value()) {
            continue;
        }
        const Target& target = *targets_[targetIndex];
        auto targetEvent = evidence.Record(
            "vulkan.target",
            {{"index", std::to_string(targetIndex)},
             {"extent", ToString(PixelExtent{target.extent.width, target.extent.height})},
             {"imageCount", std::to_string(target.images.size())},
             {"presentMode", PresentModeName(target.presentMode)}});
        if (targetEvent.IsErr()) {
            return targetEvent;
        }
    }
    return Result<void>::Ok();
}

auto VulkanMultiWindowProbe::WriteDebugArtifacts(ProbeEvidence& evidence) const -> Result<void> {
    std::vector<ValidationMessage> messages;
    {
        std::scoped_lock lock(validationSink_.mutex);
        messages = validationSink_.messages;
    }
    std::ostringstream artifact;
    std::uint32_t issueCount = 0;
    for (const ValidationMessage& message : messages) {
        const bool issue =
            (message.severity & (VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
                                 VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)) != 0;
        issueCount += issue ? 1U : 0U;
        artifact << SeverityName(message.severity) << '|' << message.type << '|' << message.idNumber
                 << '|' << message.idName << '|' << message.message << '\n';
    }
    auto write = evidence.WriteTextArtifact("vulkan-validation.txt", artifact.str());
    if (write.IsErr()) {
        return write;
    }
    return evidence.Record("vulkan.validation_messages",
                           {{"issueCount", std::to_string(issueCount)},
                            {"infoOrVerboseCount", std::to_string(messages.size() - issueCount)},
                            {"artifact", "vulkan-validation.txt"}});
}

auto VulkanMultiWindowProbe::CapabilityDecision() const -> std::string {
    if (presentFenceEnabled_) {
        return "available: one Vulkan graphics/present queue and one submit; nonblocking follower "
               "acquire; VK_EXT_swapchain_maintenance1 destruction-safe present fences";
    }
    return "conditional: one Vulkan queue/submit works, but WSI retirement requires explicit "
           "safe-point vkQueueWaitIdle; baseline drain timing must remain acceptable";
}

auto VulkanMultiWindowProbe::ValidationIssueCount() const noexcept -> std::uint32_t {
    std::scoped_lock lock(validationSink_.mutex);
    return static_cast<std::uint32_t>(std::count_if(
        validationSink_.messages.begin(), validationSink_.messages.end(),
        [](const ValidationMessage& message) {
            return (message.severity & (VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
                                        VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)) != 0;
        }));
}

} // namespace

auto CreateVulkanMultiWindowProbe(std::span<ProbeWindow> windows, bool enableValidation)
    -> Result<std::unique_ptr<ProbePresentationBackend>> {
    return VulkanMultiWindowProbe::Create(windows, enableValidation);
}

} // namespace duct::multi_window_probe
