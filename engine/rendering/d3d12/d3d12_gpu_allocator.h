#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_gpu_diagnostics.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>
#include <dxgi.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace D3D12MA {
class Allocation;
class Allocator;
} // namespace D3D12MA

namespace duct::rhi::d3d12 {

enum class D3D12GpuAllocationDomain : std::uint8_t {
    DeviceLocal,
    DeviceLocalHostVisible,
    Upload,
    Readback,
    TransientFrame,
    BackendPrivate,
    Count,
};

enum class D3D12GpuAllocationResourceKind : std::uint8_t {
    Buffer,
    Texture,
    BackendPrivate,
};

constexpr auto kD3D12GpuAllocationDomainCount =
    static_cast<std::size_t>(D3D12GpuAllocationDomain::Count);

[[nodiscard]] auto ToString(D3D12GpuAllocationDomain domain) noexcept -> const char*;
[[nodiscard]] auto ToString(D3D12GpuAllocationResourceKind kind) noexcept -> const char*;
[[nodiscard]] auto DomainForMemoryUsage(MemoryUsage usage) noexcept -> D3D12GpuAllocationDomain;
[[nodiscard]] auto DomainForGpuMemoryDomain(GpuMemoryDomain domain) noexcept
    -> D3D12GpuAllocationDomain;
[[nodiscard]] auto RequiresD3D12GpuVirtualAddress(const BufferDesc& desc) noexcept -> bool;

struct D3D12GpuAllocationPolicy {
    D3D12_HEAP_TYPE heapType = D3D12_HEAP_TYPE_DEFAULT;
    bool cpuVisible = false;
    bool prefersDeviceLocal = true;
};

[[nodiscard]] auto BuildD3D12GpuAllocationPolicy(D3D12GpuAllocationDomain domain) noexcept
    -> D3D12GpuAllocationPolicy;

struct D3D12GpuAllocationCreateInfo {
    std::uint64_t size = 0;
    std::uint64_t alignment = 0;
    D3D12GpuAllocationDomain domain = D3D12GpuAllocationDomain::DeviceLocal;
    D3D12GpuAllocationResourceKind resourceKind = D3D12GpuAllocationResourceKind::Buffer;
    const char* debugName = nullptr;
    GpuMemoryBudgetClass budgetClass = GpuMemoryBudgetClass::Default;
    D3D12_HEAP_FLAGS heapFlags = D3D12_HEAP_FLAG_NONE;
};

[[nodiscard]] auto MakeD3D12BackingAllocationCreateInfo(const RhiBackingBlockDesc& desc)
    -> Result<D3D12GpuAllocationCreateInfo>;
[[nodiscard]] auto MakeD3D12BufferAllocationCreateInfo(const BufferDesc& desc)
    -> Result<D3D12GpuAllocationCreateInfo>;
[[nodiscard]] auto MakeD3D12TextureAllocationCreateInfo(const TextureDesc& desc)
    -> Result<D3D12GpuAllocationCreateInfo>;
[[nodiscard]] auto MakeD3D12BufferResourceDesc(const BufferDesc& desc)
    -> Result<D3D12_RESOURCE_DESC>;
[[nodiscard]] auto MakeD3D12TextureResourceDesc(const TextureDesc& desc)
    -> Result<D3D12_RESOURCE_DESC>;
[[nodiscard]] auto MakeD3D12OptimizedClearValue(const TextureDesc& desc)
    -> Result<std::optional<D3D12_CLEAR_VALUE>>;
[[nodiscard]] auto D3D12PlacedResourceCompatibilityMask(RhiPlacedResourceKind resourceKind,
                                                        GpuMemoryDomain domain,
                                                        const D3D12_RESOURCE_DESC& resourceDesc)
    -> Result<std::uint32_t>;

struct D3D12GpuAllocatorStats {
    std::uint32_t liveAllocationCount = 0;
    std::uint32_t residencyRiskPlacementCount = 0;
    std::uint64_t liveBytes = 0;
    std::array<std::uint64_t, kD3D12GpuAllocationDomainCount> liveBytesByDomain{};
    std::vector<GpuPressureDiagnostic> placementDiagnostics{};

    void RecordAllocation(D3D12GpuAllocationDomain domain, std::uint64_t size) noexcept;
    void RecordRelease(D3D12GpuAllocationDomain domain, std::uint64_t size) noexcept;
    void RecordResidencyRiskPlacement(D3D12GpuAllocationDomain domain,
                                      D3D12GpuAllocationResourceKind resourceKind,
                                      const char* debugName, std::uint64_t size);
    [[nodiscard]] auto CapturePlacementDiagnostics() const -> std::vector<GpuPressureDiagnostic>;
    [[nodiscard]] auto LiveBytesForDomain(D3D12GpuAllocationDomain domain) const noexcept
        -> std::uint64_t;
};

struct D3D12GpuAllocatorCapabilities {
    bool uma = false;
    bool cacheCoherentUma = false;
    bool gpuUploadHeapSupported = false;
    bool cpuVisibleDeviceLocalDirectWrite = false;
    bool bufferGpuVirtualAddress = false;
};

struct D3D12GpuBudgetSnapshot {
    bool supported = false;
    std::uint64_t localUsage = 0;
    std::uint64_t localBudget = 0;
    std::uint64_t nonLocalUsage = 0;
    std::uint64_t nonLocalBudget = 0;
    std::string diagnostic;
};

struct D3D12GpuAllocatorInitInfo {
    IDXGIAdapter* adapter = nullptr;
    ID3D12Device* device = nullptr;
    bool enableDebugLabels = false;
    bool enableGpuVirtualAddress = true;
};

class D3D12GpuAllocation {
  public:
    D3D12GpuAllocation() noexcept = default;
    ~D3D12GpuAllocation();

    D3D12GpuAllocation(const D3D12GpuAllocation&) = delete;
    auto operator=(const D3D12GpuAllocation&) -> D3D12GpuAllocation& = delete;
    D3D12GpuAllocation(D3D12GpuAllocation&& other) noexcept;
    auto operator=(D3D12GpuAllocation&& other) noexcept -> D3D12GpuAllocation&;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return allocation_ != nullptr; }
    [[nodiscard]] auto GetSize() const noexcept -> std::uint64_t { return size_; }
    [[nodiscard]] auto GetOffset() const noexcept -> std::uint64_t { return offset_; }
    [[nodiscard]] auto GetDomain() const noexcept -> D3D12GpuAllocationDomain { return domain_; }
    [[nodiscard]] auto GetResourceKind() const noexcept -> D3D12GpuAllocationResourceKind {
        return resourceKind_;
    }
    [[nodiscard]] auto GetCreationSerial() const noexcept -> std::uint64_t {
        return creationSerial_;
    }
    [[nodiscard]] auto GetBudgetClass() const noexcept -> GpuMemoryBudgetClass {
        return budgetClass_;
    }
    [[nodiscard]] auto IsCpuVisible() const noexcept { return cpuVisible_; }
    [[nodiscard]] auto IsCommittedResourceHeap() const noexcept { return committedResourceHeap_; }
    [[nodiscard]] auto GetDebugName() const noexcept -> const std::string& { return debugName_; }

  private:
    friend class D3D12GpuAllocator;

    D3D12GpuAllocation(D3D12MA::Allocation* allocation, std::uint64_t size, std::uint64_t offset,
                       D3D12GpuAllocationDomain domain, D3D12GpuAllocationResourceKind resourceKind,
                       std::string debugName, std::uint64_t creationSerial,
                       GpuMemoryBudgetClass budgetClass, bool cpuVisible,
                       bool committedResourceHeap);

    void ResetNoRelease() noexcept;

    D3D12MA::Allocation* allocation_ = nullptr;
    std::uint64_t size_ = 0;
    std::uint64_t offset_ = 0;
    D3D12GpuAllocationDomain domain_ = D3D12GpuAllocationDomain::DeviceLocal;
    D3D12GpuAllocationResourceKind resourceKind_ = D3D12GpuAllocationResourceKind::Buffer;
    std::string debugName_;
    std::uint64_t creationSerial_ = 0;
    GpuMemoryBudgetClass budgetClass_ = GpuMemoryBudgetClass::Default;
    bool cpuVisible_ = false;
    bool committedResourceHeap_ = false;
};

struct D3D12GpuResourceAllocation {
    D3D12GpuAllocation allocation{};
    Microsoft::WRL::ComPtr<ID3D12Resource> resource{};
};

class D3D12GpuAllocator {
  public:
    D3D12GpuAllocator() noexcept = default;
    ~D3D12GpuAllocator();

    D3D12GpuAllocator(const D3D12GpuAllocator&) = delete;
    auto operator=(const D3D12GpuAllocator&) -> D3D12GpuAllocator& = delete;

    D3D12GpuAllocator(D3D12GpuAllocator&& other) noexcept;
    auto operator=(D3D12GpuAllocator&& other) noexcept -> D3D12GpuAllocator&;

    [[nodiscard]] auto Init(const D3D12GpuAllocatorInitInfo& initInfo) -> Result<void>;
    [[nodiscard]] auto Reset() -> Result<void>;

    [[nodiscard]] auto AllocateBackingBlock(const RhiBackingBlockDesc& desc)
        -> Result<D3D12GpuAllocation>;
    [[nodiscard]] auto CreateCommittedResource(const D3D12GpuAllocationCreateInfo& createInfo,
                                               const D3D12_RESOURCE_DESC& resourceDesc,
                                               D3D12_RESOURCE_STATES initialState,
                                               const D3D12_CLEAR_VALUE* optimizedClearValue)
        -> Result<D3D12GpuResourceAllocation>;
    [[nodiscard]] auto CreatePlacedResource(D3D12GpuAllocation& backingAllocation,
                                            std::uint64_t offset,
                                            const D3D12_RESOURCE_DESC& resourceDesc,
                                            D3D12_RESOURCE_STATES initialState,
                                            const D3D12_CLEAR_VALUE* optimizedClearValue)
        -> Result<Microsoft::WRL::ComPtr<ID3D12Resource>>;
    void Release(D3D12GpuAllocation& allocation) noexcept;
    void Release(D3D12GpuResourceAllocation& allocation) noexcept;
    [[nodiscard]] auto SampleBudget() const -> D3D12GpuBudgetSnapshot;

    [[nodiscard]] auto GetStats() const noexcept -> const D3D12GpuAllocatorStats& { return stats_; }
    [[nodiscard]] auto GetCapabilities() const noexcept -> const D3D12GpuAllocatorCapabilities& {
        return capabilities_;
    }
    [[nodiscard]] auto IsInitialized() const noexcept -> bool { return allocator_ != nullptr; }

  private:
    D3D12MA::Allocator* allocator_ = nullptr;
    D3D12GpuAllocatorStats stats_{};
    D3D12GpuAllocatorCapabilities capabilities_{};
    std::uint64_t nextCreationSerial_ = 1;
    bool enableDebugLabels_ = false;
};

} // namespace duct::rhi::d3d12
