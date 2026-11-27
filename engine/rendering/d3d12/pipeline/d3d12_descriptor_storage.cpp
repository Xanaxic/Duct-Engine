#include "engine/rendering/d3d12/d3d12_descriptor_storage.h"
#include "engine/rendering/d3d12/d3d12_device_lost.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>

namespace duct::rhi::d3d12 {

namespace {

[[nodiscard]] auto HeapName(DescriptorHeapKind kind) noexcept -> const char* {
    switch (kind) {
    case DescriptorHeapKind::View:
        return "CBV/SRV/UAV";
    case DescriptorHeapKind::Sampler:
        return "SAMPLER";
    }
    return "unknown";
}

[[nodiscard]] auto IsKnownHeapKind(DescriptorHeapKind kind) noexcept -> bool {
    return kind == DescriptorHeapKind::View || kind == DescriptorHeapKind::Sampler;
}

[[nodiscard]] auto SameSamplerState(const D3D12_SAMPLER_DESC& a,
                                    const D3D12_SAMPLER_DESC& b) noexcept -> bool {
    return a.Filter == b.Filter && a.AddressU == b.AddressU && a.AddressV == b.AddressV &&
           a.AddressW == b.AddressW && a.MipLODBias == b.MipLODBias &&
           a.MaxAnisotropy == b.MaxAnisotropy && a.ComparisonFunc == b.ComparisonFunc &&
           a.MinLOD == b.MinLOD && a.MaxLOD == b.MaxLOD &&
           std::equal(std::begin(a.BorderColor), std::end(a.BorderColor),
                      std::begin(b.BorderColor));
}

[[nodiscard]] auto HeapType(DescriptorHeapKind kind) noexcept -> D3D12_DESCRIPTOR_HEAP_TYPE {
    switch (kind) {
    case DescriptorHeapKind::View:
        return D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    case DescriptorHeapKind::Sampler:
        return D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
    }
    ::duct::Fatal("DescriptorStorage", "unknown descriptor heap kind");
}

[[nodiscard]] auto ValidateBudget(const DescriptorStorageBudget& budget) -> Result<void> {
    if (budget.viewDescriptors == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DescriptorStorageBudget.viewDescriptors must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (budget.samplerDescriptors == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DescriptorStorageBudget.samplerDescriptors must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ExhaustedMessage(DescriptorHeapKind kind, std::uint32_t capacity,
                                    std::uint32_t highWater) -> std::string {
    return std::string("D3D12 descriptor heap exhausted: type=") + HeapName(kind) +
           ", capacity=" + std::to_string(capacity) + ", highWater=" + std::to_string(highWater);
}

} // namespace

auto ValidateBindlessTier(D3D12_RESOURCE_BINDING_TIER tier, const char* tableRole) -> Result<void> {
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

DescriptorStorage::DescriptorStorage(DescriptorStorageBudget budget, HeapState viewHeap,
                                     HeapState samplerHeap)
    : budget_(budget), viewHeap_(std::move(viewHeap)), samplerHeap_(std::move(samplerHeap)),
      indexedVersions_(budget.indexedVersions) {}

auto DescriptorStorage::CreateHeap(ID3D12Device& device, DescriptorHeapKind kind,
                                   std::uint32_t capacity, std::uint32_t indexed)
    -> Result<HeapState> {
    D3D12_DESCRIPTOR_HEAP_DESC desc{};
    desc.Type = HeapType(kind);
    desc.NumDescriptors = capacity + indexed;
    desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;

    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap;
    const HRESULT result = device.CreateDescriptorHeap(&desc, IID_PPV_ARGS(heap.GetAddressOf()));
    if (FAILED(result)) {
        return Result<HeapState>::Err(MakeError("ID3D12Device::CreateDescriptorHeap", result,
                                                ErrorCode::DescriptorPoolExhausted));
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

auto DescriptorStorage::Create(ID3D12Device& device, DescriptorStorageBudget budget)
    -> Result<DescriptorStorage> {
    DUCT_TRY(ValidateBudget(budget));

    const auto viewReserved =
        (std::uint64_t{1} + budget.indexedTable.sampledTextures) * budget.indexedVersions;
    const auto samplerReserved =
        std::uint64_t{budget.indexedTable.samplers} * budget.indexedVersions;
    if (viewReserved + budget.viewDescriptors >
            D3D12_MAX_SHADER_VISIBLE_DESCRIPTOR_HEAP_SIZE_TIER_2 ||
        samplerReserved + budget.samplerDescriptors > D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE) {
        return Result<DescriptorStorage>::Err(
            ErrorCode::InvalidData, "D3D12 shader-visible descriptor heap exceeds its limit",
            ErrorSubsystem::Rendering);
    }
    auto viewHeapResult = CreateHeap(device, DescriptorHeapKind::View, budget.viewDescriptors,
                                     static_cast<std::uint32_t>(viewReserved));
    if (viewHeapResult.IsErr()) {
        return Result<DescriptorStorage>::Err(std::move(viewHeapResult).TakeError());
    }

    return CreateHeap(device, DescriptorHeapKind::Sampler, budget.samplerDescriptors,
                      static_cast<std::uint32_t>(samplerReserved))
        .Map([&](auto heap) {
            return DescriptorStorage(budget, std::move(viewHeapResult).Unwrap(), std::move(heap));
        });
}

auto DescriptorStorage::ClaimIndexedVersion(std::uint32_t version) -> Result<void> {
    if (version >= indexedVersions_.size() || indexedVersions_[version].live ||
        indexedVersions_[version].retirement > completedFence_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 indexed descriptor version is unavailable",
                                 ErrorSubsystem::Rendering);
    }
    indexedVersions_[version].live = true;
    return Result<void>::Ok();
}

void DescriptorStorage::ReleaseIndexedVersion(std::uint32_t version, std::uint64_t fence) noexcept {
    indexedVersions_[version] = {.retirement = fence, .live = false};
}

auto DescriptorStorage::IndexedDescriptor(DescriptorHeapKind kind, std::uint32_t version,
                                          std::uint32_t element) const noexcept
    -> DescriptorAllocation {
    const auto& heap = Heap(kind);
    const std::uint32_t width = kind == DescriptorHeapKind::View
                                    ? 1 + budget_.indexedTable.sampledTextures
                                    : budget_.indexedTable.samplers;
    const auto index = static_cast<std::uint32_t>(heap.slots.size()) + width * version + element;
    const auto offset = std::uint64_t{heap.descriptorSize} * index;
    auto cpu = heap.heap->GetCPUDescriptorHandleForHeapStart();
    auto gpu = heap.heap->GetGPUDescriptorHandleForHeapStart();
    cpu.ptr += static_cast<SIZE_T>(offset);
    gpu.ptr += offset;
    return {.kind = kind, .index = index, .cpu = cpu, .gpu = gpu};
}

auto DescriptorStorage::Allocate(DescriptorHeapKind kind) -> Result<DescriptorAllocation> {
    if (!IsKnownHeapKind(kind)) {
        return Result<DescriptorAllocation>::Err(
            ErrorCode::InvalidData,
            "D3D12 descriptor allocation requested an unknown descriptor heap kind",
            duct::ErrorSubsystem::Rendering);
    }

    HeapState& heap = Heap(kind);
    if (heap.freeList.empty()) {
        return Result<DescriptorAllocation>::Err(
            ErrorCode::DescriptorPoolExhausted,
            ExhaustedMessage(kind, static_cast<std::uint32_t>(heap.slots.size()),
                             heap.highWaterMark),
            duct::ErrorSubsystem::Rendering);
    }

    const std::uint32_t index = heap.freeList.back();
    heap.freeList.pop_back();

    Slot& slot = heap.slots[index];
    if (slot.state != SlotState::Free) {
        return Result<DescriptorAllocation>::Err(
            ErrorCode::InvalidData, "D3D12 descriptor free list referenced a non-free slot",
            duct::ErrorSubsystem::Rendering);
    }
    slot.state = SlotState::Live;
    slot.retireFenceValue = 0;
    heap.highWaterMark = (std::max)(heap.highWaterMark, LiveCount(kind));
    return Result<DescriptorAllocation>::Ok(HandleFor(kind, index));
}

auto DescriptorStorage::AllocateRange(DescriptorHeapKind kind, std::uint32_t count)
    -> Result<std::vector<DescriptorAllocation>> {
    if (!IsKnownHeapKind(kind) || count == 0) {
        return Result<std::vector<DescriptorAllocation>>::Err(
            ErrorCode::InvalidData,
            "D3D12 descriptor range requires a valid heap and non-zero count",
            ErrorSubsystem::Rendering);
    }
    if (count == 1) {
        DUCT_TRY_ASSIGN(auto allocation, Allocate(kind));
        return Result<std::vector<DescriptorAllocation>>::Ok({allocation});
    }
    auto& heap = Heap(kind);
    std::uint32_t length = 0;
    std::uint32_t largestRange = 0;
    std::uint32_t first = 0;
    for (std::uint32_t index = 0; index < heap.slots.size(); ++index) {
        if (heap.slots[index].state != SlotState::Free) {
            length = 0;
            continue;
        }
        if (length == 0)
            first = index;
        ++length;
        largestRange = (std::max)(largestRange, length);
        if (length == count)
            break;
    }
    if (length != count) {
        return Result<std::vector<DescriptorAllocation>>::Err(
            ErrorCode::DescriptorPoolExhausted,
            ExhaustedMessage(kind, static_cast<std::uint32_t>(heap.slots.size()),
                             heap.highWaterMark) +
                ", requested=" + std::to_string(count) +
                ", free=" + std::to_string(heap.freeList.size()) +
                ", largestRange=" + std::to_string(largestRange),
            ErrorSubsystem::Rendering);
    }
    std::vector<DescriptorAllocation> allocations;
    allocations.reserve(count);
    for (std::uint32_t index = first; index < first + count; ++index) {
        heap.slots[index].state = SlotState::Live;
        heap.slots[index].retireFenceValue = 0;
        allocations.push_back(HandleFor(kind, index));
    }
    std::erase_if(heap.freeList, [first, count](std::uint32_t index) {
        return index >= first && index - first < count;
    });
    heap.highWaterMark = (std::max)(heap.highWaterMark, LiveCount(kind));
    return Result<std::vector<DescriptorAllocation>>::Ok(std::move(allocations));
}

auto DescriptorStorage::AcquireSamplerTable(ID3D12Device& device,
                                            std::span<const D3D12_SAMPLER_DESC> states)
    -> Result<std::shared_ptr<SamplerDescriptorTable>> {
    ReleaseCompleted(completedFence_);
    for (const auto& table : samplerTables_) {
        if (std::ranges::equal(table->states, states, SameSamplerState))
            return Result<std::shared_ptr<SamplerDescriptorTable>>::Ok(table);
    }
    DUCT_TRY_ASSIGN(auto descriptors, AllocateRange(DescriptorHeapKind::Sampler,
                                                    static_cast<std::uint32_t>(states.size())));
    auto table = std::make_shared<SamplerDescriptorTable>();
    table->states.assign(states.begin(), states.end());
    table->descriptors = std::move(descriptors);
    for (std::size_t i = 0; i < states.size(); ++i)
        device.CreateSampler(&states[i], table->descriptors[i].cpu);
    samplerTables_.push_back(table);
    return Result<std::shared_ptr<SamplerDescriptorTable>>::Ok(std::move(table));
}

void DescriptorStorage::ReleaseSamplerTable(std::shared_ptr<SamplerDescriptorTable>& table,
                                            std::uint64_t lastUseFence) noexcept {
    if (!table)
        return;
    table->lastUseFence = std::max(table->lastUseFence, lastUseFence);
    table.reset();
    ReleaseCompleted(completedFence_);
}

auto DescriptorStorage::ReleaseUnreferenced(DescriptorAllocation allocation) -> Result<void> {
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

auto DescriptorStorage::Retire(DescriptorAllocation allocation, std::uint64_t fenceValue)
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

void DescriptorStorage::ReleaseCompleted(std::uint64_t completedFenceValue) noexcept {
    completedFence_ = std::max(completedFence_, completedFenceValue);
    for (auto it = samplerTables_.begin(); it != samplerTables_.end();) {
        const auto& table = *it;
        if (table.use_count() != 1 || table->lastUseFence > completedFence_) {
            ++it;
            continue;
        }
        for (const auto descriptor : table->descriptors) {
            const auto released = ReleaseUnreferenced(descriptor);
            DUCT_ASSERT(released.IsOk(), "A completed sampler table owns its live descriptors");
        }
        it = samplerTables_.erase(it);
    }
    for (DescriptorHeapKind kind : {DescriptorHeapKind::View, DescriptorHeapKind::Sampler}) {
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

auto DescriptorStorage::IsLive(DescriptorAllocation allocation) const noexcept -> bool {
    const HeapState& heap = Heap(allocation.kind);
    if (allocation.index >= heap.slots.size()) {
        return false;
    }
    const Slot& slot = heap.slots[allocation.index];
    return slot.state == SlotState::Live && slot.generation == allocation.generation;
}

auto DescriptorStorage::LiveCount(DescriptorHeapKind kind) const noexcept -> std::uint32_t {
    const HeapState& heap = Heap(kind);
    std::uint32_t count = 0;
    for (const Slot& slot : heap.slots) {
        if (slot.state == SlotState::Live) {
            ++count;
        }
    }
    return count;
}

auto DescriptorStorage::Capacity(DescriptorHeapKind kind) const noexcept -> std::uint32_t {
    return static_cast<std::uint32_t>(Heap(kind).slots.size());
}

auto DescriptorStorage::HighWaterMark(DescriptorHeapKind kind) const noexcept -> std::uint32_t {
    return Heap(kind).highWaterMark;
}

auto DescriptorStorage::FreeCount(DescriptorHeapKind kind) const noexcept -> std::uint32_t {
    return static_cast<std::uint32_t>(Heap(kind).freeList.size());
}

auto DescriptorStorage::CaptureDescriptorHeapDiagnostics() const noexcept
    -> DescriptorHeapDiagnostics {
    auto captureHeap = [&](DescriptorHeapKind kind) {
        return DescriptorHeapUsage{
            .capacity = Capacity(kind),
            .liveCount = LiveCount(kind),
            .highWaterMark = HighWaterMark(kind),
            .freeCount = FreeCount(kind),
        };
    };

    return DescriptorHeapDiagnostics{
        .supported = true,
        .viewDescriptors = captureHeap(DescriptorHeapKind::View),
        .samplerDescriptors = captureHeap(DescriptorHeapKind::Sampler),
        .indexedViewReservation =
            budget_.indexedVersions * (1 + budget_.indexedTable.sampledTextures),
        .indexedSamplerReservation = budget_.indexedVersions * budget_.indexedTable.samplers,
        .nativeViewCapacity = viewHeap_.heap->GetDesc().NumDescriptors,
        .nativeSamplerCapacity = samplerHeap_.heap->GetDesc().NumDescriptors,
    };
}

auto DescriptorStorage::Heap(DescriptorHeapKind kind) noexcept -> HeapState& {
    switch (kind) {
    case DescriptorHeapKind::View:
        return viewHeap_;
    case DescriptorHeapKind::Sampler:
        return samplerHeap_;
    }
    ::duct::Fatal("DescriptorStorage", "unknown descriptor heap kind");
}

auto DescriptorStorage::Heap(DescriptorHeapKind kind) const noexcept -> const HeapState& {
    switch (kind) {
    case DescriptorHeapKind::View:
        return viewHeap_;
    case DescriptorHeapKind::Sampler:
        return samplerHeap_;
    }
    ::duct::Fatal("DescriptorStorage", "unknown descriptor heap kind");
}

auto DescriptorStorage::HandleFor(DescriptorHeapKind kind, std::uint32_t index) const
    -> DescriptorAllocation {
    const HeapState& heap = Heap(kind);
    DescriptorAllocation allocation;
    allocation.kind = kind;
    allocation.index = index;
    allocation.generation = heap.slots[index].generation;
    allocation.cpu = heap.heap->GetCPUDescriptorHandleForHeapStart();
    allocation.gpu = heap.heap->GetGPUDescriptorHandleForHeapStart();
    allocation.cpu.ptr += static_cast<SIZE_T>(index) * heap.descriptorSize;
    allocation.gpu.ptr += static_cast<UINT64>(index) * heap.descriptorSize;
    return allocation;
}

void DescriptorStorage::AdvanceGeneration(Slot& slot) noexcept {
    ++slot.generation;
    if (slot.generation == 0) {
        ++slot.generation;
    }
}

} // namespace duct::rhi::d3d12
