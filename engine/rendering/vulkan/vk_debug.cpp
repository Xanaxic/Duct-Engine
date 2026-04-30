#include "vk_debug.h"

#include "engine/core/log/log.h"
#include "vk_common.h"

#include <cstdio>

namespace duct::rhi::vulkan {

// ── VulkanDebugMessenger::Create ─────────────────────────────────

auto VulkanDebugMessenger::Create(VkInstance instance,
                                  VkDebugUtilsMessageSeverityFlagsEXT severityFlags,
                                  VkDebugUtilsMessageTypeFlagsEXT typeFlags)
    -> Result<std::unique_ptr<VulkanDebugMessenger>> {

    // Load the function pointer
    auto vkCreateDebugUtilsMessengerEXT = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
        vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));

    if (!vkCreateDebugUtilsMessengerEXT) {
        return Result<std::unique_ptr<VulkanDebugMessenger>>::Err(
            ErrorCode::InvalidData, "vkCreateDebugUtilsMessengerEXT not available");
    }

    VkDebugUtilsMessengerCreateInfoEXT createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    createInfo.messageSeverity = severityFlags;
    createInfo.messageType = typeFlags;
    createInfo.pfnUserCallback = DebugCallback;
    createInfo.pUserData = nullptr;

    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    const VkResult result =
        vkCreateDebugUtilsMessengerEXT(instance, &createInfo, nullptr, &messenger);

    if (result != VK_SUCCESS) {
        return Result<std::unique_ptr<VulkanDebugMessenger>>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkCreateDebugUtilsMessengerEXT", result));
    }

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Debug messenger registered");
    return Result<std::unique_ptr<VulkanDebugMessenger>>::Ok(
        std::make_unique<VulkanDebugMessenger>(instance, messenger));
}

// ── VulkanDebugMessenger::~VulkanDebugMessenger ──────────────────

VulkanDebugMessenger::VulkanDebugMessenger(VkInstance instance,
                                           VkDebugUtilsMessengerEXT messenger) noexcept
    : instance_(instance), messenger_(messenger) {}

VulkanDebugMessenger::~VulkanDebugMessenger() {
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

auto VKAPI_CALL VulkanDebugMessenger::DebugCallback(
    VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity,
    VkDebugUtilsMessageTypeFlagsEXT /*messageType*/,
    const VkDebugUtilsMessengerCallbackDataEXT* pCallbackData, void* /*pUserData*/) -> VkBool32 {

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

    const char* message = pCallbackData->pMessage ? pCallbackData->pMessage : "(null)";

    duct::log::Write(level, duct::log::Category{"Vulkan"}, "%s", message);

    return VK_FALSE; // Don't abort
}

} // namespace duct::rhi::vulkan
