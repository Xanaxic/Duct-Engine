#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_gpu_diagnostics.h"

#include <vulkan/vulkan.h>

#include <memory>
#include <vector>

namespace duct::rhi::vulkan {

// Encapsulates a VkInstance and its associated debug messenger.
// Move-only. Destructor cleans up Vulkan resources.
class VulkanInstance {
  public:
    VulkanInstance() noexcept;
    VulkanInstance(VulkanInstance&& other) noexcept;
    auto operator=(VulkanInstance&& other) noexcept -> VulkanInstance&;
    ~VulkanInstance();

    VulkanInstance(const VulkanInstance&) = delete;
    auto operator=(const VulkanInstance&) -> VulkanInstance& = delete;

    // Create a Vulkan 1.3 instance with validation layers and debug messenger.
    // @param appName         Application name (displayed in validation messages).
    // @param validationPolicy Validation activation/failure policy.
    // @param enableDebugLabels Whether VK_EXT_debug_utils is also required for object labels.
    // @param extraExtensions  Additional required extensions (e.g. surface extensions).
    static auto Create(const char* appName, RHIValidationPolicy validationPolicy,
                       bool enableDebugLabels, const std::vector<const char*>& extraExtensions)
        -> Result<VulkanInstance>;

    [[nodiscard]] VkInstance Get() const noexcept { return instance_; }
    [[nodiscard]] auto GetValidationDiagnostics() const noexcept -> RhiValidationDiagnosticsHandle;
    [[nodiscard]] explicit operator bool() const noexcept { return instance_ != VK_NULL_HANDLE; }

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    VkInstance instance_ = VK_NULL_HANDLE;

    explicit VulkanInstance(VkInstance instance, std::unique_ptr<Impl> impl);
    void Reset() noexcept;
};

} // namespace duct::rhi::vulkan
