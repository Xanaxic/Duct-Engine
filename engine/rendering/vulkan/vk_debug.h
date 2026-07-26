#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_validation_diagnostics_internal.h"

#include <vulkan/vulkan.h>

#include <memory>

namespace duct::rhi::vulkan {

struct VulkanValidationAvailability {
    bool validationLayer = false;
    bool debugUtils = false;
};

struct VulkanValidationActivation {
    bool validationLayer = false;
    bool debugUtils = false;
    bool persistentMessenger = false;
};

[[nodiscard]] auto ResolveVulkanValidationActivation(RHIValidationPolicy policy,
                                                     VulkanValidationAvailability availability)
    -> Result<VulkanValidationActivation>;

// Debug messenger — registers a VK_EXT_debug_utils callback.
// Creates/destroys the VkDebugUtilsMessengerEXT.
class VulkanDebugMessenger {
  public:
    static auto Create(VkInstance instance, VkDebugUtilsMessageSeverityFlagsEXT severityFlags,
                       VkDebugUtilsMessageTypeFlagsEXT typeFlags,
                       std::shared_ptr<detail::RhiValidationDiagnosticsCollector> diagnostics)
        -> Result<std::unique_ptr<VulkanDebugMessenger>>;

    VulkanDebugMessenger(
        VkInstance instance, VkDebugUtilsMessengerEXT messenger,
        std::shared_ptr<detail::RhiValidationDiagnosticsCollector> diagnostics) noexcept;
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
    std::shared_ptr<detail::RhiValidationDiagnosticsCollector> diagnostics_{};
};

} // namespace duct::rhi::vulkan
