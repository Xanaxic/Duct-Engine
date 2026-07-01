#pragma once

#include "engine/core/error/assert.h"
#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_gpu_diagnostics.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct VmaAllocator_T;
using VmaAllocator = VmaAllocator_T*;
struct VmaAllocation_T;
using VmaAllocation = VmaAllocation_T*;

namespace duct::rhi::vulkan {

enum class VulkanGpuAllocationDomain : std::uint8_t {
    DeviceLocal,
    DeviceLocalHostVisible,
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
[[nodiscard]] auto DomainForGpuMemoryDomain(GpuMemoryDomain domain) noexcept
    -> VulkanGpuAllocationDomain;
[[nodiscard]] auto MemoryPropertyFlagsForDomain(VulkanGpuAllocationDomain domain) noexcept
    -> VkMemoryPropertyFlags;
[[nodiscard]] auto IsMappableDomain(VulkanGpuAllocationDomain domain) noexcept -> bool;
[[nodiscard]] auto VulkanMappingCoherencyForMemoryProperties(VkMemoryPropertyFlags properties,
                                                             GpuMemoryDomain domain) noexcept
    -> GpuMappingCoherency;

struct VulkanGpuAllocationPolicy {
    VkMemoryPropertyFlags requiredFlags = 0;
    VkMemoryPropertyFlags preferredFlags = 0;
    bool mappable = false;
};

[[nodiscard]] auto BuildVulkanGpuAllocationPolicy(VulkanGpuAllocationDomain domain) noexcept
    -> VulkanGpuAllocationPolicy;

[[nodiscard]] auto SelectVulkanMemoryType(const VkPhysicalDeviceMemoryProperties& properties,
                                          std::uint32_t memoryTypeBits,
                                          VkMemoryPropertyFlags requiredProperties)
    -> Result<std::uint32_t>;

struct VulkanGpuAllocatorStats {
    std::uint32_t liveAllocationCount = 0;
    std::uint32_t nonPreferredHeapPlacementCount = 0;
    VkDeviceSize liveBytes = 0;
    std::array<VkDeviceSize, kVulkanGpuAllocationDomainCount> liveBytesByDomain{};
    std::vector<GpuPressureDiagnostic> placementDiagnostics{};

    void RecordAllocation(VulkanGpuAllocationDomain domain, VkDeviceSize size) noexcept;
    void RecordRelease(VulkanGpuAllocationDomain domain, VkDeviceSize size) noexcept;
    void RecordNonPreferredHeapPlacement(VulkanGpuAllocationDomain domain,
                                         VulkanGpuAllocationResourceKind resourceKind,
                                         const char* debugName, VkDeviceSize size);
    [[nodiscard]] auto CapturePlacementDiagnostics() const -> std::vector<GpuPressureDiagnostic>;
    [[nodiscard]] auto LiveBytesForDomain(VulkanGpuAllocationDomain domain) const noexcept
        -> VkDeviceSize;
};

struct VulkanGpuAllocationCreateInfo {
    VkDeviceSize size = 0;
    std::uint32_t memoryTypeBits = 0;
    VulkanGpuAllocationDomain domain = VulkanGpuAllocationDomain::DeviceLocal;
    VulkanGpuAllocationResourceKind resourceKind = VulkanGpuAllocationResourceKind::Buffer;
    const char* debugName = nullptr;
    GpuMemoryBudgetClass budgetClass = GpuMemoryBudgetClass::Default;
};

struct VulkanGpuAllocatorInitInfo {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    std::uint32_t vulkanApiVersion = VK_API_VERSION_1_3;
    bool enableMemoryBudget = false;
    bool enableBufferDeviceAddress = false;
};

struct VulkanGpuBudgetSnapshot {
    bool supported = false;
    std::uint32_t heapCount = 0;
    std::array<VkDeviceSize, VK_MAX_MEMORY_HEAPS> heapUsage{};
    std::array<VkDeviceSize, VK_MAX_MEMORY_HEAPS> heapBudget{};
    std::string diagnostic;
};

// Move-only allocation token. A valid token must be released through VulkanGpuAllocator before it
// is overwritten or discarded; debug/development builds assert if a valid token reaches
// destruction.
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

    [[nodiscard]] auto IsValid() const noexcept -> bool { return allocation_ != nullptr; }
    [[nodiscard]] auto GetMemory() const noexcept -> VkDeviceMemory { return memory_; }
    [[nodiscard]] auto GetVmaAllocation() const noexcept -> VmaAllocation { return allocation_; }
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
    [[nodiscard]] auto GetBudgetClass() const noexcept -> GpuMemoryBudgetClass {
        return budgetClass_;
    }
    [[nodiscard]] auto IsMappable() const noexcept -> bool { return mappable_; }
    [[nodiscard]] auto GetDebugName() const noexcept -> const std::string& { return debugName_; }

  private:
    friend class VulkanGpuAllocator;

    VulkanGpuAllocation(VmaAllocation allocation, VkDeviceMemory memory, VkDeviceSize size,
                        std::uint32_t memoryTypeIndex, VulkanGpuAllocationDomain domain,
                        VulkanGpuAllocationResourceKind resourceKind, std::string debugName,
                        std::uint64_t creationSerial, GpuMemoryBudgetClass budgetClass,
                        bool mappable);

    void ResetNoFree() noexcept;

    VmaAllocation allocation_ = nullptr;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkDeviceSize size_ = 0;
    std::uint32_t memoryTypeIndex_ = 0;
    VulkanGpuAllocationDomain domain_ = VulkanGpuAllocationDomain::DeviceLocal;
    VulkanGpuAllocationResourceKind resourceKind_ = VulkanGpuAllocationResourceKind::Buffer;
    std::string debugName_;
    std::uint64_t creationSerial_ = 0;
    GpuMemoryBudgetClass budgetClass_ = GpuMemoryBudgetClass::Default;
    bool mappable_ = false;
};

class VulkanGpuAllocator {
  public:
    VulkanGpuAllocator() noexcept = default;

    [[nodiscard]] auto Init(const VulkanGpuAllocatorInitInfo& initInfo) noexcept -> Result<void>;
    [[nodiscard]] auto Reset() -> Result<void>;

    [[nodiscard]] auto AllocateForBuffer(VkBuffer buffer,
                                         const VulkanGpuAllocationCreateInfo& createInfo)
        -> Result<VulkanGpuAllocation>;
    [[nodiscard]] auto AllocateForImage(VkImage image,
                                        const VulkanGpuAllocationCreateInfo& createInfo)
        -> Result<VulkanGpuAllocation>;
    [[nodiscard]] auto AllocateBackingBlock(const RhiBackingBlockDesc& desc)
        -> Result<VulkanGpuAllocation>;
    void Release(VulkanGpuAllocation& allocation) noexcept;
    [[nodiscard]] auto BindBufferMemory(VulkanGpuAllocation& allocation, VkBuffer buffer)
        -> Result<void>;
    [[nodiscard]] auto BindImageMemory(VulkanGpuAllocation& allocation, VkImage image)
        -> Result<void>;
    [[nodiscard]] auto Map(VulkanGpuAllocation& allocation) -> Result<void*>;
    void Unmap(VulkanGpuAllocation& allocation) noexcept;
    [[nodiscard]] auto CreateAliasingBuffer(VulkanGpuAllocation& allocation, VkDeviceSize offset,
                                            const VkBufferCreateInfo& bufferInfo)
        -> Result<VkBuffer>;
    [[nodiscard]] auto CreateAliasingImage(VulkanGpuAllocation& allocation, VkDeviceSize offset,
                                           const VkImageCreateInfo& imageInfo) -> Result<VkImage>;
    [[nodiscard]] auto SampleBudget() const -> VulkanGpuBudgetSnapshot;

    [[nodiscard]] auto GetStats() const noexcept -> const VulkanGpuAllocatorStats& {
        return stats_;
    }
    [[nodiscard]] auto SupportsDeviceLocalHostVisible() const noexcept -> bool {
        return supportsDeviceLocalHostVisible_;
    }
    [[nodiscard]] auto SupportsBufferDeviceAddress() const noexcept -> bool {
        return supportsBufferDeviceAddress_;
    }
    [[nodiscard]] auto SupportsMemoryBudget() const noexcept -> bool {
        return supportsMemoryBudget_;
    }
    [[nodiscard]] auto GetMappingCoherencyForRequirements(std::uint32_t memoryTypeBits,
                                                          GpuMemoryDomain domain) const
        -> Result<GpuMappingCoherency>;

  private:
    [[nodiscard]] auto Allocate(const VkMemoryRequirements& requirements,
                                const VulkanGpuAllocationCreateInfo& createInfo)
        -> Result<VulkanGpuAllocation>;

    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VmaAllocator allocator_ = nullptr;
    VkPhysicalDeviceMemoryProperties memoryProperties_{};
    VulkanGpuAllocatorStats stats_{};
    std::uint64_t nextCreationSerial_ = 1;
    bool supportsDeviceLocalHostVisible_ = false;
    bool supportsBufferDeviceAddress_ = false;
    bool supportsMemoryBudget_ = false;
};

} // namespace duct::rhi::vulkan
