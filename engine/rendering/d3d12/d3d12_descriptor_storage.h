#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_gpu_diagnostics.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <directx/d3d12.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace duct::rhi::d3d12 {

enum class DescriptorHeapKind : std::uint8_t {
    View,
    Sampler,
};

struct DescriptorStorageBudget {
    std::uint32_t viewDescriptors = 4096;
    std::uint32_t samplerDescriptors = 1024;
    std::uint32_t indexedVersions = 0;
    IndexedTableReservation indexedTable{};
};

struct DescriptorAllocation {
    DescriptorHeapKind kind = DescriptorHeapKind::View;
    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    D3D12_CPU_DESCRIPTOR_HANDLE cpu{};
    D3D12_GPU_DESCRIPTOR_HANDLE gpu{};
};

// A sampler array is one immutable, contiguous table, shared by equal native states.
struct SamplerDescriptorTable {
    std::vector<D3D12_SAMPLER_DESC> states;
    std::vector<DescriptorAllocation> descriptors;
    std::uint64_t lastUseFence = 0;
};

[[nodiscard]] auto ValidateBindlessTier(D3D12_RESOURCE_BINDING_TIER tier, const char* tableRole)
    -> Result<void>;

// Backend-private D3D12 descriptor storage for fixed-budget shader-visible heaps.
// Allocations carry generation numbers for stale-handle rejection. Descriptors
// referenced by submitted GPU work must be retired with a non-zero fence and are
// recycled only after ReleaseCompleted observes that fence.
class DescriptorStorage {
  public:
    DescriptorStorage() noexcept = default;

    DescriptorStorage(const DescriptorStorage&) = delete;
    auto operator=(const DescriptorStorage&) -> DescriptorStorage& = delete;
    DescriptorStorage(DescriptorStorage&&) noexcept = default;
    auto operator=(DescriptorStorage&&) noexcept -> DescriptorStorage& = default;

    [[nodiscard]] static auto Create(ID3D12Device& device, DescriptorStorageBudget budget = {})
        -> Result<DescriptorStorage>;

    [[nodiscard]] auto Allocate(DescriptorHeapKind kind) -> Result<DescriptorAllocation>;
    [[nodiscard]] auto ClaimIndexedVersion(std::uint32_t version) -> Result<void>;
    void ReleaseIndexedVersion(std::uint32_t version, std::uint64_t fence) noexcept;
    [[nodiscard]] auto IndexedDescriptor(DescriptorHeapKind kind, std::uint32_t version,
                                         std::uint32_t element = 0) const noexcept
        -> DescriptorAllocation;
    // Descriptor tables require contiguous heap entries. Each returned element retains its own
    // generation and retirement contract; a failed range allocation changes no slots.
    [[nodiscard]] auto AllocateRange(DescriptorHeapKind kind, std::uint32_t count)
        -> Result<std::vector<DescriptorAllocation>>;
    [[nodiscard]] auto AcquireSamplerTable(ID3D12Device& device,
                                           std::span<const D3D12_SAMPLER_DESC> states)
        -> Result<std::shared_ptr<SamplerDescriptorTable>>;
    void ReleaseSamplerTable(std::shared_ptr<SamplerDescriptorTable>& table,
                             std::uint64_t lastUseFence) noexcept;
    // Releases a live allocation only when the caller has proven no submitted GPU work can
    // reference it. Descriptors that may have been referenced by submitted work must use
    // Retire(non-zero fenceValue) followed by ReleaseCompleted.
    [[nodiscard]] auto ReleaseUnreferenced(DescriptorAllocation allocation) -> Result<void>;
    [[nodiscard]] auto Retire(DescriptorAllocation allocation, std::uint64_t fenceValue)
        -> Result<void>;
    void ReleaseCompleted(std::uint64_t completedFenceValue) noexcept;

    [[nodiscard]] auto IsLive(DescriptorAllocation allocation) const noexcept -> bool;
    [[nodiscard]] auto LiveCount(DescriptorHeapKind kind) const noexcept -> std::uint32_t;
    [[nodiscard]] auto Capacity(DescriptorHeapKind kind) const noexcept -> std::uint32_t;
    [[nodiscard]] auto HighWaterMark(DescriptorHeapKind kind) const noexcept -> std::uint32_t;
    [[nodiscard]] auto FreeCount(DescriptorHeapKind kind) const noexcept -> std::uint32_t;
    [[nodiscard]] auto CaptureDescriptorHeapDiagnostics() const noexcept
        -> DescriptorHeapDiagnostics;
    [[nodiscard]] const DescriptorStorageBudget& Budget() const noexcept { return budget_; }

    [[nodiscard]] auto ViewHeap() const noexcept -> ID3D12DescriptorHeap* {
        return viewHeap_.heap.Get();
    }

    [[nodiscard]] auto SamplerHeap() const noexcept -> ID3D12DescriptorHeap* {
        return samplerHeap_.heap.Get();
    }

  private:
    enum class SlotState : std::uint8_t {
        Free,
        Live,
        Retired,
    };

    struct Slot {
        std::uint32_t generation = 1;
        SlotState state = SlotState::Free;
        std::uint64_t retireFenceValue = 0;
    };

    struct HeapState {
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap;
        std::uint32_t descriptorSize = 0;
        std::uint32_t highWaterMark = 0;
        std::vector<Slot> slots;
        std::vector<std::uint32_t> freeList;
    };

    DescriptorStorage(DescriptorStorageBudget budget, HeapState viewHeap, HeapState samplerHeap);

    [[nodiscard]] static auto CreateHeap(ID3D12Device& device, DescriptorHeapKind kind,
                                         std::uint32_t capacity, std::uint32_t indexed)
        -> Result<HeapState>;

    [[nodiscard]] auto Heap(DescriptorHeapKind kind) noexcept -> HeapState&;
    [[nodiscard]] auto Heap(DescriptorHeapKind kind) const noexcept -> const HeapState&;
    [[nodiscard]] auto HandleFor(DescriptorHeapKind kind, std::uint32_t index) const
        -> DescriptorAllocation;
    static void AdvanceGeneration(Slot& slot) noexcept;

    DescriptorStorageBudget budget_{};
    HeapState viewHeap_;
    HeapState samplerHeap_;
    std::vector<std::shared_ptr<SamplerDescriptorTable>> samplerTables_;
    std::uint64_t completedFence_ = 0;
    struct IndexedVersion {
        std::uint64_t retirement = 0;
        bool live = false;
    };
    std::vector<IndexedVersion> indexedVersions_;
};

} // namespace duct::rhi::d3d12
