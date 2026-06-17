#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_descriptor.h"
#include "engine/rendering/rhi/rhi_handles.h"

#include <vulkan/vulkan.h>

namespace duct::rhi::vulkan {

class VulkanBuffer;
class VulkanTexture;
class VulkanSampler;

// RAII wrapper for VkDescriptorSetLayout.
class VulkanDescriptorLayout {
  public:
    VulkanDescriptorLayout() noexcept = default;
    ~VulkanDescriptorLayout();

    VulkanDescriptorLayout(const VulkanDescriptorLayout&) = delete;
    auto operator=(const VulkanDescriptorLayout&) -> VulkanDescriptorLayout& = delete;
    VulkanDescriptorLayout(VulkanDescriptorLayout&& other) noexcept;
    auto operator=(VulkanDescriptorLayout&& other) noexcept -> VulkanDescriptorLayout&;

    static auto Create(VkDevice device, const DescriptorLayoutDesc& desc)
        -> Result<VulkanDescriptorLayout>;

    [[nodiscard]] VkDescriptorSetLayout GetVkDescriptorSetLayout() const noexcept {
        return layout_;
    }
    [[nodiscard]] bool IsValid() const noexcept { return layout_ != VK_NULL_HANDLE; }

  private:
    VulkanDescriptorLayout(VkDevice device, VkDescriptorSetLayout layout);
    void Destroy() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
};

} // namespace duct::rhi::vulkan
