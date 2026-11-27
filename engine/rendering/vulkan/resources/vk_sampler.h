#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <vulkan/vulkan.h>

#include <cstdint>

namespace duct::rhi::vulkan {

// Vulkan sampler wrapper.
// Move-only. Destructor releases Vulkan resources.
class Sampler {
  public:
    Sampler() noexcept = default;
    ~Sampler();

    Sampler(const Sampler&) = delete;
    auto operator=(const Sampler&) -> Sampler& = delete;
    Sampler(Sampler&& other) noexcept;
    auto operator=(Sampler&& other) noexcept -> Sampler&;

    // Create sampler from RHI descriptor.
    static auto Create(VkPhysicalDevice physicalDevice, VkDevice device, const SamplerDesc& desc)
        -> Result<Sampler>;

    // Accessors
    [[nodiscard]] VkSampler GetVkSampler() const noexcept { return sampler_; }
    [[nodiscard]] bool IsValid() const noexcept { return sampler_ != VK_NULL_HANDLE; }
    [[nodiscard]] bool IsComparison() const noexcept { return comparison_; }

  private:
    Sampler(VkDevice device, VkSampler sampler, bool comparison);

    void Destroy() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    bool comparison_ = false;
};

} // namespace duct::rhi::vulkan
