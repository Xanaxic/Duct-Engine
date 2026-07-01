#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/vulkan/vk_gpu_allocator.h"

#include <vulkan/vulkan.h>

#include <cstdint>

namespace duct::rhi::vulkan {

[[nodiscard]] auto MakeVulkanBufferCreateInfo(const BufferDesc& desc) -> Result<VkBufferCreateInfo>;

// Vulkan buffer wrapper; memory allocation policy is owned by VulkanGpuAllocator.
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
    static auto Create(VulkanGpuAllocator& allocator, VkDevice device, const BufferDesc& desc)
        -> Result<VulkanBuffer>;
    static auto CreatePlaced(VulkanGpuAllocator& allocator, VkDevice device,
                             VulkanGpuAllocation& backingAllocation, VkDeviceSize offset,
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
    VulkanBuffer(VkDevice device, VulkanGpuAllocator* allocator, VkBuffer buffer,
                 VulkanGpuAllocation allocation, VkDeviceSize size);

    void Destroy() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    VulkanGpuAllocator* allocator_ = nullptr;
    VkBuffer buffer_ = VK_NULL_HANDLE;
    VulkanGpuAllocation allocation_;
    VkDeviceSize size_ = 0;
    void* mappedPtr_ = nullptr;
    bool isMappable_ = false;
    bool mapped_ = false;
};

} // namespace duct::rhi::vulkan
