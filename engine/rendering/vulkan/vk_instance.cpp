#include "vk_instance.h"
#include "vk_common.h"
#include "vk_debug.h"

#include "engine/core/core.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace duct::rhi::vulkan {

// ── VulkanInstance::Impl ─────────────────────────────────────────

struct VulkanInstance::Impl {
    std::shared_ptr<detail::RhiValidationDiagnosticsCollector> validationDiagnostics_;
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
        Reset();
        impl_ = std::move(other.impl_);
        instance_ = other.instance_;
        other.instance_ = VK_NULL_HANDLE;
    }
    return *this;
}

VulkanInstance::~VulkanInstance() {
    Reset();
}

void VulkanInstance::Reset() noexcept {
    if (instance_ != VK_NULL_HANDLE) {
        // Destroy debug messenger before instance.
        if (impl_) {
            impl_->debugMessenger_.reset();
        }
        vkDestroyInstance(instance_, nullptr);
        instance_ = VK_NULL_HANDLE;
    }
    if (impl_ && impl_->validationDiagnostics_) {
        impl_->validationDiagnostics_->Finalize();
    }
    impl_.reset();
}

// ── Helper: check validation layer availability ─────────────────

static auto CheckValidationLayerSupport() -> Result<bool> {
    std::uint32_t layerCount = 0;
    VkResult result = vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
    if (result != VK_SUCCESS) {
        return Result<bool>::Err(MakeVkError("vkEnumerateInstanceLayerProperties(count)", result));
    }

    std::vector<VkLayerProperties> availableLayers(layerCount);
    result = vkEnumerateInstanceLayerProperties(&layerCount, availableLayers.data());
    if (result != VK_SUCCESS) {
        return Result<bool>::Err(
            MakeVkError("vkEnumerateInstanceLayerProperties(properties)", result));
    }

    for (const auto& layer : availableLayers) {
        if (std::string_view(layer.layerName) == "VK_LAYER_KHRONOS_validation") {
            return Result<bool>::Ok(true);
        }
    }
    return Result<bool>::Ok(false);
}

static auto CheckInstanceExtensionSupport(std::string_view extensionName) -> Result<bool> {
    std::uint32_t extensionCount = 0;
    VkResult result = vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount, nullptr);
    if (result != VK_SUCCESS) {
        return Result<bool>::Err(
            MakeVkError("vkEnumerateInstanceExtensionProperties(count)", result));
    }

    std::vector<VkExtensionProperties> availableExtensions(extensionCount);
    result = vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount,
                                                    availableExtensions.data());
    if (result != VK_SUCCESS) {
        return Result<bool>::Err(
            MakeVkError("vkEnumerateInstanceExtensionProperties(properties)", result));
    }

    return Result<bool>::Ok(std::any_of(availableExtensions.begin(), availableExtensions.end(),
                                        [extensionName](const VkExtensionProperties& extension) {
                                            return std::string_view(extension.extensionName) ==
                                                   extensionName;
                                        }));
}

// ── VulkanInstance::Create ───────────────────────────────────────

auto VulkanInstance::Create(const char* appName, RHIValidationPolicy validationPolicy,
                            bool enableDebugLabels, const std::vector<const char*>& extraExtensions)
    -> Result<VulkanInstance> {
    auto diagnostics = std::make_shared<detail::RhiValidationDiagnosticsCollector>(
        Backend::Vulkan, validationPolicy);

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
    bool validationLayerAvailable = false;
    if (validationPolicy != RHIValidationPolicy::Disabled) {
        auto validationLayerSupport = CheckValidationLayerSupport();
        if (validationLayerSupport.IsErr()) {
            return Result<VulkanInstance>::Err(std::move(validationLayerSupport).TakeError());
        }
        validationLayerAvailable = validationLayerSupport.Unwrap();
    }

    bool debugUtilsAvailable = false;
    if (validationPolicy != RHIValidationPolicy::Disabled || enableDebugLabels) {
        auto debugUtilsSupport = CheckInstanceExtensionSupport(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        if (debugUtilsSupport.IsErr()) {
            return Result<VulkanInstance>::Err(std::move(debugUtilsSupport).TakeError());
        }
        debugUtilsAvailable = debugUtilsSupport.Unwrap();
    }
    auto activationResult = ResolveVulkanValidationActivation(
        validationPolicy, VulkanValidationAvailability{
                              .validationLayer = validationLayerAvailable,
                              .debugUtils = debugUtilsAvailable,
                          });
    if (activationResult.IsErr()) {
        return Result<VulkanInstance>::Err(std::move(activationResult).TakeError());
    }
    const VulkanValidationActivation activation = activationResult.Unwrap();

    if (activation.validationLayer) {
        layers.push_back("VK_LAYER_KHRONOS_validation");
        DUCT_LOG_INFO(log::Category{"Vulkan"}, "Validation layers enabled");
    } else if (validationPolicy == RHIValidationPolicy::Optional) {
        DUCT_LOG_WARN(log::Category{"Vulkan"}, "Validation layers requested but not available");
    }
    if (validationPolicy == RHIValidationPolicy::Optional && !activation.debugUtils) {
        DUCT_LOG_WARN(log::Category{"Vulkan"},
                      "Vulkan validation debug utils and persistent messenger requested but not "
                      "available");
    }

    // ── Extensions ───────────────────────────────────────────────
    std::vector<const char*> extensions = extraExtensions;
    const auto addExtension = [&extensions](const char* requested) {
        const auto found =
            std::find_if(extensions.begin(), extensions.end(), [requested](const char* enabled) {
                return enabled != nullptr && std::strcmp(enabled, requested) == 0;
            });
        if (found == extensions.end()) {
            extensions.push_back(requested);
        }
    };

    if (enableDebugLabels && !debugUtilsAvailable) {
        return Result<VulkanInstance>::Err(
            ErrorCode::BackendFailure,
            "Vulkan debug labels requested but VK_EXT_debug_utils is unavailable",
            ErrorSubsystem::Rendering);
    }

    if (activation.debugUtils || enableDebugLabels) {
        addExtension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }

    // ── Create instance ──────────────────────────────────────────
    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;

    // Chain debug messenger create info if we added the extension.
    VkDebugUtilsMessengerCreateInfoEXT debugCreateInfo{};
    const bool hasDebugExt =
        std::any_of(extensions.begin(), extensions.end(), [](const char* extension) {
            return extension != nullptr &&
                   std::strcmp(extension, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0;
        });

    if (activation.persistentMessenger) {
        debugCreateInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
        debugCreateInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                          VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        debugCreateInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                                      VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                      VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        debugCreateInfo.pfnUserCallback = VulkanDebugMessenger::DebugCallback;
        debugCreateInfo.pUserData = diagnostics.get();

        createInfo.pNext = &debugCreateInfo;
    }

    createInfo.enabledLayerCount = static_cast<std::uint32_t>(layers.size());
    createInfo.ppEnabledLayerNames = layers.data();
    createInfo.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    createInfo.ppEnabledExtensionNames = extensions.data();

    VkInstance instance = VK_NULL_HANDLE;
    const VkResult result = vkCreateInstance(&createInfo, nullptr, &instance);
    if (result != VK_SUCCESS) {
        return Result<VulkanInstance>::Err(MakeVkError("vkCreateInstance", result));
    }

    // ── Create debug messenger ───────────────────────────────────
    auto impl = std::make_unique<Impl>();
    impl->validationDiagnostics_ = diagnostics;
    if (activation.validationLayer) {
        diagnostics->SetFacilityActive(RhiValidationFacility::VulkanValidationLayer);
    }
    if (hasDebugExt) {
        diagnostics->SetFacilityActive(RhiValidationFacility::VulkanDebugUtils);
    }
    if (activation.persistentMessenger) {
        auto debugMessenger =
            VulkanDebugMessenger::Create(instance,
                                         VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                             VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
                                         VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                                             VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                             VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
                                         diagnostics);
        if (debugMessenger.IsOk()) {
            impl->debugMessenger_ = std::move(debugMessenger).Unwrap();
            diagnostics->SetFacilityActive(RhiValidationFacility::VulkanDebugMessenger);
        } else if (validationPolicy == RHIValidationPolicy::Required) {
            Error error = std::move(debugMessenger).TakeError();
            vkDestroyInstance(instance, nullptr);
            diagnostics->Finalize();
            return Result<VulkanInstance>::Err(std::move(error));
        } else {
            DUCT_LOG_WARN(log::Category{"Vulkan"}, "Debug messenger disabled: %.*s",
                          static_cast<int>(debugMessenger.GetError().Message().size()),
                          debugMessenger.GetError().Message().data());
        }
    }

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Vulkan 1.3 instance created");
    return Result<VulkanInstance>::Ok(VulkanInstance(instance, std::move(impl)));
}

auto VulkanInstance::GetValidationDiagnostics() const noexcept -> RhiValidationDiagnosticsHandle {
    return impl_ ? impl_->validationDiagnostics_ : RhiValidationDiagnosticsHandle{};
}

} // namespace duct::rhi::vulkan
