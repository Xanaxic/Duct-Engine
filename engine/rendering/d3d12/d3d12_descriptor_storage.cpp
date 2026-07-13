#include "d3d12_descriptor_storage.h"

#include "engine/core/error/assert.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>

namespace duct::rhi::d3d12 {

namespace {

[[nodiscard]] auto HResultMessage(const char* operation, HRESULT result) -> std::string {
    char buffer[176]{};
    std::snprintf(buffer, sizeof(buffer), "%s failed (HRESULT=0x%08X)", operation,
                  static_cast<unsigned int>(static_cast<unsigned long>(result)));
    return std::string(buffer);
}

[[nodiscard]] auto HeapName(D3D12DescriptorHeapKind kind) noexcept -> const char* {
    switch (kind) {
    case D3D12DescriptorHeapKind::View:
        return "CBV/SRV/UAV";
    case D3D12DescriptorHeapKind::Sampler:
        return "SAMPLER";
    }
    return "unknown";
}

[[nodiscard]] auto IsKnownHeapKind(D3D12DescriptorHeapKind kind) noexcept -> bool {
    return kind == D3D12DescriptorHeapKind::View || kind == D3D12DescriptorHeapKind::Sampler;
}

[[nodiscard]] auto HeapType(D3D12DescriptorHeapKind kind) noexcept -> D3D12_DESCRIPTOR_HEAP_TYPE {
    switch (kind) {
    case D3D12DescriptorHeapKind::View:
        return D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    case D3D12DescriptorHeapKind::Sampler:
        return D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
    }
    ::duct::Fatal("D3D12DescriptorStorage", "unknown descriptor heap kind");
}

[[nodiscard]] auto ValidateBudget(const D3D12DescriptorStorageBudget& budget) -> Result<void> {
    if (budget.viewDescriptors == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12DescriptorStorageBudget.viewDescriptors must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (budget.samplerDescriptors == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12DescriptorStorageBudget.samplerDescriptors must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ExhaustedMessage(D3D12DescriptorHeapKind kind, std::uint32_t capacity,
                                    std::uint32_t highWater) -> std::string {
    return std::string("D3D12 descriptor heap exhausted: type=") + HeapName(kind) +
           ", capacity=" + std::to_string(capacity) + ", highWater=" + std::to_string(highWater);
}

} // namespace

auto ValidateD3D12BindlessTier(D3D12_RESOURCE_BINDING_TIER tier, const char* tableRole)
    -> Result<void> {
    if (tier != D3D12_RESOURCE_BINDING_TIER_3) {
        std::string message =
            "D3D12 bindless material/scene table requires Resource Binding Tier 3";
        message += ": table=";
        message += tableRole ? tableRole : "<unnamed>";
        return Result<void>::Err(ErrorCode::InvalidData, std::move(message),
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

D3D12DescriptorStorage::D3D12DescriptorStorage(D3D12DescriptorStorageBudget budget,
                                               HeapState viewHeap, HeapState samplerHeap)
    : budget_(budget), viewHeap_(std::move(viewHeap)), samplerHeap_(std::move(samplerHeap)) {}

auto D3D12DescriptorStorage::CreateHeap(ID3D12Device& device, D3D12DescriptorHeapKind kind,
                                        std::uint32_t capacity) -> Result<HeapState> {
    D3D12_DESCRIPTOR_HEAP_DESC desc{};
    desc.Type = HeapType(kind);
    desc.NumDescriptors = capacity;
    desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;

    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap;
    const HRESULT result = device.CreateDescriptorHeap(&desc, IID_PPV_ARGS(heap.GetAddressOf()));
    if (FAILED(result)) {
        return Result<HeapState>::Err(ErrorCode::DescriptorPoolExhausted,
                                      HResultMessage("ID3D12Device::CreateDescriptorHeap", result),
                                      duct::ErrorSubsystem::Rendering);
    }

    HeapState state;
    state.heap = std::move(heap);
    state.descriptorSize = device.GetDescriptorHandleIncrementSize(desc.Type);
    state.slots.resize(capacity);
    state.freeList.reserve(capacity);
    for (std::uint32_t i = 0; i < capacity; ++i) {
        state.freeList.push_back(capacity - 1u - i);
    }
    return Result<HeapState>::Ok(std::move(state));
}

auto D3D12DescriptorStorage::Create(ID3D12Device& device, D3D12DescriptorStorageBudget budget)
    -> Result<D3D12DescriptorStorage> {
    auto budgetResult = ValidateBudget(budget);
    if (budgetResult.IsErr()) {
        return Result<D3D12DescriptorStorage>::Err(std::move(budgetResult).TakeError());
    }

    auto viewHeapResult = CreateHeap(device, D3D12DescriptorHeapKind::View, budget.viewDescriptors);
    if (viewHeapResult.IsErr()) {
        return Result<D3D12DescriptorStorage>::Err(std::move(viewHeapResult).TakeError());
    }

    auto samplerHeapResult =
        CreateHeap(device, D3D12DescriptorHeapKind::Sampler, budget.samplerDescriptors);
    if (samplerHeapResult.IsErr()) {
        return Result<D3D12DescriptorStorage>::Err(std::move(samplerHeapResult).TakeError());
    }

    return Result<D3D12DescriptorStorage>::Ok(D3D12DescriptorStorage(
        budget, std::move(viewHeapResult).Unwrap(), std::move(samplerHeapResult).Unwrap()));
}

auto D3D12DescriptorStorage::Allocate(D3D12DescriptorHeapKind kind)
    -> Result<D3D12DescriptorAllocation> {
    if (!IsKnownHeapKind(kind)) {
        return Result<D3D12DescriptorAllocation>::Err(
            ErrorCode::InvalidData,
            "D3D12 descriptor allocation requested an unknown descriptor heap kind",
            duct::ErrorSubsystem::Rendering);
    }

    HeapState& heap = Heap(kind);
    if (heap.freeList.empty()) {
        return Result<D3D12DescriptorAllocation>::Err(
            ErrorCode::DescriptorPoolExhausted,
            ExhaustedMessage(kind, static_cast<std::uint32_t>(heap.slots.size()),
                             heap.highWaterMark),
            duct::ErrorSubsystem::Rendering);
    }

    const std::uint32_t index = heap.freeList.back();
    heap.freeList.pop_back();

    Slot& slot = heap.slots[index];
    if (slot.state != SlotState::Free) {
        return Result<D3D12DescriptorAllocation>::Err(
            ErrorCode::InvalidData, "D3D12 descriptor free list referenced a non-free slot",
            duct::ErrorSubsystem::Rendering);
    }
    slot.state = SlotState::Live;
    slot.retireFenceValue = 0;
    heap.highWaterMark = (std::max)(heap.highWaterMark, LiveCount(kind));
    return Result<D3D12DescriptorAllocation>::Ok(HandleFor(kind, index));
}

auto D3D12DescriptorStorage::ReleaseUnreferenced(D3D12DescriptorAllocation allocation)
    -> Result<void> {
    if (!IsKnownHeapKind(allocation.kind)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "D3D12 descriptor ReleaseUnreferenced received an unknown descriptor heap kind",
            duct::ErrorSubsystem::Rendering);
    }

    HeapState& heap = Heap(allocation.kind);
    if (allocation.index >= heap.slots.size()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "D3D12 descriptor ReleaseUnreferenced received an out-of-range index",
            duct::ErrorSubsystem::Rendering);
    }

    Slot& slot = heap.slots[allocation.index];
    if (slot.generation != allocation.generation) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 descriptor ReleaseUnreferenced rejected a stale generation",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (slot.state != SlotState::Live) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "D3D12 descriptor ReleaseUnreferenced requires a live allocation that the caller has "
            "proven is not referenced by submitted GPU work; submitted allocations must use "
            "Retire(non-zero fenceValue)",
            duct::ErrorSubsystem::Rendering);
    }

    AdvanceGeneration(slot);
    slot.state = SlotState::Free;
    slot.retireFenceValue = 0;
    heap.freeList.push_back(allocation.index);
    return Result<void>::Ok();
}

auto D3D12DescriptorStorage::Retire(D3D12DescriptorAllocation allocation, std::uint64_t fenceValue)
    -> Result<void> {
    if (!IsKnownHeapKind(allocation.kind)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 descriptor retire received an unknown descriptor heap kind",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (fenceValue == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 descriptor retire requires a non-zero fence value",
                                 duct::ErrorSubsystem::Rendering);
    }

    HeapState& heap = Heap(allocation.kind);
    if (allocation.index >= heap.slots.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 descriptor retire received an out-of-range index",
                                 duct::ErrorSubsystem::Rendering);
    }

    Slot& slot = heap.slots[allocation.index];
    if (slot.generation != allocation.generation) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 descriptor retire rejected a stale generation",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (slot.state != SlotState::Live) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 descriptor retire requires a live allocation",
                                 duct::ErrorSubsystem::Rendering);
    }

    slot.state = SlotState::Retired;
    slot.retireFenceValue = fenceValue;
    return Result<void>::Ok();
}

void D3D12DescriptorStorage::ReleaseCompleted(std::uint64_t completedFenceValue) noexcept {
    for (D3D12DescriptorHeapKind kind :
         {D3D12DescriptorHeapKind::View, D3D12DescriptorHeapKind::Sampler}) {
        HeapState& heap = Heap(kind);
        for (std::uint32_t index = 0; index < heap.slots.size(); ++index) {
            Slot& slot = heap.slots[index];
            if (slot.state == SlotState::Retired && slot.retireFenceValue <= completedFenceValue) {
                AdvanceGeneration(slot);
                slot.state = SlotState::Free;
                slot.retireFenceValue = 0;
                heap.freeList.push_back(index);
            }
        }
    }
}

auto D3D12DescriptorStorage::IsLive(D3D12DescriptorAllocation allocation) const noexcept -> bool {
    const HeapState& heap = Heap(allocation.kind);
    if (allocation.index >= heap.slots.size()) {
        return false;
    }
    const Slot& slot = heap.slots[allocation.index];
    return slot.state == SlotState::Live && slot.generation == allocation.generation;
}

auto D3D12DescriptorStorage::LiveCount(D3D12DescriptorHeapKind kind) const noexcept
    -> std::uint32_t {
    const HeapState& heap = Heap(kind);
    std::uint32_t count = 0;
    for (const Slot& slot : heap.slots) {
        if (slot.state == SlotState::Live) {
            ++count;
        }
    }
    return count;
}

auto D3D12DescriptorStorage::Capacity(D3D12DescriptorHeapKind kind) const noexcept
    -> std::uint32_t {
    return static_cast<std::uint32_t>(Heap(kind).slots.size());
}

auto D3D12DescriptorStorage::HighWaterMark(D3D12DescriptorHeapKind kind) const noexcept
    -> std::uint32_t {
    return Heap(kind).highWaterMark;
}

auto D3D12DescriptorStorage::FreeCount(D3D12DescriptorHeapKind kind) const noexcept
    -> std::uint32_t {
    return static_cast<std::uint32_t>(Heap(kind).freeList.size());
}

auto D3D12DescriptorStorage::CaptureDescriptorHeapDiagnostics() const noexcept
    -> RhiDescriptorHeapDiagnostics {
    auto captureHeap = [&](D3D12DescriptorHeapKind kind) {
        return RhiDescriptorHeapUsage{
            .capacity = Capacity(kind),
            .liveCount = LiveCount(kind),
            .highWaterMark = HighWaterMark(kind),
            .freeCount = FreeCount(kind),
        };
    };

    return RhiDescriptorHeapDiagnostics{
        .supported = true,
        .viewDescriptors = captureHeap(D3D12DescriptorHeapKind::View),
        .samplerDescriptors = captureHeap(D3D12DescriptorHeapKind::Sampler),
    };
}

auto D3D12DescriptorStorage::Heap(D3D12DescriptorHeapKind kind) noexcept -> HeapState& {
    switch (kind) {
    case D3D12DescriptorHeapKind::View:
        return viewHeap_;
    case D3D12DescriptorHeapKind::Sampler:
        return samplerHeap_;
    }
    ::duct::Fatal("D3D12DescriptorStorage", "unknown descriptor heap kind");
}

auto D3D12DescriptorStorage::Heap(D3D12DescriptorHeapKind kind) const noexcept -> const HeapState& {
    switch (kind) {
    case D3D12DescriptorHeapKind::View:
        return viewHeap_;
    case D3D12DescriptorHeapKind::Sampler:
        return samplerHeap_;
    }
    ::duct::Fatal("D3D12DescriptorStorage", "unknown descriptor heap kind");
}

auto D3D12DescriptorStorage::HandleFor(D3D12DescriptorHeapKind kind, std::uint32_t index) const
    -> D3D12DescriptorAllocation {
    const HeapState& heap = Heap(kind);
    D3D12DescriptorAllocation allocation;
    allocation.kind = kind;
    allocation.index = index;
    allocation.generation = heap.slots[index].generation;
    allocation.cpu = heap.heap->GetCPUDescriptorHandleForHeapStart();
    allocation.gpu = heap.heap->GetGPUDescriptorHandleForHeapStart();
    allocation.cpu.ptr += static_cast<SIZE_T>(index) * heap.descriptorSize;
    allocation.gpu.ptr += static_cast<UINT64>(index) * heap.descriptorSize;
    return allocation;
}

void D3D12DescriptorStorage::AdvanceGeneration(Slot& slot) noexcept {
    ++slot.generation;
    if (slot.generation == 0) {
        ++slot.generation;
    }
}

} // namespace duct::rhi::d3d12
