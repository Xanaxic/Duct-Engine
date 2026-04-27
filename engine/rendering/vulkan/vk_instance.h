#pragma once

#include "engine/core/error/result.h"

#include <vulkan/vulkan.h>

#include <memory>
#include <vector>

namespace duct {
namespace rhi {
namespace vulkan {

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
    // @param enableValidation Whether to enable VK_LAYER_KHRONOS_validation.
    // @param enableDebugMessenger Whether to register a debug messenger callback.
    // @param extraExtensions  Additional required extensions (e.g. surface extensions).
    static auto Create(const char* appName,
                       bool enableValidation,
                       bool enableDebugMessenger,
                       const std::vector<const char*>& extraExtensions)
        -> Result<VulkanInstance>;

    [[nodiscard]] VkInstance Get() const noexcept { return instance_; }
    [[nodiscard]] explicit operator bool() const noexcept { return instance_ != VK_NULL_HANDLE; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    VkInstance instance_ = VK_NULL_HANDLE;

    explicit VulkanInstance(VkInstance instance, std::unique_ptr<Impl> impl);
};

} // namespace vulkan
} // namespace rhi
} // namespace duct
