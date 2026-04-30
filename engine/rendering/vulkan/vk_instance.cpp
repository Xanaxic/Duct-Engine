#include "vk_instance.h"
#include "vk_common.h"
#include "vk_debug.h"

#include "engine/core/core.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <vector>

namespace duct::rhi::vulkan {

// ── VulkanInstance::Impl ─────────────────────────────────────────

struct VulkanInstance::Impl {
    std::unique_ptr<VulkanDebugMessenger> debugMessenger_;
};

// ── VulkanInstance ───────────────────────────────────────────────

VulkanInstance::VulkanInstance() noexcept = default;

VulkanInstance::VulkanInstance(VkInstance instance, std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)), instance_(instance) {}

VulkanInstance::VulkanInstance(VulkanInstance&& other) noexcept
    : impl_(std::move(other.impl_)), instance_(other.instance_) {
    other.instance_ = VK_NULL_HANDLE;
}

auto VulkanInstance::operator=(VulkanInstance&& other) noexcept -> VulkanInstance& {
    if (this != &other) {
        impl_ = std::move(other.impl_);
        instance_ = other.instance_;
        other.instance_ = VK_NULL_HANDLE;
    }
    return *this;
}

VulkanInstance::~VulkanInstance() {
    if (instance_ != VK_NULL_HANDLE) {
        // Destroy debug messenger before instance.
        impl_.reset();
        vkDestroyInstance(instance_, nullptr);
        instance_ = VK_NULL_HANDLE;
    }
}

// ── Helper: check validation layer availability ─────────────────

static auto CheckValidationLayerSupport() -> bool {
    std::uint32_t layerCount = 0;
    vkEnumerateInstanceLayerProperties(&layerCount, nullptr);

    std::vector<VkLayerProperties> availableLayers(layerCount);
    vkEnumerateInstanceLayerProperties(&layerCount, availableLayers.data());

    for (const auto& layer : availableLayers) {
        if (std::string_view(layer.layerName) == "VK_LAYER_KHRONOS_validation") {
            return true;
        }
    }
    return false;
}

// ── VulkanInstance::Create ───────────────────────────────────────

auto VulkanInstance::Create(const char* appName, bool enableValidation, bool enableDebugMessenger,
                            const std::vector<const char*>& extraExtensions)
    -> Result<VulkanInstance> {
    using namespace std::string_view_literals;

    // ── Application info ─────────────────────────────────────────
    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = appName;
    appInfo.applicationVersion = VK_MAKE_VERSION(0, 1, 0);
    appInfo.pEngineName = "Duct Engine";
    appInfo.engineVersion = VK_MAKE_VERSION(0, 1, 0);
    appInfo.apiVersion = VK_API_VERSION_1_3;

    // ── Layers ───────────────────────────────────────────────────
    std::vector<const char*> layers;
    const bool validationAvailable = enableValidation && CheckValidationLayerSupport();
    if (validationAvailable) {
        layers.push_back("VK_LAYER_KHRONOS_validation");
        DUCT_LOG_INFO(log::Category{"Vulkan"}, "Validation layers enabled");
    } else if (enableValidation) {
        DUCT_LOG_WARN(log::Category{"Vulkan"}, "Validation layers requested but not available");
    }

    // ── Extensions ───────────────────────────────────────────────
    std::vector<const char*> extensions = extraExtensions;

    if (enableDebugMessenger) {
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }

#if defined(DUCT_DEBUG)
    // In debug builds, always try to add debug utils
    if (!enableDebugMessenger) {
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }
#endif

    // ── Create instance ──────────────────────────────────────────
    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;

    // Chain debug messenger create info if we added the extension.
    VkDebugUtilsMessengerCreateInfoEXT debugCreateInfo{};
    const bool hasDebugExt = std::find(extensions.begin(), extensions.end(),
                                       VK_EXT_DEBUG_UTILS_EXTENSION_NAME) != extensions.end();

    if (hasDebugExt) {
        debugCreateInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
        debugCreateInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                          VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        debugCreateInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                                      VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                      VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        debugCreateInfo.pfnUserCallback = VulkanDebugMessenger::DebugCallback;
        debugCreateInfo.pUserData = nullptr;

        createInfo.pNext = &debugCreateInfo;
    }

    createInfo.enabledLayerCount = static_cast<std::uint32_t>(layers.size());
    createInfo.ppEnabledLayerNames = layers.data();
    createInfo.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    createInfo.ppEnabledExtensionNames = extensions.data();

    VkInstance instance = VK_NULL_HANDLE;
    const VkResult result = vkCreateInstance(&createInfo, nullptr, &instance);
    if (result != VK_SUCCESS) {
        return Result<VulkanInstance>::Err(VkResultToErrorCode(result),
                                           BuildVkErrorMessage("vkCreateInstance", result));
    }

    // ── Create debug messenger ───────────────────────────────────
    auto impl = std::make_unique<Impl>();
    if (enableDebugMessenger && hasDebugExt) {
        auto debugMessenger =
            VulkanDebugMessenger::Create(instance,
                                         VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                             VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
                                         VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                                             VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                             VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT);
        if (debugMessenger.IsOk()) {
            impl->debugMessenger_ = std::move(debugMessenger).Unwrap();
        } else {
            DUCT_LOG_WARN(log::Category{"Vulkan"}, "Debug messenger disabled: %.*s",
                          static_cast<int>(debugMessenger.GetMessage().size()),
                          debugMessenger.GetMessage().data());
        }
    }

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Vulkan 1.3 instance created");
    return Result<VulkanInstance>::Ok(VulkanInstance(instance, std::move(impl)));
}

} // namespace duct::rhi::vulkan
