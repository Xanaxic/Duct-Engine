#pragma once

#include "engine/core/error/assert.h"
#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_gpu_allocation_internal.h"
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

[[nodiscard]] auto MemoryPropertyFlagsForDomain(GpuAllocationDomain domain) noexcept
    -> VkMemoryPropertyFlags;
[[nodiscard]] auto IsMappableDomain(GpuAllocationDomain domain) noexcept -> bool;
[[nodiscard]] auto MappingCoherencyForMemoryProperties(VkMemoryPropertyFlags properties,
                                                       GpuMemoryDomain domain) noexcept
    -> GpuMappingCoherency;

struct GpuAllocationPolicy {
    VkMemoryPropertyFlags requiredFlags = 0;
    VkMemoryPropertyFlags preferredFlags = 0;
    bool mappable = false;
};

[[nodiscard]] auto BuildGpuAllocationPolicy(GpuAllocationDomain domain) noexcept
    -> GpuAllocationPolicy;

[[nodiscard]] auto SelectMemoryType(const VkPhysicalDeviceMemoryProperties& properties,
                                    std::uint32_t memoryTypeBits,
                                    VkMemoryPropertyFlags requiredProperties)
    -> Result<std::uint32_t>;

struct GpuAllocatorStats {
    std::uint32_t liveAllocationCount = 0;
    std::uint32_t nonPreferredHeapPlacementCount = 0;
    VkDeviceSize liveBytes = 0;
    std::array<VkDeviceSize, kGpuAllocationDomainCount> liveBytesByDomain{};
    std::vector<GpuPressureDiagnostic> placementDiagnostics{};

    void RecordAllocation(GpuAllocationDomain domain, VkDeviceSize size) noexcept;
    void RecordRelease(GpuAllocationDomain domain, VkDeviceSize size) noexcept;
    void RecordNonPreferredHeapPlacement(GpuAllocationDomain domain,
                                         GpuAllocationResourceKind resourceKind,
                                         const char* debugName, VkDeviceSize size);
    [[nodiscard]] auto CapturePlacementDiagnostics() const -> std::vector<GpuPressureDiagnostic>;
    [[nodiscard]] auto LiveBytesForDomain(GpuAllocationDomain domain) const noexcept
        -> VkDeviceSize;
};

struct GpuAllocationCreateInfo {
    VkDeviceSize size = 0;
    std::uint32_t memoryTypeBits = 0;
    GpuAllocationDomain domain = GpuAllocationDomain::DeviceLocal;
    GpuAllocationResourceKind resourceKind = GpuAllocationResourceKind::Buffer;
    const char* debugName = nullptr;
    GpuMemoryBudgetClass budgetClass = GpuMemoryBudgetClass::Default;
};

struct GpuAllocatorInitInfo {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    std::uint32_t vulkanApiVersion = VK_API_VERSION_1_3;
    bool enableMemoryBudget = false;
    bool enableBufferDeviceAddress = false;
};

struct GpuBudgetSnapshot {
    bool supported = false;
    std::uint32_t heapCount = 0;
    std::array<VkDeviceSize, VK_MAX_MEMORY_HEAPS> heapUsage{};
    std::array<VkDeviceSize, VK_MAX_MEMORY_HEAPS> heapBudget{};
    std::string diagnostic;
};

// Map a backend-private VMA heap budget sample into the public RHI snapshot. Unsupported
// samples become an explicit unsupported diagnostic with no heaps and Normal pressure.
[[nodiscard]] auto
BuildMemoryBudgetSnapshot(const GpuBudgetSnapshot& budget,
                          const VkPhysicalDeviceMemoryProperties& memoryProperties)
    -> GpuMemoryBudgetSnapshot;

// Move-only allocation token. A valid token must be released through GpuAllocator before it
// is overwritten or discarded; debug/development builds assert if a valid token reaches
// destruction.
class GpuAllocation {
  public:
    GpuAllocation() noexcept = default;
    ~GpuAllocation() {
        DUCT_ASSERT(!IsValid(), "VulkanGpuAllocation must be released before destruction");
    }

    GpuAllocation(const GpuAllocation&) = delete;
    auto operator=(const GpuAllocation&) -> GpuAllocation& = delete;
    GpuAllocation(GpuAllocation&& other) noexcept;
    auto operator=(GpuAllocation&& other) noexcept -> GpuAllocation&;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return allocation_ != nullptr; }
    [[nodiscard]] auto GetMemory() const noexcept -> VkDeviceMemory { return memory_; }
    [[nodiscard]] auto GetVmaAllocation() const noexcept -> VmaAllocation { return allocation_; }
    [[nodiscard]] auto GetSize() const noexcept -> VkDeviceSize { return size_; }
    [[nodiscard]] auto GetMemoryTypeIndex() const noexcept -> std::uint32_t {
        return memoryTypeIndex_;
    }
    [[nodiscard]] auto GetDomain() const noexcept -> GpuAllocationDomain { return domain_; }
    [[nodiscard]] auto GetResourceKind() const noexcept -> GpuAllocationResourceKind {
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
    friend class GpuAllocator;

    GpuAllocation(VmaAllocation allocation, VkDeviceMemory memory, VkDeviceSize size,
                  std::uint32_t memoryTypeIndex, GpuAllocationDomain domain,
                  GpuAllocationResourceKind resourceKind, std::string debugName,
                  std::uint64_t creationSerial, GpuMemoryBudgetClass budgetClass, bool mappable);

    void ResetNoFree() noexcept;

    VmaAllocation allocation_ = nullptr;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkDeviceSize size_ = 0;
    std::uint32_t memoryTypeIndex_ = 0;
    GpuAllocationDomain domain_ = GpuAllocationDomain::DeviceLocal;
    GpuAllocationResourceKind resourceKind_ = GpuAllocationResourceKind::Buffer;
    std::string debugName_;
    std::uint64_t creationSerial_ = 0;
    GpuMemoryBudgetClass budgetClass_ = GpuMemoryBudgetClass::Default;
    bool mappable_ = false;
};

class GpuAllocator {
  public:
    GpuAllocator() noexcept = default;

    [[nodiscard]] auto Init(const GpuAllocatorInitInfo& initInfo) noexcept -> Result<void>;
    [[nodiscard]] auto Reset() -> Result<void>;

    [[nodiscard]] auto AllocateForBuffer(VkBuffer buffer, const GpuAllocationCreateInfo& createInfo,
                                         bool dedicated = false) -> Result<GpuAllocation>;
    [[nodiscard]] auto AllocateForImage(VkImage image, const GpuAllocationCreateInfo& createInfo,
                                        bool dedicated = false) -> Result<GpuAllocation>;
    [[nodiscard]] auto AllocateBackingBlock(const BackingBlockDesc& desc) -> Result<GpuAllocation>;
    void Release(GpuAllocation& allocation) noexcept;
    [[nodiscard]] auto BindBufferMemory(GpuAllocation& allocation, VkBuffer buffer) -> Result<void>;
    [[nodiscard]] auto BindImageMemory(GpuAllocation& allocation, VkImage image) -> Result<void>;
    [[nodiscard]] auto Map(GpuAllocation& allocation) -> Result<void*>;
    [[nodiscard]] auto Invalidate(GpuAllocation& allocation, VkDeviceSize offset, VkDeviceSize size)
        -> Result<void>;
    void Unmap(GpuAllocation& allocation) noexcept;
    [[nodiscard]] auto CreateAliasingBuffer(GpuAllocation& allocation, VkDeviceSize offset,
                                            const VkBufferCreateInfo& bufferInfo)
        -> Result<VkBuffer>;
    [[nodiscard]] auto CreateAliasingImage(GpuAllocation& allocation, VkDeviceSize offset,
                                           const VkImageCreateInfo& imageInfo) -> Result<VkImage>;
    [[nodiscard]] auto SampleBudget() const -> GpuBudgetSnapshot;
    [[nodiscard]] auto CaptureMemoryBudget() const -> GpuMemoryBudgetSnapshot;

    [[nodiscard]] auto NativeBackingCapacity(const GpuAllocation& allocation) const noexcept
        -> VkDeviceSize;
    [[nodiscard]] auto GetStats() const noexcept -> const GpuAllocatorStats& { return stats_; }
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
    [[nodiscard]] auto GetCompatibleMemoryTypes(std::uint32_t memoryTypeBits,
                                                GpuMemoryDomain domain) const noexcept
        -> std::uint32_t;

  private:
    [[nodiscard]] auto Allocate(const VkMemoryRequirements& requirements,
                                const GpuAllocationCreateInfo& createInfo,
                                VkBuffer dedicatedBuffer = VK_NULL_HANDLE,
                                VkImage dedicatedImage = VK_NULL_HANDLE) -> Result<GpuAllocation>;

    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VmaAllocator allocator_ = nullptr;
    VkPhysicalDeviceMemoryProperties memoryProperties_{};
    GpuAllocatorStats stats_{};
    std::uint64_t nextCreationSerial_ = 1;
    bool supportsDeviceLocalHostVisible_ = false;
    bool supportsBufferDeviceAddress_ = false;
    bool supportsMemoryBudget_ = false;
};

} // namespace duct::rhi::vulkan
