#pragma once

#include "engine/core/error/result.h"

#include <vulkan/vulkan.h>

#include <memory>

namespace duct::rhi::vulkan {

// Debug messenger — registers a VK_EXT_debug_utils callback.
// Creates/destroys the VkDebugUtilsMessengerEXT.
class VulkanDebugMessenger {
  public:
    static auto Create(VkInstance instance, VkDebugUtilsMessageSeverityFlagsEXT severityFlags,
                       VkDebugUtilsMessageTypeFlagsEXT typeFlags)
        -> Result<std::unique_ptr<VulkanDebugMessenger>>;

    VulkanDebugMessenger(VkInstance instance, VkDebugUtilsMessengerEXT messenger) noexcept;
    ~VulkanDebugMessenger();

    VulkanDebugMessenger(const VulkanDebugMessenger&) = delete;
    auto operator=(const VulkanDebugMessenger&) -> VulkanDebugMessenger& = delete;

    // The Vulkan debug callback — logs validation/diagnostic messages to duct::log.
    static auto VKAPI_CALL DebugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity,
                                         VkDebugUtilsMessageTypeFlagsEXT messageType,
                                         const VkDebugUtilsMessengerCallbackDataEXT* pCallbackData,
                                         void* pUserData) -> VkBool32;

  private:
    VkInstance instance_ = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
};

} // namespace duct::rhi::vulkan
