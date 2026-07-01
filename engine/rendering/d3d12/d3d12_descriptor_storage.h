#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_gpu_diagnostics.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <cstdint>
#include <vector>

namespace duct::rhi::d3d12 {

enum class D3D12DescriptorHeapKind : std::uint8_t {
    View,
    Sampler,
};

struct D3D12DescriptorStorageBudget {
    std::uint32_t viewDescriptors = 4096;
    std::uint32_t samplerDescriptors = 1024;
};

struct D3D12DescriptorAllocation {
    D3D12DescriptorHeapKind kind = D3D12DescriptorHeapKind::View;
    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    D3D12_CPU_DESCRIPTOR_HANDLE cpu{};
    D3D12_GPU_DESCRIPTOR_HANDLE gpu{};
};

[[nodiscard]] auto ValidateD3D12BindlessTier(D3D12_RESOURCE_BINDING_TIER tier,
                                             const char* tableRole) -> Result<void>;

// Backend-private D3D12 descriptor storage for fixed-budget shader-visible heaps.
// Allocations carry generation numbers for stale-handle rejection. Descriptors
// referenced by submitted GPU work must be retired with a non-zero fence and are
// recycled only after ReleaseCompleted observes that fence.
class D3D12DescriptorStorage {
  public:
    D3D12DescriptorStorage() noexcept = default;

    D3D12DescriptorStorage(const D3D12DescriptorStorage&) = delete;
    auto operator=(const D3D12DescriptorStorage&) -> D3D12DescriptorStorage& = delete;
    D3D12DescriptorStorage(D3D12DescriptorStorage&&) noexcept = default;
    auto operator=(D3D12DescriptorStorage&&) noexcept -> D3D12DescriptorStorage& = default;

    [[nodiscard]] static auto Create(ID3D12Device& device, D3D12DescriptorStorageBudget budget = {})
        -> Result<D3D12DescriptorStorage>;

    [[nodiscard]] auto Allocate(D3D12DescriptorHeapKind kind) -> Result<D3D12DescriptorAllocation>;
    // Releases a live allocation only when the caller has proven no submitted GPU work can
    // reference it. Descriptors that may have been referenced by submitted work must use
    // Retire(non-zero fenceValue) followed by ReleaseCompleted.
    [[nodiscard]] auto ReleaseUnreferenced(D3D12DescriptorAllocation allocation) -> Result<void>;
    [[nodiscard]] auto Retire(D3D12DescriptorAllocation allocation, std::uint64_t fenceValue)
        -> Result<void>;
    void ReleaseCompleted(std::uint64_t completedFenceValue) noexcept;

    [[nodiscard]] auto IsLive(D3D12DescriptorAllocation allocation) const noexcept -> bool;
    [[nodiscard]] auto LiveCount(D3D12DescriptorHeapKind kind) const noexcept -> std::uint32_t;
    [[nodiscard]] auto Capacity(D3D12DescriptorHeapKind kind) const noexcept -> std::uint32_t;
    [[nodiscard]] auto HighWaterMark(D3D12DescriptorHeapKind kind) const noexcept -> std::uint32_t;
    [[nodiscard]] auto FreeCount(D3D12DescriptorHeapKind kind) const noexcept -> std::uint32_t;
    [[nodiscard]] auto CaptureDescriptorHeapDiagnostics() const noexcept
        -> RhiDescriptorHeapDiagnostics;
    [[nodiscard]] const D3D12DescriptorStorageBudget& Budget() const noexcept { return budget_; }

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

    D3D12DescriptorStorage(D3D12DescriptorStorageBudget budget, HeapState viewHeap,
                           HeapState samplerHeap);

    [[nodiscard]] static auto CreateHeap(ID3D12Device& device, D3D12DescriptorHeapKind kind,
                                         std::uint32_t capacity) -> Result<HeapState>;

    [[nodiscard]] auto Heap(D3D12DescriptorHeapKind kind) noexcept -> HeapState&;
    [[nodiscard]] auto Heap(D3D12DescriptorHeapKind kind) const noexcept -> const HeapState&;
    [[nodiscard]] auto HandleFor(D3D12DescriptorHeapKind kind, std::uint32_t index) const
        -> D3D12DescriptorAllocation;
    static void AdvanceGeneration(Slot& slot) noexcept;

    D3D12DescriptorStorageBudget budget_{};
    HeapState viewHeap_;
    HeapState samplerHeap_;
};

} // namespace duct::rhi::d3d12
