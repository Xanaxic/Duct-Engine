#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_validation_diagnostics_internal.h"

#include <vulkan/vulkan.h>

#include <memory>

namespace duct::rhi::vulkan {

struct ValidationAvailability {
    bool validationLayer = false;
    bool debugUtils = false;
};

struct ValidationActivation {
    bool validationLayer = false;
    bool debugUtils = false;
    bool persistentMessenger = false;
};

[[nodiscard]] auto ResolveValidationActivation(ValidationPolicy policy,
                                               ValidationAvailability availability)
    -> Result<ValidationActivation>;

// Debug messenger — registers a VK_EXT_debug_utils callback.
// Creates/destroys the VkDebugUtilsMessengerEXT.
class DebugMessenger {
  public:
    static auto Create(VkInstance instance, VkDebugUtilsMessageSeverityFlagsEXT severityFlags,
                       VkDebugUtilsMessageTypeFlagsEXT typeFlags,
                       std::shared_ptr<detail::ValidationDiagnosticsCollector> diagnostics)
        -> Result<std::unique_ptr<DebugMessenger>>;

    DebugMessenger(VkInstance instance, VkDebugUtilsMessengerEXT messenger,
                   std::shared_ptr<detail::ValidationDiagnosticsCollector> diagnostics) noexcept;
    ~DebugMessenger();

    DebugMessenger(const DebugMessenger&) = delete;
    auto operator=(const DebugMessenger&) -> DebugMessenger& = delete;

    // The Vulkan debug callback — logs validation/diagnostic messages to duct::log.
    static auto VKAPI_CALL DebugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity,
                                         VkDebugUtilsMessageTypeFlagsEXT messageType,
                                         const VkDebugUtilsMessengerCallbackDataEXT* pCallbackData,
                                         void* pUserData) -> VkBool32;

  private:
    VkInstance instance_ = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
    std::shared_ptr<detail::ValidationDiagnosticsCollector> diagnostics_{};
};

} // namespace duct::rhi::vulkan
