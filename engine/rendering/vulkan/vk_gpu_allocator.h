#pragma once

#include "engine/core/error/assert.h"
#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace duct::rhi::vulkan {

enum class VulkanGpuAllocationDomain : std::uint8_t {
    DeviceLocal,
    Upload,
    Readback,
    TransientFrame,
    BackendPrivate,
    Count,
};

enum class VulkanGpuAllocationResourceKind : std::uint8_t {
    Buffer,
    Texture,
    BackendPrivate,
};

constexpr auto kVulkanGpuAllocationDomainCount =
    static_cast<std::size_t>(VulkanGpuAllocationDomain::Count);

[[nodiscard]] auto ToString(VulkanGpuAllocationDomain domain) noexcept -> const char*;
[[nodiscard]] auto ToString(VulkanGpuAllocationResourceKind kind) noexcept -> const char*;
[[nodiscard]] auto DomainForMemoryUsage(MemoryUsage usage) noexcept -> VulkanGpuAllocationDomain;
[[nodiscard]] auto MemoryPropertyFlagsForDomain(VulkanGpuAllocationDomain domain) noexcept
    -> VkMemoryPropertyFlags;
[[nodiscard]] auto IsMappableDomain(VulkanGpuAllocationDomain domain) noexcept -> bool;

[[nodiscard]] auto SelectVulkanMemoryType(const VkPhysicalDeviceMemoryProperties& properties,
                                          std::uint32_t memoryTypeBits,
                                          VkMemoryPropertyFlags requiredProperties)
    -> Result<std::uint32_t>;

struct VulkanGpuAllocatorStats {
    std::uint32_t liveAllocationCount = 0;
    VkDeviceSize liveBytes = 0;
    std::array<VkDeviceSize, kVulkanGpuAllocationDomainCount> liveBytesByDomain{};

    void RecordAllocation(VulkanGpuAllocationDomain domain, VkDeviceSize size) noexcept;
    void RecordRelease(VulkanGpuAllocationDomain domain, VkDeviceSize size) noexcept;
    [[nodiscard]] auto LiveBytesForDomain(VulkanGpuAllocationDomain domain) const noexcept
        -> VkDeviceSize;
};

struct VulkanGpuAllocationCreateInfo {
    VkDeviceSize size = 0;
    std::uint32_t memoryTypeBits = 0;
    VulkanGpuAllocationDomain domain = VulkanGpuAllocationDomain::DeviceLocal;
    VulkanGpuAllocationResourceKind resourceKind = VulkanGpuAllocationResourceKind::Buffer;
    const char* debugName = nullptr;
};

struct VulkanGpuAllocatorCallbacks {
    PFN_vkGetPhysicalDeviceMemoryProperties getPhysicalDeviceMemoryProperties = nullptr;
    PFN_vkAllocateMemory allocateMemory = nullptr;
    PFN_vkFreeMemory freeMemory = nullptr;
};

// Move-only allocation token. A valid token must be released through VulkanGpuAllocator before it
// is overwritten or discarded; debug/development builds assert if a valid token reaches destruction.
class VulkanGpuAllocation {
  public:
    VulkanGpuAllocation() noexcept = default;
    ~VulkanGpuAllocation() {
        DUCT_ASSERT(!IsValid(), "VulkanGpuAllocation must be released before destruction");
    }

    VulkanGpuAllocation(const VulkanGpuAllocation&) = delete;
    auto operator=(const VulkanGpuAllocation&) -> VulkanGpuAllocation& = delete;
    VulkanGpuAllocation(VulkanGpuAllocation&& other) noexcept;
    auto operator=(VulkanGpuAllocation&& other) noexcept -> VulkanGpuAllocation&;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return memory_ != VK_NULL_HANDLE; }
    [[nodiscard]] auto GetMemory() const noexcept -> VkDeviceMemory { return memory_; }
    [[nodiscard]] auto GetSize() const noexcept -> VkDeviceSize { return size_; }
    [[nodiscard]] auto GetMemoryTypeIndex() const noexcept -> std::uint32_t {
        return memoryTypeIndex_;
    }
    [[nodiscard]] auto GetDomain() const noexcept -> VulkanGpuAllocationDomain { return domain_; }
    [[nodiscard]] auto GetResourceKind() const noexcept -> VulkanGpuAllocationResourceKind {
        return resourceKind_;
    }
    [[nodiscard]] auto GetCreationSerial() const noexcept -> std::uint64_t {
        return creationSerial_;
    }
    [[nodiscard]] auto IsMappable() const noexcept -> bool { return mappable_; }
    [[nodiscard]] auto GetDebugName() const noexcept -> const std::string& { return debugName_; }

  private:
    friend class VulkanGpuAllocator;

    VulkanGpuAllocation(VkDeviceMemory memory, VkDeviceSize size, std::uint32_t memoryTypeIndex,
                        VulkanGpuAllocationDomain domain,
                        VulkanGpuAllocationResourceKind resourceKind, std::string debugName,
                        std::uint64_t creationSerial, bool mappable);

    void ResetNoFree() noexcept;

    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkDeviceSize size_ = 0;
    std::uint32_t memoryTypeIndex_ = 0;
    VulkanGpuAllocationDomain domain_ = VulkanGpuAllocationDomain::DeviceLocal;
    VulkanGpuAllocationResourceKind resourceKind_ = VulkanGpuAllocationResourceKind::Buffer;
    std::string debugName_;
    std::uint64_t creationSerial_ = 0;
    bool mappable_ = false;
};

class VulkanGpuAllocator {
  public:
    VulkanGpuAllocator() noexcept = default;
    VulkanGpuAllocator(VkPhysicalDevice physicalDevice, VkDevice device) noexcept;

    void Init(VkPhysicalDevice physicalDevice, VkDevice device,
              VulkanGpuAllocatorCallbacks callbacks = {}) noexcept;
    [[nodiscard]] auto Reset() -> Result<void>;

    [[nodiscard]] auto Allocate(const VulkanGpuAllocationCreateInfo& createInfo)
        -> Result<VulkanGpuAllocation>;
    void Release(VulkanGpuAllocation& allocation) noexcept;

    [[nodiscard]] auto GetStats() const noexcept -> const VulkanGpuAllocatorStats& {
        return stats_;
    }

  private:
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VulkanGpuAllocatorCallbacks callbacks_{};
    VulkanGpuAllocatorStats stats_{};
    std::uint64_t nextCreationSerial_ = 1;
};

} // namespace duct::rhi::vulkan
