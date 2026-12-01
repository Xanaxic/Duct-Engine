#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/vulkan/vk_gpu_allocator.h"

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <span>

namespace duct::rhi::vulkan {

[[nodiscard]] auto MakeBufferCreateInfo(const BufferDesc& desc) -> Result<VkBufferCreateInfo>;

// Vulkan buffer wrapper; memory allocation policy is owned by GpuAllocator.
// Move-only. Destructor releases Vulkan resources.
class Buffer {
  public:
    Buffer() noexcept = default;
    ~Buffer();

    Buffer(const Buffer&) = delete;
    auto operator=(const Buffer&) -> Buffer& = delete;
    Buffer(Buffer&& other) noexcept;
    auto operator=(Buffer&& other) noexcept -> Buffer&;

    // Create buffer from RHI descriptor.
    static auto Create(GpuAllocator& allocator, VkDevice device, const BufferDesc& desc,
                       VkBufferUsageFlags nativeUsage = 0,
                       std::span<const std::uint32_t> sharedFamilies = {}, bool dedicated = false)
        -> Result<Buffer>;
    static auto CreatePlaced(GpuAllocator& allocator, VkDevice device,
                             GpuAllocation& backingAllocation, VkDeviceSize offset,
                             const BufferDesc& desc) -> Result<Buffer>;

    // Map CPU-visible memory. Returns pointer valid until Unmap().
    auto Map() -> Result<void*>;
    auto Read(std::uint64_t offset, std::span<std::byte> data) -> Result<void>;

    // Unmap previously mapped memory.
    void Unmap() noexcept;

    // Accessors
    [[nodiscard]] VkBuffer GetVkBuffer() const noexcept { return buffer_; }
    [[nodiscard]] VkDeviceSize GetSize() const noexcept { return size_; }
    [[nodiscard]] bool IsMappable() const noexcept { return isMappable_; }
    [[nodiscard]] bool IsValid() const noexcept { return buffer_ != VK_NULL_HANDLE; }

  private:
    Buffer(VkDevice device, GpuAllocator* allocator, VkBuffer buffer, GpuAllocation allocation,
           VkDeviceSize size);

    void Destroy() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    GpuAllocator* allocator_ = nullptr;
    VkBuffer buffer_ = VK_NULL_HANDLE;
    GpuAllocation allocation_;
    VkDeviceSize size_ = 0;
    void* mappedPtr_ = nullptr;
    bool isMappable_ = false;
    bool mapped_ = false;
};

} // namespace duct::rhi::vulkan
