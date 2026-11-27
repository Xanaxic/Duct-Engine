#include "engine/rendering/vulkan/vk_debug_internal.h"

#include "engine/core/log/log.h"
#include "engine/rendering/vulkan/vk_common.h"

#include <cstdio>

namespace duct::rhi::vulkan {

auto ResolveValidationActivation(ValidationPolicy policy, ValidationAvailability availability)
    -> Result<ValidationActivation> {
    if (policy == ValidationPolicy::Disabled) {
        return Result<ValidationActivation>::Ok({});
    }

    if (policy == ValidationPolicy::Required && !availability.validationLayer) {
        return Result<ValidationActivation>::Err(
            ErrorCode::BackendFailure,
            "Required Vulkan validation is unavailable: VK_LAYER_KHRONOS_validation is missing",
            ErrorSubsystem::Rendering);
    }
    if (policy == ValidationPolicy::Required && !availability.debugUtils) {
        return Result<ValidationActivation>::Err(
            ErrorCode::BackendFailure,
            "Required Vulkan validation is unavailable: VK_EXT_debug_utils is missing",
            ErrorSubsystem::Rendering);
    }

    return Result<ValidationActivation>::Ok(ValidationActivation{
        .validationLayer = availability.validationLayer,
        .debugUtils = availability.debugUtils,
        .persistentMessenger = availability.debugUtils,
    });
}

// ── VulkanDebugMessenger::Create ─────────────────────────────────

auto DebugMessenger::Create(VkInstance instance, VkDebugUtilsMessageSeverityFlagsEXT severityFlags,
                            VkDebugUtilsMessageTypeFlagsEXT typeFlags,
                            std::shared_ptr<detail::ValidationDiagnosticsCollector> diagnostics)
    -> Result<std::unique_ptr<DebugMessenger>> {

    // Load the function pointer
    auto vkCreateDebugUtilsMessengerEXT = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
        vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));

    if (!vkCreateDebugUtilsMessengerEXT) {
        return Result<std::unique_ptr<DebugMessenger>>::Err(
            ErrorCode::BackendFailure, "vkCreateDebugUtilsMessengerEXT not available",
            duct::ErrorSubsystem::Rendering);
    }

    VkDebugUtilsMessengerCreateInfoEXT createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    createInfo.messageSeverity = severityFlags;
    createInfo.messageType = typeFlags;
    createInfo.pfnUserCallback = DebugCallback;
    createInfo.pUserData = diagnostics.get();

    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    const VkResult result =
        vkCreateDebugUtilsMessengerEXT(instance, &createInfo, nullptr, &messenger);

    if (result != VK_SUCCESS) {
        return Result<std::unique_ptr<DebugMessenger>>::Err(
            MakeVkError("vkCreateDebugUtilsMessengerEXT", result));
    }

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Debug messenger registered");
    return Result<std::unique_ptr<DebugMessenger>>::Ok(
        std::make_unique<DebugMessenger>(instance, messenger, std::move(diagnostics)));
}

// ── VulkanDebugMessenger::~VulkanDebugMessenger ──────────────────

DebugMessenger::DebugMessenger(
    VkInstance instance, VkDebugUtilsMessengerEXT messenger,
    std::shared_ptr<detail::ValidationDiagnosticsCollector> diagnostics) noexcept
    : instance_(instance), messenger_(messenger), diagnostics_(std::move(diagnostics)) {}

DebugMessenger::~DebugMessenger() {
    if (messenger_ != VK_NULL_HANDLE && instance_ != VK_NULL_HANDLE) {
        auto vkDestroyDebugUtilsMessengerEXT =
            reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(instance_, "vkDestroyDebugUtilsMessengerEXT"));

        if (vkDestroyDebugUtilsMessengerEXT) {
            vkDestroyDebugUtilsMessengerEXT(instance_, messenger_, nullptr);
        }
    }
}

// ── DebugCallback ────────────────────────────────────────────────

auto VKAPI_CALL DebugMessenger::DebugCallback(
    VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity,
    VkDebugUtilsMessageTypeFlagsEXT /*messageType*/,
    const VkDebugUtilsMessengerCallbackDataEXT* pCallbackData, void* pUserData) -> VkBool32 {

    log::Level level = log::Level::Warn;

    if (messageSeverity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        level = log::Level::Error;
    } else if (messageSeverity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        level = log::Level::Warn;
    } else if (messageSeverity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT) {
        level = log::Level::Debug;
    } else if (messageSeverity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT) {
        level = log::Level::Verbose;
    }

    const char* message = pCallbackData != nullptr && pCallbackData->pMessage != nullptr
                              ? pCallbackData->pMessage
                              : "(null)";

    auto* diagnostics = static_cast<detail::ValidationDiagnosticsCollector*>(pUserData);
    if (diagnostics != nullptr) {
        const auto severity = (messageSeverity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
                                  ? ValidationMessageSeverity::Error
                                  : ValidationMessageSeverity::Warning;
        diagnostics->RecordMessage(severity, message);
    }

    duct::log::Write(level, duct::log::Category{"Vulkan"}, "%s", message);

    return VK_FALSE; // Don't abort
}

} // namespace duct::rhi::vulkan
