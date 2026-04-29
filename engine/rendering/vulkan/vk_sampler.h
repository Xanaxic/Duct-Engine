#pragma once

#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/core/error/result.h"

#include <vulkan/vulkan.h>

#include <cstdint>

namespace duct {
namespace rhi {
namespace vulkan {

// Vulkan sampler wrapper.
// Move-only. Destructor releases Vulkan resources.
class VulkanSampler {
public:
    VulkanSampler() noexcept = default;
    ~VulkanSampler();

    VulkanSampler(const VulkanSampler&) = delete;
    auto operator=(const VulkanSampler&) -> VulkanSampler& = delete;
    VulkanSampler(VulkanSampler&& other) noexcept;
    auto operator=(VulkanSampler&& other) noexcept -> VulkanSampler&;

    // Create sampler from RHI descriptor.
    static auto Create(VkPhysicalDevice physicalDevice,
                       VkDevice device,
                       const SamplerDesc& desc) -> Result<VulkanSampler>;

    // Accessors
    [[nodiscard]] VkSampler GetVkSampler() const noexcept { return sampler_; }
    [[nodiscard]] bool IsValid() const noexcept { return sampler_ != VK_NULL_HANDLE; }

private:
    VulkanSampler(VkDevice device, VkSampler sampler);

    void Destroy() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
};

} // namespace vulkan
} // namespace rhi
} // namespace duct
