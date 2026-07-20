#include "vulkan_handoff_probe.h"

#include "engine/core/error/error_code.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace duct::startup_handoff_probe {

namespace {

constexpr char kValidationLayer[] = "VK_LAYER_KHRONOS_validation";
constexpr std::uint64_t kInitialSurfaceGeneration = 1;

struct ValidationSink {
    mutable std::mutex mutex;
    std::vector<VulkanValidationMessage> messages;
};

struct QueueFamilies {
    std::uint32_t graphics = 0;
    std::uint32_t present = 0;
};

struct PhysicalDeviceCandidate {
    VkPhysicalDevice device = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties properties{};
    QueueFamilies queues;
    std::int32_t score = 0;
};

struct VulkanProbeState {
    ValidationSink validationSink;
    VkInstance instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT debugMessenger = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphicsQueue = VK_NULL_HANDLE;
    VkQueue presentQueue = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    std::vector<VkImage> images;
    std::vector<VkImageView> imageViews;
    VkRenderPass renderPass = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> framebuffers;
    VkCommandPool commandPool = VK_NULL_HANDLE;
    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    VkSemaphore imageAvailable = VK_NULL_HANDLE;
    VkSemaphore renderFinished = VK_NULL_HANDLE;
    VkFence frameFence = VK_NULL_HANDLE;
    VkExtent2D extent{};
    VulkanEnvironmentSnapshot environment;
    std::uint64_t surfaceGeneration = kInitialSurfaceGeneration;

    ~VulkanProbeState() {
        if (device != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(device);
            if (frameFence != VK_NULL_HANDLE) {
                vkDestroyFence(device, frameFence, nullptr);
            }
            if (renderFinished != VK_NULL_HANDLE) {
                vkDestroySemaphore(device, renderFinished, nullptr);
            }
            if (imageAvailable != VK_NULL_HANDLE) {
                vkDestroySemaphore(device, imageAvailable, nullptr);
            }
            if (commandPool != VK_NULL_HANDLE) {
                vkDestroyCommandPool(device, commandPool, nullptr);
            }
            for (VkFramebuffer framebuffer : framebuffers) {
                vkDestroyFramebuffer(device, framebuffer, nullptr);
            }
            if (renderPass != VK_NULL_HANDLE) {
                vkDestroyRenderPass(device, renderPass, nullptr);
            }
            for (VkImageView imageView : imageViews) {
                vkDestroyImageView(device, imageView, nullptr);
            }
            if (swapchain != VK_NULL_HANDLE) {
                vkDestroySwapchainKHR(device, swapchain, nullptr);
            }
            vkDestroyDevice(device, nullptr);
        }
        if (surface != VK_NULL_HANDLE && instance != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance, surface, nullptr);
        }
        if (debugMessenger != VK_NULL_HANDLE && instance != VK_NULL_HANDLE) {
            auto destroyMessenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
            if (destroyMessenger != nullptr) {
                destroyMessenger(instance, debugMessenger, nullptr);
            }
        }
        if (instance != VK_NULL_HANDLE) {
            vkDestroyInstance(instance, nullptr);
        }
    }
};

template <typename Handle>
[[nodiscard]] auto HandleIdentity(Handle handle) noexcept -> std::uint64_t {
    if constexpr (std::is_pointer_v<Handle>) {
        return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(handle));
    } else {
        return static_cast<std::uint64_t>(handle);
    }
}

[[nodiscard]] auto MakeVulkanProbeError(const char* operation, VkResult result,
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

[[nodiscard]] auto MakeSdlVulkanError(const char* operation) -> Error {
    return Error(ErrorCode::PlatformFailure, std::string(operation) + " failed: " + SDL_GetError(),
                 ErrorSubsystem::Platform);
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
        VulkanValidationMessage message;
        message.severity = severity;
        message.type = type;
        message.idNumber = callbackData->messageIdNumber;
        if (callbackData->pMessageIdName != nullptr) {
            message.idName = callbackData->pMessageIdName;
        }
        if (callbackData->pMessage != nullptr) {
            message.message = callbackData->pMessage;
        }
        std::scoped_lock lock(sink->mutex);
        sink->messages.push_back(std::move(message));
    } catch (...) {
        // A Vulkan debug callback must never throw across the driver boundary.
    }
    return VK_FALSE;
}

[[nodiscard]] auto MakeDebugMessengerCreateInfo(ValidationSink& sink)
    -> VkDebugUtilsMessengerCreateInfoEXT {
    VkDebugUtilsMessengerCreateInfoEXT createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    createInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
                                 VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                 VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT;
    createInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                             VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                             VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    createInfo.pfnUserCallback = ValidationCallback;
    createInfo.pUserData = &sink;
    return createInfo;
}

[[nodiscard]] auto EnumerateInstanceExtensions() -> Result<std::vector<VkExtensionProperties>> {
    std::uint32_t count = 0;
    VkResult result = vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
    if (result != VK_SUCCESS) {
        return Result<std::vector<VkExtensionProperties>>::Err(
            MakeVulkanProbeError("vkEnumerateInstanceExtensionProperties(count)", result));
    }
    std::vector<VkExtensionProperties> extensions(count);
    result = vkEnumerateInstanceExtensionProperties(nullptr, &count, extensions.data());
    if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
        return Result<std::vector<VkExtensionProperties>>::Err(
            MakeVulkanProbeError("vkEnumerateInstanceExtensionProperties(data)", result));
    }
    extensions.resize(count);
    return Result<std::vector<VkExtensionProperties>>::Ok(std::move(extensions));
}

[[nodiscard]] auto EnumerateInstanceLayers() -> Result<std::vector<VkLayerProperties>> {
    std::uint32_t count = 0;
    VkResult result = vkEnumerateInstanceLayerProperties(&count, nullptr);
    if (result != VK_SUCCESS) {
        return Result<std::vector<VkLayerProperties>>::Err(
            MakeVulkanProbeError("vkEnumerateInstanceLayerProperties(count)", result));
    }
    std::vector<VkLayerProperties> layers(count);
    result = vkEnumerateInstanceLayerProperties(&count, layers.data());
    if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
        return Result<std::vector<VkLayerProperties>>::Err(
            MakeVulkanProbeError("vkEnumerateInstanceLayerProperties(data)", result));
    }
    layers.resize(count);
    return Result<std::vector<VkLayerProperties>>::Ok(std::move(layers));
}

template <typename Properties>
[[nodiscard]] auto HasNamedProperty(const std::vector<Properties>& properties,
                                    const char* requiredName) noexcept -> bool {
    return std::any_of(properties.begin(), properties.end(), [&](const Properties& property) {
        if constexpr (std::is_same_v<Properties, VkExtensionProperties>) {
            return std::strcmp(property.extensionName, requiredName) == 0;
        } else {
            return std::strcmp(property.layerName, requiredName) == 0;
        }
    });
}

[[nodiscard]] auto CopyNames(const std::vector<const char*>& names) -> std::vector<std::string> {
    std::vector<std::string> copies;
    copies.reserve(names.size());
    for (const char* name : names) {
        copies.emplace_back(name);
    }
    return copies;
}

[[nodiscard]] auto QueryLoaderVersion() -> Result<std::uint32_t> {
    std::uint32_t version = VK_API_VERSION_1_0;
    auto enumerateVersion = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
        vkGetInstanceProcAddr(VK_NULL_HANDLE, "vkEnumerateInstanceVersion"));
    if (enumerateVersion != nullptr) {
        const VkResult result = enumerateVersion(&version);
        if (result != VK_SUCCESS) {
            return Result<std::uint32_t>::Err(
                MakeVulkanProbeError("vkEnumerateInstanceVersion", result));
        }
    }
    if (version < VK_API_VERSION_1_3) {
        return Result<std::uint32_t>::Err(
            ErrorCode::BackendFailure,
            "startup handoff probe requires a Vulkan 1.3 loader; found " +
                VulkanVersionText(version),
            ErrorSubsystem::Rendering);
    }
    return Result<std::uint32_t>::Ok(version);
}

[[nodiscard]] auto EnumeratePhysicalDevices(VkInstance instance)
    -> Result<std::vector<VkPhysicalDevice>> {
    std::uint32_t count = 0;
    VkResult result = vkEnumeratePhysicalDevices(instance, &count, nullptr);
    if (result != VK_SUCCESS) {
        return Result<std::vector<VkPhysicalDevice>>::Err(
            MakeVulkanProbeError("vkEnumeratePhysicalDevices(count)", result));
    }
    if (count == 0) {
        return Result<std::vector<VkPhysicalDevice>>::Err(
            ErrorCode::BackendFailure, "Vulkan loader exposed no physical devices",
            ErrorSubsystem::Rendering);
    }
    std::vector<VkPhysicalDevice> devices(count);
    result = vkEnumeratePhysicalDevices(instance, &count, devices.data());
    if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
        return Result<std::vector<VkPhysicalDevice>>::Err(
            MakeVulkanProbeError("vkEnumeratePhysicalDevices(data)", result));
    }
    devices.resize(count);
    return Result<std::vector<VkPhysicalDevice>>::Ok(std::move(devices));
}

[[nodiscard]] auto HasDeviceExtension(VkPhysicalDevice device, const char* extensionName)
    -> Result<bool> {
    std::uint32_t count = 0;
    VkResult result = vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
    if (result != VK_SUCCESS) {
        return Result<bool>::Err(
            MakeVulkanProbeError("vkEnumerateDeviceExtensionProperties(count)", result));
    }
    std::vector<VkExtensionProperties> extensions(count);
    result = vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data());
    if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
        return Result<bool>::Err(
            MakeVulkanProbeError("vkEnumerateDeviceExtensionProperties(data)", result));
    }
    extensions.resize(count);
    return Result<bool>::Ok(HasNamedProperty(extensions, extensionName));
}

[[nodiscard]] auto FindQueueFamilies(VkPhysicalDevice device, VkSurfaceKHR surface)
    -> Result<std::optional<QueueFamilies>> {
    std::uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
    std::vector<VkQueueFamilyProperties> properties(count);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &count, properties.data());

    std::optional<std::uint32_t> graphics;
    std::optional<std::uint32_t> present;
    for (std::uint32_t index = 0; index < count; ++index) {
        if (properties[index].queueCount > 0 &&
            (properties[index].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0 && !graphics.has_value()) {
            graphics = index;
        }
        VkBool32 supportsPresent = VK_FALSE;
        const VkResult result =
            vkGetPhysicalDeviceSurfaceSupportKHR(device, index, surface, &supportsPresent);
        if (result != VK_SUCCESS) {
            return Result<std::optional<QueueFamilies>>::Err(
                MakeVulkanProbeError("vkGetPhysicalDeviceSurfaceSupportKHR", result));
        }
        if (properties[index].queueCount > 0 && supportsPresent == VK_TRUE &&
            !present.has_value()) {
            present = index;
        }
    }
    if (!graphics.has_value() || !present.has_value()) {
        return Result<std::optional<QueueFamilies>>::Ok(std::nullopt);
    }
    return Result<std::optional<QueueFamilies>>::Ok(
        QueueFamilies{.graphics = *graphics, .present = *present});
}

[[nodiscard]] auto QuerySurfaceFormatCount(VkPhysicalDevice device, VkSurfaceKHR surface)
    -> Result<std::uint32_t> {
    std::uint32_t count = 0;
    const VkResult result = vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface, &count, nullptr);
    if (result != VK_SUCCESS) {
        return Result<std::uint32_t>::Err(
            MakeVulkanProbeError("vkGetPhysicalDeviceSurfaceFormatsKHR(count)", result));
    }
    return Result<std::uint32_t>::Ok(count);
}

[[nodiscard]] auto QueryPresentModeCount(VkPhysicalDevice device, VkSurfaceKHR surface)
    -> Result<std::uint32_t> {
    std::uint32_t count = 0;
    const VkResult result =
        vkGetPhysicalDeviceSurfacePresentModesKHR(device, surface, &count, nullptr);
    if (result != VK_SUCCESS) {
        return Result<std::uint32_t>::Err(
            MakeVulkanProbeError("vkGetPhysicalDeviceSurfacePresentModesKHR(count)", result));
    }
    return Result<std::uint32_t>::Ok(count);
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

[[nodiscard]] auto SelectPhysicalDevice(VkInstance instance, VkSurfaceKHR surface)
    -> Result<PhysicalDeviceCandidate> {
    auto devicesResult = EnumeratePhysicalDevices(instance);
    if (devicesResult.IsErr()) {
        return Result<PhysicalDeviceCandidate>::Err(std::move(devicesResult).TakeError());
    }

    std::optional<PhysicalDeviceCandidate> selected;
    for (VkPhysicalDevice device : devicesResult.Unwrap()) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(device, &properties);
        if (properties.apiVersion < VK_API_VERSION_1_3) {
            continue;
        }
        auto extensionResult = HasDeviceExtension(device, VK_KHR_SWAPCHAIN_EXTENSION_NAME);
        if (extensionResult.IsErr()) {
            return Result<PhysicalDeviceCandidate>::Err(std::move(extensionResult).TakeError());
        }
        if (!extensionResult.Unwrap()) {
            continue;
        }
        auto queuesResult = FindQueueFamilies(device, surface);
        if (queuesResult.IsErr()) {
            return Result<PhysicalDeviceCandidate>::Err(std::move(queuesResult).TakeError());
        }
        if (!queuesResult.Unwrap().has_value()) {
            continue;
        }
        auto formatCount = QuerySurfaceFormatCount(device, surface);
        if (formatCount.IsErr()) {
            return Result<PhysicalDeviceCandidate>::Err(std::move(formatCount).TakeError());
        }
        auto modeCount = QueryPresentModeCount(device, surface);
        if (modeCount.IsErr()) {
            return Result<PhysicalDeviceCandidate>::Err(std::move(modeCount).TakeError());
        }
        if (formatCount.Unwrap() == 0 || modeCount.Unwrap() == 0) {
            continue;
        }

        PhysicalDeviceCandidate candidate{.device = device,
                                          .properties = properties,
                                          .queues = *queuesResult.Unwrap(),
                                          .score = ScoreDevice(properties.deviceType)};
        if (!selected.has_value() || candidate.score > selected->score) {
            selected = candidate;
        }
    }
    if (!selected.has_value()) {
        return Result<PhysicalDeviceCandidate>::Err(
            ErrorCode::BackendFailure,
            "no Vulkan 1.3 physical device can present to the hidden SDL surface",
            ErrorSubsystem::Rendering);
    }
    return Result<PhysicalDeviceCandidate>::Ok(*selected);
}

[[nodiscard]] auto QuerySurfaceFormats(VkPhysicalDevice device, VkSurfaceKHR surface)
    -> Result<std::vector<VkSurfaceFormatKHR>> {
    auto countResult = QuerySurfaceFormatCount(device, surface);
    if (countResult.IsErr()) {
        return Result<std::vector<VkSurfaceFormatKHR>>::Err(std::move(countResult).TakeError());
    }
    std::uint32_t count = countResult.Unwrap();
    std::vector<VkSurfaceFormatKHR> formats(count);
    const VkResult result =
        vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface, &count, formats.data());
    if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
        return Result<std::vector<VkSurfaceFormatKHR>>::Err(
            MakeVulkanProbeError("vkGetPhysicalDeviceSurfaceFormatsKHR(data)", result));
    }
    formats.resize(count);
    return Result<std::vector<VkSurfaceFormatKHR>>::Ok(std::move(formats));
}

[[nodiscard]] auto QueryPresentModes(VkPhysicalDevice device, VkSurfaceKHR surface)
    -> Result<std::vector<VkPresentModeKHR>> {
    auto countResult = QueryPresentModeCount(device, surface);
    if (countResult.IsErr()) {
        return Result<std::vector<VkPresentModeKHR>>::Err(std::move(countResult).TakeError());
    }
    std::uint32_t count = countResult.Unwrap();
    std::vector<VkPresentModeKHR> modes(count);
    const VkResult result =
        vkGetPhysicalDeviceSurfacePresentModesKHR(device, surface, &count, modes.data());
    if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
        return Result<std::vector<VkPresentModeKHR>>::Err(
            MakeVulkanProbeError("vkGetPhysicalDeviceSurfacePresentModesKHR(data)", result));
    }
    modes.resize(count);
    return Result<std::vector<VkPresentModeKHR>>::Ok(std::move(modes));
}

[[nodiscard]] auto ChooseSurfaceFormat(const std::vector<VkSurfaceFormatKHR>& formats)
    -> VkSurfaceFormatKHR {
    constexpr std::array preferredFormats = {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM,
                                             VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB};
    for (VkFormat preferred : preferredFormats) {
        const auto found = std::find_if(formats.begin(), formats.end(), [&](const auto& format) {
            return format.format == preferred &&
                   format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        });
        if (found != formats.end()) {
            return *found;
        }
    }
    return formats.front();
}

[[nodiscard]] auto ChoosePresentMode(const std::vector<VkPresentModeKHR>& modes)
    -> VkPresentModeKHR {
    const auto fifo = std::find(modes.begin(), modes.end(), VK_PRESENT_MODE_FIFO_KHR);
    return fifo != modes.end() ? *fifo : modes.front();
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
    return VkExtent2D{.width = std::clamp(requested.width, capabilities.minImageExtent.width,
                                          capabilities.maxImageExtent.width),
                      .height = std::clamp(requested.height, capabilities.minImageExtent.height,
                                           capabilities.maxImageExtent.height)};
}

[[nodiscard]] auto CreateImageViews(VulkanProbeState& state, VkFormat format) -> Result<void> {
    state.imageViews.reserve(state.images.size());
    for (VkImage image : state.images) {
        VkImageViewCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        createInfo.image = image;
        createInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        createInfo.format = format;
        createInfo.components =
            VkComponentMapping{VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
                               VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY};
        createInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        createInfo.subresourceRange.levelCount = 1;
        createInfo.subresourceRange.layerCount = 1;
        VkImageView imageView = VK_NULL_HANDLE;
        const VkResult result = vkCreateImageView(state.device, &createInfo, nullptr, &imageView);
        if (result != VK_SUCCESS) {
            return Result<void>::Err(MakeVulkanProbeError("vkCreateImageView", result));
        }
        state.imageViews.push_back(imageView);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CreateRenderPass(VulkanProbeState& state, VkFormat format) -> Result<void> {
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

    VkRenderPassCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    createInfo.attachmentCount = 1;
    createInfo.pAttachments = &attachment;
    createInfo.subpassCount = 1;
    createInfo.pSubpasses = &subpass;
    createInfo.dependencyCount = 1;
    createInfo.pDependencies = &dependency;

    const VkResult result =
        vkCreateRenderPass(state.device, &createInfo, nullptr, &state.renderPass);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVulkanProbeError("vkCreateRenderPass", result));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CreateFramebuffers(VulkanProbeState& state) -> Result<void> {
    state.framebuffers.reserve(state.imageViews.size());
    for (VkImageView imageView : state.imageViews) {
        VkFramebufferCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        createInfo.renderPass = state.renderPass;
        createInfo.attachmentCount = 1;
        createInfo.pAttachments = &imageView;
        createInfo.width = state.extent.width;
        createInfo.height = state.extent.height;
        createInfo.layers = 1;
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
        const VkResult result =
            vkCreateFramebuffer(state.device, &createInfo, nullptr, &framebuffer);
        if (result != VK_SUCCESS) {
            return Result<void>::Err(MakeVulkanProbeError("vkCreateFramebuffer", result));
        }
        state.framebuffers.push_back(framebuffer);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CreateCommandResources(VulkanProbeState& state, std::uint32_t queueFamily)
    -> Result<void> {
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = queueFamily;
    VkResult result = vkCreateCommandPool(state.device, &poolInfo, nullptr, &state.commandPool);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVulkanProbeError("vkCreateCommandPool", result));
    }

    VkCommandBufferAllocateInfo allocateInfo{};
    allocateInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocateInfo.commandPool = state.commandPool;
    allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocateInfo.commandBufferCount = 1;
    result = vkAllocateCommandBuffers(state.device, &allocateInfo, &state.commandBuffer);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVulkanProbeError("vkAllocateCommandBuffers", result));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CreateSyncResources(VulkanProbeState& state) -> Result<void> {
    VkSemaphoreCreateInfo semaphoreInfo{};
    semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkResult result =
        vkCreateSemaphore(state.device, &semaphoreInfo, nullptr, &state.imageAvailable);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVulkanProbeError("vkCreateSemaphore(imageAvailable)", result));
    }
    result = vkCreateSemaphore(state.device, &semaphoreInfo, nullptr, &state.renderFinished);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVulkanProbeError("vkCreateSemaphore(renderFinished)", result));
    }

    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    result = vkCreateFence(state.device, &fenceInfo, nullptr, &state.frameFence);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVulkanProbeError("vkCreateFence", result));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto RecordClearCommands(VulkanProbeState& state, std::uint32_t imageIndex,
                                       const std::array<float, 4>& color) -> Result<void> {
    VkResult result = vkResetCommandBuffer(state.commandBuffer, 0);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVulkanProbeError("vkResetCommandBuffer", result));
    }
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    result = vkBeginCommandBuffer(state.commandBuffer, &beginInfo);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVulkanProbeError("vkBeginCommandBuffer", result));
    }

    VkClearValue clearValue{};
    std::copy(color.begin(), color.end(), clearValue.color.float32);
    VkRenderPassBeginInfo renderPassInfo{};
    renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    renderPassInfo.renderPass = state.renderPass;
    renderPassInfo.framebuffer = state.framebuffers[imageIndex];
    renderPassInfo.renderArea.extent = state.extent;
    renderPassInfo.clearValueCount = 1;
    renderPassInfo.pClearValues = &clearValue;
    vkCmdBeginRenderPass(state.commandBuffer, &renderPassInfo, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdEndRenderPass(state.commandBuffer);

    result = vkEndCommandBuffer(state.commandBuffer);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVulkanProbeError("vkEndCommandBuffer", result));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto IsPresentedResult(VkResult result) noexcept -> bool {
    return result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR;
}

} // namespace

struct VulkanHandoffProbe::State final : VulkanProbeState {};

VulkanHandoffProbe::VulkanHandoffProbe(std::unique_ptr<State> state) : state_(std::move(state)) {}

VulkanHandoffProbe::VulkanHandoffProbe(VulkanHandoffProbe&&) noexcept = default;

auto VulkanHandoffProbe::operator=(VulkanHandoffProbe&&) noexcept -> VulkanHandoffProbe& = default;

VulkanHandoffProbe::~VulkanHandoffProbe() = default;

auto VulkanHandoffProbe::Create(SDL_Window* window, PixelExtent requestedExtent,
                                bool enableValidation) -> Result<VulkanHandoffProbe> {
    if (window == nullptr || requestedExtent.width == 0 || requestedExtent.height == 0) {
        return Result<VulkanHandoffProbe>::Err(
            ErrorCode::InvalidData,
            "Vulkan handoff probe requires a valid SDL window and non-zero extent",
            ErrorSubsystem::Rendering);
    }

    auto state = std::make_unique<State>();
    auto loaderVersion = QueryLoaderVersion();
    if (loaderVersion.IsErr()) {
        return Result<VulkanHandoffProbe>::Err(std::move(loaderVersion).TakeError());
    }

    std::uint32_t sdlExtensionCount = 0;
    const char* const* sdlExtensions = SDL_Vulkan_GetInstanceExtensions(&sdlExtensionCount);
    if (sdlExtensions == nullptr || sdlExtensionCount == 0) {
        return Result<VulkanHandoffProbe>::Err(
            MakeSdlVulkanError("SDL_Vulkan_GetInstanceExtensions"));
    }

    auto availableExtensions = EnumerateInstanceExtensions();
    if (availableExtensions.IsErr()) {
        return Result<VulkanHandoffProbe>::Err(std::move(availableExtensions).TakeError());
    }
    std::vector<const char*> enabledExtensions(sdlExtensions, sdlExtensions + sdlExtensionCount);
    for (const char* extension : enabledExtensions) {
        if (!HasNamedProperty(availableExtensions.Unwrap(), extension)) {
            return Result<VulkanHandoffProbe>::Err(
                ErrorCode::BackendFailure,
                std::string("required SDL Vulkan instance extension is unavailable: ") + extension,
                ErrorSubsystem::Rendering);
        }
    }

    std::vector<const char*> enabledLayers;
    if (enableValidation) {
        auto availableLayers = EnumerateInstanceLayers();
        if (availableLayers.IsErr()) {
            return Result<VulkanHandoffProbe>::Err(std::move(availableLayers).TakeError());
        }
        if (!HasNamedProperty(availableLayers.Unwrap(), kValidationLayer)) {
            return Result<VulkanHandoffProbe>::Err(
                ErrorCode::BackendFailure,
                "Vulkan validation was requested but VK_LAYER_KHRONOS_validation is unavailable",
                ErrorSubsystem::Rendering);
        }
        if (!HasNamedProperty(availableExtensions.Unwrap(), VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
            return Result<VulkanHandoffProbe>::Err(
                ErrorCode::BackendFailure,
                "Vulkan validation was requested but VK_EXT_debug_utils is unavailable",
                ErrorSubsystem::Rendering);
        }
        enabledLayers.push_back(kValidationLayer);
        if (std::find_if(enabledExtensions.begin(), enabledExtensions.end(), [](const char* name) {
                return std::strcmp(name, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0;
            }) == enabledExtensions.end()) {
            enabledExtensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        }
    }
    std::vector<std::string> enabledInstanceExtensionNames = CopyNames(enabledExtensions);
    std::vector<std::string> enabledLayerNames = CopyNames(enabledLayers);

    VkApplicationInfo applicationInfo{};
    applicationInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    applicationInfo.pApplicationName = "Duct Startup Handoff Probe";
    applicationInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    applicationInfo.pEngineName = "Duct Engine S1-0";
    applicationInfo.engineVersion = VK_MAKE_VERSION(1, 0, 0);
    applicationInfo.apiVersion = VK_API_VERSION_1_3;

    VkDebugUtilsMessengerCreateInfoEXT debugCreateInfo =
        MakeDebugMessengerCreateInfo(state->validationSink);
    VkInstanceCreateInfo instanceInfo{};
    instanceInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instanceInfo.pNext = enableValidation ? &debugCreateInfo : nullptr;
    instanceInfo.pApplicationInfo = &applicationInfo;
    instanceInfo.enabledExtensionCount = static_cast<std::uint32_t>(enabledExtensions.size());
    instanceInfo.ppEnabledExtensionNames = enabledExtensions.data();
    instanceInfo.enabledLayerCount = static_cast<std::uint32_t>(enabledLayers.size());
    instanceInfo.ppEnabledLayerNames = enabledLayers.data();
    VkResult result = vkCreateInstance(&instanceInfo, nullptr, &state->instance);
    if (result != VK_SUCCESS) {
        return Result<VulkanHandoffProbe>::Err(MakeVulkanProbeError("vkCreateInstance", result));
    }

    if (enableValidation) {
        auto createMessenger = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(state->instance, "vkCreateDebugUtilsMessengerEXT"));
        if (createMessenger == nullptr) {
            return Result<VulkanHandoffProbe>::Err(
                ErrorCode::BackendFailure,
                "vkCreateDebugUtilsMessengerEXT entry point is unavailable",
                ErrorSubsystem::Rendering);
        }
        result =
            createMessenger(state->instance, &debugCreateInfo, nullptr, &state->debugMessenger);
        if (result != VK_SUCCESS) {
            return Result<VulkanHandoffProbe>::Err(
                MakeVulkanProbeError("vkCreateDebugUtilsMessengerEXT", result));
        }
    }

    if (!SDL_Vulkan_CreateSurface(window, state->instance, nullptr, &state->surface)) {
        return Result<VulkanHandoffProbe>::Err(MakeSdlVulkanError("SDL_Vulkan_CreateSurface"));
    }

    auto candidateResult = SelectPhysicalDevice(state->instance, state->surface);
    if (candidateResult.IsErr()) {
        return Result<VulkanHandoffProbe>::Err(std::move(candidateResult).TakeError());
    }
    const PhysicalDeviceCandidate candidate = candidateResult.Unwrap();
    state->physicalDevice = candidate.device;

    const float queuePriority = 1.0F;
    const std::set<std::uint32_t> uniqueQueueFamilies = {candidate.queues.graphics,
                                                         candidate.queues.present};
    std::vector<VkDeviceQueueCreateInfo> queueInfos;
    queueInfos.reserve(uniqueQueueFamilies.size());
    for (std::uint32_t queueFamily : uniqueQueueFamilies) {
        VkDeviceQueueCreateInfo queueInfo{};
        queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queueInfo.queueFamilyIndex = queueFamily;
        queueInfo.queueCount = 1;
        queueInfo.pQueuePriorities = &queuePriority;
        queueInfos.push_back(queueInfo);
    }

    std::vector<const char*> deviceExtensions = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    std::vector<std::string> enabledDeviceExtensionNames = CopyNames(deviceExtensions);
    VkDeviceCreateInfo deviceInfo{};
    deviceInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    deviceInfo.queueCreateInfoCount = static_cast<std::uint32_t>(queueInfos.size());
    deviceInfo.pQueueCreateInfos = queueInfos.data();
    deviceInfo.enabledExtensionCount = static_cast<std::uint32_t>(deviceExtensions.size());
    deviceInfo.ppEnabledExtensionNames = deviceExtensions.data();
    deviceInfo.pEnabledFeatures = nullptr;
    result = vkCreateDevice(state->physicalDevice, &deviceInfo, nullptr, &state->device);
    if (result != VK_SUCCESS) {
        return Result<VulkanHandoffProbe>::Err(MakeVulkanProbeError("vkCreateDevice", result));
    }
    vkGetDeviceQueue(state->device, candidate.queues.graphics, 0, &state->graphicsQueue);
    vkGetDeviceQueue(state->device, candidate.queues.present, 0, &state->presentQueue);

    VkSurfaceCapabilitiesKHR capabilities{};
    result = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(state->physicalDevice, state->surface,
                                                       &capabilities);
    if (result != VK_SUCCESS) {
        return Result<VulkanHandoffProbe>::Err(
            MakeVulkanProbeError("vkGetPhysicalDeviceSurfaceCapabilitiesKHR", result));
    }
    if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) == 0) {
        return Result<VulkanHandoffProbe>::Err(
            ErrorCode::SwapchainCreationFailed,
            "Vulkan surface does not support color-attachment swapchain images",
            ErrorSubsystem::Rendering);
    }
    auto formatsResult = QuerySurfaceFormats(state->physicalDevice, state->surface);
    if (formatsResult.IsErr()) {
        return Result<VulkanHandoffProbe>::Err(std::move(formatsResult).TakeError());
    }
    auto modesResult = QueryPresentModes(state->physicalDevice, state->surface);
    if (modesResult.IsErr()) {
        return Result<VulkanHandoffProbe>::Err(std::move(modesResult).TakeError());
    }
    const VkSurfaceFormatKHR surfaceFormat = ChooseSurfaceFormat(formatsResult.Unwrap());
    const VkPresentModeKHR presentMode = ChoosePresentMode(modesResult.Unwrap());
    state->extent = ChooseExtent(capabilities, requestedExtent);
    if (state->extent.width == 0 || state->extent.height == 0) {
        return Result<VulkanHandoffProbe>::Err(ErrorCode::SwapchainCreationFailed,
                                               "Vulkan hidden surface resolved to zero extent",
                                               ErrorSubsystem::Rendering);
    }

    std::uint32_t imageCount = capabilities.minImageCount + 1;
    if (capabilities.maxImageCount > 0) {
        imageCount = std::min(imageCount, capabilities.maxImageCount);
    }
    std::array<std::uint32_t, 2> queueFamilyIndices = {candidate.queues.graphics,
                                                       candidate.queues.present};
    VkSwapchainCreateInfoKHR swapchainInfo{};
    swapchainInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    swapchainInfo.surface = state->surface;
    swapchainInfo.minImageCount = imageCount;
    swapchainInfo.imageFormat = surfaceFormat.format;
    swapchainInfo.imageColorSpace = surfaceFormat.colorSpace;
    swapchainInfo.imageExtent = state->extent;
    swapchainInfo.imageArrayLayers = 1;
    swapchainInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (candidate.queues.graphics != candidate.queues.present) {
        swapchainInfo.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        swapchainInfo.queueFamilyIndexCount = 2;
        swapchainInfo.pQueueFamilyIndices = queueFamilyIndices.data();
    } else {
        swapchainInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }
    swapchainInfo.preTransform = capabilities.currentTransform;
    swapchainInfo.compositeAlpha = ChooseCompositeAlpha(capabilities.supportedCompositeAlpha);
    swapchainInfo.presentMode = presentMode;
    swapchainInfo.clipped = VK_TRUE;
    result = vkCreateSwapchainKHR(state->device, &swapchainInfo, nullptr, &state->swapchain);
    if (result != VK_SUCCESS) {
        return Result<VulkanHandoffProbe>::Err(MakeVulkanProbeError(
            "vkCreateSwapchainKHR(hidden)", result, ErrorCode::SwapchainCreationFailed));
    }

    std::uint32_t actualImageCount = 0;
    result = vkGetSwapchainImagesKHR(state->device, state->swapchain, &actualImageCount, nullptr);
    if (result != VK_SUCCESS || actualImageCount == 0) {
        return Result<VulkanHandoffProbe>::Err(
            result != VK_SUCCESS
                ? MakeVulkanProbeError("vkGetSwapchainImagesKHR(count)", result)
                : Error(ErrorCode::SwapchainCreationFailed,
                        "Vulkan hidden swapchain exposed zero images", ErrorSubsystem::Rendering));
    }
    state->images.resize(actualImageCount);
    result = vkGetSwapchainImagesKHR(state->device, state->swapchain, &actualImageCount,
                                     state->images.data());
    if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
        return Result<VulkanHandoffProbe>::Err(
            MakeVulkanProbeError("vkGetSwapchainImagesKHR(data)", result));
    }
    state->images.resize(actualImageCount);

    auto imageViewsResult = CreateImageViews(*state, surfaceFormat.format);
    if (imageViewsResult.IsErr()) {
        return Result<VulkanHandoffProbe>::Err(std::move(imageViewsResult).TakeError());
    }
    auto renderPassResult = CreateRenderPass(*state, surfaceFormat.format);
    if (renderPassResult.IsErr()) {
        return Result<VulkanHandoffProbe>::Err(std::move(renderPassResult).TakeError());
    }
    auto framebufferResult = CreateFramebuffers(*state);
    if (framebufferResult.IsErr()) {
        return Result<VulkanHandoffProbe>::Err(std::move(framebufferResult).TakeError());
    }
    auto commandResult = CreateCommandResources(*state, candidate.queues.graphics);
    if (commandResult.IsErr()) {
        return Result<VulkanHandoffProbe>::Err(std::move(commandResult).TakeError());
    }
    auto syncResult = CreateSyncResources(*state);
    if (syncResult.IsErr()) {
        return Result<VulkanHandoffProbe>::Err(std::move(syncResult).TakeError());
    }

    state->environment = VulkanEnvironmentSnapshot{
        .deviceName = candidate.properties.deviceName,
        .driverName = {},
        .driverInfo = {},
        .enabledInstanceExtensions = std::move(enabledInstanceExtensionNames),
        .enabledDeviceExtensions = std::move(enabledDeviceExtensionNames),
        .enabledLayers = std::move(enabledLayerNames),
        .vendorId = candidate.properties.vendorID,
        .deviceId = candidate.properties.deviceID,
        .driverVersion = candidate.properties.driverVersion,
        .driverId = 0,
        .requestedApiVersion = VK_API_VERSION_1_3,
        .deviceApiVersion = candidate.properties.apiVersion,
        .loaderApiVersion = loaderVersion.Unwrap(),
        .headerApiVersion = VK_HEADER_VERSION_COMPLETE,
        .graphicsQueueFamily = candidate.queues.graphics,
        .presentQueueFamily = candidate.queues.present,
        .imageCount = actualImageCount,
        .enabledCoreFeatureCount = 0,
        .deviceType = candidate.properties.deviceType,
        .surfaceFormat = surfaceFormat.format,
        .colorSpace = surfaceFormat.colorSpace,
        .presentMode = presentMode,
        .validationEnabled = enableValidation};
    VkPhysicalDeviceDriverProperties driverProperties{};
    driverProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
    VkPhysicalDeviceProperties2 properties2{};
    properties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    properties2.pNext = &driverProperties;
    vkGetPhysicalDeviceProperties2(state->physicalDevice, &properties2);
    state->environment.driverName = driverProperties.driverName;
    state->environment.driverInfo = driverProperties.driverInfo;
    state->environment.driverId = static_cast<std::uint32_t>(driverProperties.driverID);
    return Result<VulkanHandoffProbe>::Ok(VulkanHandoffProbe{std::move(state)});
}

auto VulkanHandoffProbe::PresentClearFrame(const std::array<float, 4>& color)
    -> Result<VulkanPresentObservation> {
    if (state_ == nullptr) {
        return Result<VulkanPresentObservation>::Err(ErrorCode::NotInitialized,
                                                     "Vulkan handoff probe is not initialized",
                                                     ErrorSubsystem::Rendering);
    }

    VulkanPresentObservation observation{.presentedExtent = Extent(),
                                         .surfaceIdentity = SurfaceIdentity(),
                                         .swapchainIdentity = SwapchainIdentity(),
                                         .surfaceGeneration = SurfaceGeneration()};

    VkResult result = vkWaitForFences(state_->device, 1, &state_->frameFence, VK_TRUE, UINT64_MAX);
    if (result != VK_SUCCESS) {
        return Result<VulkanPresentObservation>::Err(
            MakeVulkanProbeError("vkWaitForFences", result));
    }
    observation.acquireResult =
        vkAcquireNextImageKHR(state_->device, state_->swapchain, UINT64_MAX, state_->imageAvailable,
                              VK_NULL_HANDLE, &observation.imageIndex);
    if (observation.acquireResult == VK_ERROR_OUT_OF_DATE_KHR) {
        observation.disposition = VulkanPresentDisposition::NotPresentedOutOfDate;
        return Result<VulkanPresentObservation>::Ok(observation);
    }
    if (!IsPresentedResult(observation.acquireResult)) {
        return Result<VulkanPresentObservation>::Err(
            MakeVulkanProbeError("vkAcquireNextImageKHR", observation.acquireResult));
    }
    if (observation.imageIndex >= state_->framebuffers.size()) {
        return Result<VulkanPresentObservation>::Err(
            ErrorCode::InvalidState, "Vulkan acquired image index is outside framebuffer set",
            ErrorSubsystem::Rendering);
    }

    auto recordResult = RecordClearCommands(*state_, observation.imageIndex, color);
    if (recordResult.IsErr()) {
        return Result<VulkanPresentObservation>::Err(std::move(recordResult).TakeError());
    }

    result = vkResetFences(state_->device, 1, &state_->frameFence);
    if (result != VK_SUCCESS) {
        return Result<VulkanPresentObservation>::Err(MakeVulkanProbeError("vkResetFences", result));
    }

    const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = &state_->imageAvailable;
    submitInfo.pWaitDstStageMask = &waitStage;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &state_->commandBuffer;
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = &state_->renderFinished;
    result = vkQueueSubmit(state_->graphicsQueue, 1, &submitInfo, state_->frameFence);
    if (result != VK_SUCCESS) {
        return Result<VulkanPresentObservation>::Err(MakeVulkanProbeError("vkQueueSubmit", result));
    }

    observation.swapchainPresentResult = VK_SUCCESS;
    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = &state_->renderFinished;
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &state_->swapchain;
    presentInfo.pImageIndices = &observation.imageIndex;
    presentInfo.pResults = &observation.swapchainPresentResult;
    observation.queuePresentResult = vkQueuePresentKHR(state_->presentQueue, &presentInfo);
    observation.queueIdleResult = vkQueueWaitIdle(state_->presentQueue);
    if (observation.queueIdleResult != VK_SUCCESS) {
        return Result<VulkanPresentObservation>::Err(
            MakeVulkanProbeError("vkQueueWaitIdle(present)", observation.queueIdleResult));
    }

    if (observation.queuePresentResult == VK_ERROR_OUT_OF_DATE_KHR ||
        observation.swapchainPresentResult == VK_ERROR_OUT_OF_DATE_KHR) {
        observation.disposition = VulkanPresentDisposition::NotPresentedOutOfDate;
        return Result<VulkanPresentObservation>::Ok(observation);
    }
    if (!IsPresentedResult(observation.queuePresentResult)) {
        return Result<VulkanPresentObservation>::Err(
            MakeVulkanProbeError("vkQueuePresentKHR", observation.queuePresentResult));
    }
    if (!IsPresentedResult(observation.swapchainPresentResult)) {
        return Result<VulkanPresentObservation>::Err(MakeVulkanProbeError(
            "vkQueuePresentKHR(pResults)", observation.swapchainPresentResult));
    }

    observation.disposition = observation.acquireResult == VK_SUBOPTIMAL_KHR ||
                                      observation.queuePresentResult == VK_SUBOPTIMAL_KHR ||
                                      observation.swapchainPresentResult == VK_SUBOPTIMAL_KHR
                                  ? VulkanPresentDisposition::PresentedSuboptimal
                                  : VulkanPresentDisposition::Presented;
    return Result<VulkanPresentObservation>::Ok(observation);
}

auto VulkanHandoffProbe::Environment() const noexcept -> const VulkanEnvironmentSnapshot& {
    return state_->environment;
}

auto VulkanHandoffProbe::Extent() const noexcept -> PixelExtent {
    return PixelExtent{.width = state_->extent.width, .height = state_->extent.height};
}

auto VulkanHandoffProbe::SurfaceIdentity() const noexcept -> std::uint64_t {
    return HandleIdentity(state_->surface);
}

auto VulkanHandoffProbe::SwapchainIdentity() const noexcept -> std::uint64_t {
    return HandleIdentity(state_->swapchain);
}

auto VulkanHandoffProbe::SurfaceGeneration() const noexcept -> std::uint64_t {
    return state_->surfaceGeneration;
}

auto VulkanHandoffProbe::CopyValidationMessages() const -> std::vector<VulkanValidationMessage> {
    std::scoped_lock lock(state_->validationSink.mutex);
    return state_->validationSink.messages;
}

auto VulkanHandoffProbe::ValidationErrorCount() const -> std::uint32_t {
    std::scoped_lock lock(state_->validationSink.mutex);
    return static_cast<std::uint32_t>(std::count_if(
        state_->validationSink.messages.begin(), state_->validationSink.messages.end(),
        [](const VulkanValidationMessage& message) {
            return (message.severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0;
        }));
}

auto VulkanHandoffProbe::ValidationWarningCount() const -> std::uint32_t {
    std::scoped_lock lock(state_->validationSink.mutex);
    return static_cast<std::uint32_t>(std::count_if(
        state_->validationSink.messages.begin(), state_->validationSink.messages.end(),
        [](const VulkanValidationMessage& message) {
            return (message.severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) != 0;
        }));
}

auto VulkanResultName(VkResult result) noexcept -> const char* {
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
    case VK_ERROR_MEMORY_MAP_FAILED:
        return "VK_ERROR_MEMORY_MAP_FAILED";
    case VK_ERROR_LAYER_NOT_PRESENT:
        return "VK_ERROR_LAYER_NOT_PRESENT";
    case VK_ERROR_EXTENSION_NOT_PRESENT:
        return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_FEATURE_NOT_PRESENT:
        return "VK_ERROR_FEATURE_NOT_PRESENT";
    case VK_ERROR_INCOMPATIBLE_DRIVER:
        return "VK_ERROR_INCOMPATIBLE_DRIVER";
    case VK_ERROR_TOO_MANY_OBJECTS:
        return "VK_ERROR_TOO_MANY_OBJECTS";
    case VK_ERROR_FORMAT_NOT_SUPPORTED:
        return "VK_ERROR_FORMAT_NOT_SUPPORTED";
    case VK_ERROR_FRAGMENTED_POOL:
        return "VK_ERROR_FRAGMENTED_POOL";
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

auto VulkanPresentDispositionName(VulkanPresentDisposition disposition) noexcept -> const char* {
    switch (disposition) {
    case VulkanPresentDisposition::Presented:
        return "presented";
    case VulkanPresentDisposition::PresentedSuboptimal:
        return "presented-suboptimal";
    case VulkanPresentDisposition::NotPresentedOutOfDate:
        return "not-presented-out-of-date";
    }
    return "unknown";
}

auto VulkanVersionText(std::uint32_t version) -> std::string {
    return std::to_string(VK_API_VERSION_MAJOR(version)) + "." +
           std::to_string(VK_API_VERSION_MINOR(version)) + "." +
           std::to_string(VK_API_VERSION_PATCH(version));
}

auto VulkanDeviceTypeName(VkPhysicalDeviceType type) noexcept -> const char* {
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_OTHER:
        return "other";
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
        return "integrated";
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
        return "discrete";
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
        return "virtual";
    case VK_PHYSICAL_DEVICE_TYPE_CPU:
        return "cpu";
    default:
        return "unknown";
    }
}

auto VulkanPresentModeName(VkPresentModeKHR mode) noexcept -> const char* {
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

auto VulkanValidationSeverityName(VkDebugUtilsMessageSeverityFlagBitsEXT severity) noexcept -> const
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

} // namespace duct::startup_handoff_probe
