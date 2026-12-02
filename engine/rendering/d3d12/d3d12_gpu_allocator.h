#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_gpu_allocation_internal.h"
#include "engine/rendering/rhi/rhi_gpu_diagnostics.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <directx/d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace D3D12MA {
class Allocation;
class Allocator;
} // namespace D3D12MA

namespace duct::rhi::d3d12 {

[[nodiscard]] auto RequiresGpuVirtualAddress(const BufferDesc& desc) noexcept -> bool;

struct GpuAllocationPolicy {
    D3D12_HEAP_TYPE heapType = D3D12_HEAP_TYPE_DEFAULT;
    bool cpuVisible = false;
    bool prefersDeviceLocal = true;
};

[[nodiscard]] auto BuildGpuAllocationPolicy(GpuAllocationDomain domain) noexcept
    -> GpuAllocationPolicy;

struct GpuAllocationCreateInfo {
    std::uint64_t size = 0;
    std::uint64_t alignment = 0;
    GpuAllocationDomain domain = GpuAllocationDomain::DeviceLocal;
    GpuAllocationResourceKind resourceKind = GpuAllocationResourceKind::Buffer;
    const char* debugName = nullptr;
    GpuMemoryBudgetClass budgetClass = GpuMemoryBudgetClass::Default;
    D3D12_HEAP_FLAGS heapFlags = D3D12_HEAP_FLAG_NONE;
};

[[nodiscard]] auto MakeBackingAllocationCreateInfo(const BackingBlockDesc& desc)
    -> Result<GpuAllocationCreateInfo>;
[[nodiscard]] auto MakeBufferAllocationCreateInfo(const BufferDesc& desc)
    -> Result<GpuAllocationCreateInfo>;
[[nodiscard]] auto MakeTextureAllocationCreateInfo(const TextureDesc& desc)
    -> Result<GpuAllocationCreateInfo>;
[[nodiscard]] auto MakeBufferResourceDesc(const BufferDesc& desc) -> Result<D3D12_RESOURCE_DESC>;
[[nodiscard]] auto MakeTextureResourceDesc(const TextureDesc& desc) -> Result<D3D12_RESOURCE_DESC>;
[[nodiscard]] auto MakeOptimizedClearValue(const TextureDesc& desc)
    -> Result<std::optional<D3D12_CLEAR_VALUE>>;
[[nodiscard]] auto
MergeD3D12PlacedRequirements(std::span<const PlacedResourceRequirements> requirements,
                             D3D12_RESOURCE_HEAP_TIER tier) -> Result<MergedBackingRequirement>;

[[nodiscard]] auto PlacedResourceCompatibilityMask(PlacedResourceKind resourceKind,
                                                   GpuMemoryDomain domain,
                                                   const D3D12_RESOURCE_DESC& resourceDesc)
    -> Result<std::uint32_t>;
[[nodiscard]] auto PlacedHeapClassFromKey(std::uint32_t key) noexcept -> PlacedHeapClass;
inline constexpr std::uint32_t kMixedDefaultHeapKey = UINT32_MAX;

struct GpuAllocatorStats {
    std::uint32_t liveAllocationCount = 0;
    std::uint32_t residencyRiskPlacementCount = 0;
    std::uint64_t liveBytes = 0;
    std::array<std::uint64_t, kGpuAllocationDomainCount> liveBytesByDomain{};
    std::vector<GpuPressureDiagnostic> placementDiagnostics{};

    void RecordAllocation(GpuAllocationDomain domain, std::uint64_t size) noexcept;
    void RecordRelease(GpuAllocationDomain domain, std::uint64_t size) noexcept;
    void RecordResidencyRiskPlacement(GpuAllocationDomain domain,
                                      GpuAllocationResourceKind resourceKind, const char* debugName,
                                      std::uint64_t size);
    [[nodiscard]] auto CapturePlacementDiagnostics() const -> std::vector<GpuPressureDiagnostic>;
    [[nodiscard]] auto LiveBytesForDomain(GpuAllocationDomain domain) const noexcept
        -> std::uint64_t;
};

struct GpuAllocatorCapabilities {
    bool uma = false;
    bool cacheCoherentUma = false;
    bool gpuUploadHeapSupported = false;
    bool cpuVisibleDeviceLocalDirectWrite = false;
    bool bufferGpuVirtualAddress = false;
};

struct GpuBudgetSnapshot {
    bool supported = false;
    std::uint64_t localUsage = 0;
    std::uint64_t localBudget = 0;
    std::uint64_t nonLocalUsage = 0;
    std::uint64_t nonLocalBudget = 0;
    std::string diagnostic;
    std::string nonLocalDiagnostic;
};

// Map a backend-private DXGI budget sample into the public RHI snapshot. Unsupported
// samples become an explicit unsupported diagnostic with no heaps and Normal pressure.
[[nodiscard]] auto BuildMemoryBudgetSnapshot(const GpuBudgetSnapshot& budget)
    -> GpuMemoryBudgetSnapshot;

struct GpuAllocatorInitInfo {
    IDXGIAdapter* adapter = nullptr;
    ID3D12Device* device = nullptr;
    bool enableDebugLabels = false;
    bool enableGpuVirtualAddress = true;
};

class GpuAllocation {
  public:
    GpuAllocation() noexcept = default;
    ~GpuAllocation();

    GpuAllocation(const GpuAllocation&) = delete;
    auto operator=(const GpuAllocation&) -> GpuAllocation& = delete;
    GpuAllocation(GpuAllocation&& other) noexcept;
    auto operator=(GpuAllocation&& other) noexcept -> GpuAllocation&;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return allocation_ != nullptr; }
    [[nodiscard]] auto GetSize() const noexcept -> std::uint64_t { return size_; }
    [[nodiscard]] auto GetOffset() const noexcept -> std::uint64_t { return offset_; }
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
    [[nodiscard]] auto IsCpuVisible() const noexcept { return cpuVisible_; }
    [[nodiscard]] auto NativeHeapIdentity() const noexcept -> std::uintptr_t;
    [[nodiscard]] auto NativeBackingCapacity() const noexcept -> std::uint64_t;
    [[nodiscard]] auto IsCommittedResourceHeap() const noexcept { return committedResourceHeap_; }
    [[nodiscard]] auto GetDebugName() const noexcept -> const std::string& { return debugName_; }

  private:
    friend class GpuAllocator;

    GpuAllocation(D3D12MA::Allocation* allocation, std::uint64_t size, std::uint64_t offset,
                  GpuAllocationDomain domain, GpuAllocationResourceKind resourceKind,
                  std::string debugName, std::uint64_t creationSerial,
                  GpuMemoryBudgetClass budgetClass, bool cpuVisible, bool committedResourceHeap);

    void ResetNoRelease() noexcept;

    D3D12MA::Allocation* allocation_ = nullptr;
    std::uint64_t size_ = 0;
    std::uint64_t offset_ = 0;
    GpuAllocationDomain domain_ = GpuAllocationDomain::DeviceLocal;
    GpuAllocationResourceKind resourceKind_ = GpuAllocationResourceKind::Buffer;
    std::string debugName_;
    std::uint64_t creationSerial_ = 0;
    GpuMemoryBudgetClass budgetClass_ = GpuMemoryBudgetClass::Default;
    bool cpuVisible_ = false;
    bool committedResourceHeap_ = false;
};

struct GpuResourceAllocation {
    GpuAllocation allocation{};
    Microsoft::WRL::ComPtr<ID3D12Resource> resource{};
};

class GpuAllocator {
  public:
    GpuAllocator() noexcept = default;
    ~GpuAllocator();

    GpuAllocator(const GpuAllocator&) = delete;
    auto operator=(const GpuAllocator&) -> GpuAllocator& = delete;

    GpuAllocator(GpuAllocator&& other) noexcept;
    auto operator=(GpuAllocator&& other) noexcept -> GpuAllocator&;

    [[nodiscard]] auto Init(const GpuAllocatorInitInfo& initInfo) -> Result<void>;
    [[nodiscard]] auto Reset() -> Result<void>;

    [[nodiscard]] auto AllocateBackingBlock(const BackingBlockDesc& desc) -> Result<GpuAllocation>;
    [[nodiscard]] auto CreateCommittedResource(const GpuAllocationCreateInfo& createInfo,
                                               const D3D12_RESOURCE_DESC& resourceDesc,
                                               D3D12_RESOURCE_STATES initialState,
                                               const D3D12_CLEAR_VALUE* optimizedClearValue)
        -> Result<GpuResourceAllocation>;
    [[nodiscard]] auto CreatePlacedResource(GpuAllocation& backingAllocation, std::uint64_t offset,
                                            const D3D12_RESOURCE_DESC& resourceDesc,
                                            D3D12_RESOURCE_STATES initialState,
                                            const D3D12_CLEAR_VALUE* optimizedClearValue)
        -> Result<Microsoft::WRL::ComPtr<ID3D12Resource>>;
    void Release(GpuAllocation& allocation) noexcept;
    void Release(GpuResourceAllocation& allocation) noexcept;
    [[nodiscard]] auto SampleBudget() const -> GpuBudgetSnapshot;
    [[nodiscard]] auto SupportsBudgetQueries() const noexcept -> bool {
        return budgetAdapter_ != nullptr;
    }

    [[nodiscard]] auto GetStats() const noexcept -> const GpuAllocatorStats& { return stats_; }
    [[nodiscard]] auto GetCapabilities() const noexcept -> const GpuAllocatorCapabilities& {
        return capabilities_;
    }
    [[nodiscard]] auto IsInitialized() const noexcept -> bool { return allocator_ != nullptr; }

  private:
    D3D12MA::Allocator* allocator_ = nullptr;
    GpuAllocatorStats stats_{};
    GpuAllocatorCapabilities capabilities_{};
    Microsoft::WRL::ComPtr<IDXGIAdapter3> budgetAdapter_;
    std::uint64_t nextCreationSerial_ = 1;
    bool enableDebugLabels_ = false;
};

} // namespace duct::rhi::d3d12
