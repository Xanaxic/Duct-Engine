#pragma once

#include "engine/rendering/rhi/rhi_descriptor.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/core/error/result.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>

namespace duct {
namespace rhi {
namespace vulkan {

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

    static auto Create(VkDevice device, const DescriptorLayoutDesc& desc) -> Result<VulkanDescriptorLayout>;

    [[nodiscard]] VkDescriptorSetLayout GetVkDescriptorSetLayout() const noexcept { return layout_; }
    [[nodiscard]] bool IsValid() const noexcept { return layout_ != VK_NULL_HANDLE; }

private:
    VulkanDescriptorLayout(VkDevice device, VkDescriptorSetLayout layout);
    void Destroy() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
};

// Internal descriptor pool + set management.
// v0: one device-owned pool, no per-frame reset.
class VulkanDescriptorPool {
public:
    VulkanDescriptorPool() noexcept = default;
    ~VulkanDescriptorPool();

    VulkanDescriptorPool(const VulkanDescriptorPool&) = delete;
    auto operator=(const VulkanDescriptorPool&) -> VulkanDescriptorPool& = delete;
    VulkanDescriptorPool(VulkanDescriptorPool&& other) noexcept;
    auto operator=(VulkanDescriptorPool&& other) noexcept -> VulkanDescriptorPool&;

    static auto Create(VkDevice device) -> Result<VulkanDescriptorPool>;
    void Destroy() noexcept;

    // Allocate a descriptor set from the pool.
    auto Allocate(VkDescriptorSetLayout layout) -> Result<VkDescriptorSet>;

    // Free a descriptor set back to the pool.
    void Free(VkDescriptorSet set) noexcept;

    [[nodiscard]] VkDescriptorPool GetVkDescriptorPool() const noexcept { return pool_; }

private:
    VulkanDescriptorPool(VkDevice device, VkDescriptorPool pool);

    VkDevice device_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
};

} // namespace vulkan
} // namespace rhi
} // namespace duct
