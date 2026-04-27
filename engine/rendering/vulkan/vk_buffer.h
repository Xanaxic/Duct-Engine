#pragma once

#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/core/error/result.h"

#include <vulkan/vulkan.h>

#include <cstdint>

namespace duct {
namespace rhi {
namespace vulkan {

// Vulkan buffer wrapper using raw vkAllocateMemory (no VMA).
// Move-only. Destructor releases Vulkan resources.
class VulkanBuffer {
public:
    VulkanBuffer() noexcept = default;
    ~VulkanBuffer();

    VulkanBuffer(const VulkanBuffer&) = delete;
    auto operator=(const VulkanBuffer&) -> VulkanBuffer& = delete;
    VulkanBuffer(VulkanBuffer&& other) noexcept;
    auto operator=(VulkanBuffer&& other) noexcept -> VulkanBuffer&;

    // Create buffer from RHI descriptor.
    static auto Create(VkPhysicalDevice physicalDevice,
                       VkDevice device,
                       const BufferDesc& desc) -> Result<VulkanBuffer>;

    // Map CPU-visible memory. Returns pointer valid until Unmap().
    auto Map() -> Result<void*>;

    // Unmap previously mapped memory.
    void Unmap() noexcept;

    // Accessors
    [[nodiscard]] VkBuffer GetVkBuffer() const noexcept { return buffer_; }
    [[nodiscard]] VkDeviceSize GetSize() const noexcept { return size_; }
    [[nodiscard]] bool IsMappable() const noexcept { return isMappable_; }
    [[nodiscard]] bool IsValid() const noexcept { return buffer_ != VK_NULL_HANDLE; }

private:
    VulkanBuffer(VkDevice device,
                 VkBuffer buffer,
                 VkDeviceMemory memory,
                 VkDeviceSize size,
                 bool isMappable);

    void Destroy() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    VkBuffer buffer_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkDeviceSize size_ = 0;
    void* mappedPtr_ = nullptr;
    bool isMappable_ = false;
    bool mapped_ = false;
};

} // namespace vulkan
} // namespace rhi
} // namespace duct
