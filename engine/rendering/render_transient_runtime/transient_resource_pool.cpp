#include "transient_resource_pool.h"

#include <algorithm>
#include <utility>

namespace duct::render_transient_runtime {

namespace {

[[nodiscard]] auto SortedMembers(std::vector<frame_graph::ResourceHandle> members)
    -> std::vector<frame_graph::ResourceHandle> {
    std::sort(members.begin(), members.end());
    return members;
}

} // namespace

auto TransientPlanKey::operator==(const TransientPlanKey& other) const noexcept -> bool {
    if (mergedBackingSize != other.mergedBackingSize ||
        mergedBackingAlignment != other.mergedBackingAlignment ||
        mergedCompatibilityKey != other.mergedCompatibilityKey ||
        budgetClass != other.budgetClass || domain != other.domain) {
        return false;
    }
    if (aliasGroupMembers.size() != other.aliasGroupMembers.size()) {
        return false;
    }
    for (std::size_t i = 0; i < aliasGroupMembers.size(); ++i) {
        if (aliasGroupMembers[i] != other.aliasGroupMembers[i]) {
            return false;
        }
    }
    if (members.size() != other.members.size()) {
        return false;
    }
    for (std::size_t i = 0; i < members.size(); ++i) {
        const auto& a = members[i];
        const auto& b = other.members[i];
        if (a.kind != b.kind || a.placedSize != b.placedSize ||
            a.placedAlignment != b.placedAlignment ||
            a.backingOffset != b.backingOffset || a.compatibilityKey != b.compatibilityKey ||
            a.width != b.width || a.height != b.height || a.format != b.format ||
            a.bufferSize != b.bufferSize || a.bufferUsage != b.bufferUsage ||
            a.memoryUsage != b.memoryUsage) {
            return false;
        }
    }
    return true;
}

TransientResourcePool::~TransientResourcePool() {
    // Pool must be Destroyed before shutdown. If not, RHI handles leak — we cannot safely call
    // device destruction here because we do not own the device/sink references. Assert in debug.
    // (Tests and product code should always call Destroy before the RHI device goes away.)
}

auto TransientResourcePool::Initialize(std::uint32_t maxFramesInFlight, TransientPoolPolicy policy)
    -> Result<void> {
    if (maxFramesInFlight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: maxFramesInFlight must be non-zero");
    }
    if (maxFramesInFlight_ != 0 && !slots_.empty()) {
        if (static_cast<std::uint32_t>(slots_.size()) != maxFramesInFlight) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "TransientResourcePool: re-Initialize with different slot count requires Destroy");
        }
    }
    maxFramesInFlight_ = maxFramesInFlight;
    policy_ = policy;
    slots_.assign(maxFramesInFlight, TransientSlotEntry{});
    return Result<void>::Ok();
}

auto TransientResourcePool::SubscribeTo(render::RenderFrameLifecycle& lifecycle) -> Result<void> {
    if (subscribedLifecycle_ != nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: already subscribed to a lifecycle");
    }
    auto result = lifecycle.RegisterRetirementSubscriber(this);
    if (result.IsErr()) {
        return Result<void>::Err(result.GetError(), std::string(result.GetMessage()));
    }
    subscribedLifecycle_ = &lifecycle;
    return Result<void>::Ok();
}

auto TransientResourcePool::UnsubscribeFrom(render::RenderFrameLifecycle& lifecycle) -> Result<void> {
    if (subscribedLifecycle_ != &lifecycle) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: not subscribed to this lifecycle");
    }
    auto result = lifecycle.UnregisterRetirementSubscriber(this);
    if (result.IsErr()) {
        return Result<void>::Err(result.GetError(), std::string(result.GetMessage()));
    }
    subscribedLifecycle_ = nullptr;
    return Result<void>::Ok();
}

auto TransientResourcePool::ValidateSlot(render::RenderFrameSlot slot) const noexcept -> bool {
    return slot.value < slots_.size();
}

auto TransientResourcePool::Lookup(render::RenderFrameSlot slot, const TransientPlanKey& key) const
    -> Result<const TransientSlotEntry*> {
    if (!ValidateSlot(slot)) {
        return Result<const TransientSlotEntry*>::Err(
            ErrorCode::InvalidData,
            "TransientResourcePool: slot " + std::to_string(slot.value) + " out of range");
    }
    const auto& entry = slots_[slot.value];
    if (entry.inUse) {
        // Spec invariant: a slot must not be reused before its GPU work retires. The lifecycle
        // retirement callback clears inUse; reaching this branch means the product driver is
        // attempting to reuse a still-in-flight slot.
        return Result<const TransientSlotEntry*>::Err(
            ErrorCode::InvalidData,
            "TransientResourcePool: slot " + std::to_string(slot.value) +
                " is still in-use (GPU work not retired)");
    }
    if (!entry.everAllocated || !entry.key.has_value()) {
        return Result<const TransientSlotEntry*>::Ok(nullptr);
    }
    if (!policy_.enableReuse) {
        return Result<const TransientSlotEntry*>::Ok(nullptr);
    }
    if (entry.key.value() != key) {
        return Result<const TransientSlotEntry*>::Ok(nullptr);
    }
    return Result<const TransientSlotEntry*>::Ok(&entry);
}

auto TransientResourcePool::SlotHoldsIncompatibleKey(render::RenderFrameSlot slot,
                                                     const TransientPlanKey& key) const -> bool {
    if (!ValidateSlot(slot)) {
        return false;
    }
    const auto& entry = slots_[slot.value];
    if (!entry.everAllocated || !entry.key.has_value() || entry.inUse) {
        return false;
    }
    return entry.key.value() != key;
}

auto TransientResourcePool::Store(render::RenderFrameSlot slot, TransientPlanKey key,
                                  rhi::RhiBackingBlockHandle backingBlock,
                                  std::vector<TransientPlacedResource> placedResources)
    -> Result<void> {
    if (!ValidateSlot(slot)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: slot " + std::to_string(slot.value) +
                                     " out of range");
    }
    auto& entry = slots_[slot.value];
    if (entry.inUse) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: Store into in-use slot " +
                                     std::to_string(slot.value));
    }
    // If the slot previously held a different cached allocation, evict it first. Eviction of a
    // retired slot is safe (no GPU work in flight on it). The caller must supply a completed
    // token because the previous entry's GPU work is already retired by the time we get here.
    if (entry.everAllocated && (!entry.key.has_value() || entry.key.value() != key)) {
        // Eviction releases the prior allocation. We do this here so the pool is self-contained
        // for topology changes; the caller does not need to know about the prior slot contents.
        // Token is invalid because the previous work is already retired — sink release will be
        // called with an already-completed token supplied separately. For simplicity, evicted
        // resources are tracked and released via the next ReleaseSlotResources call by the
        // caller. To keep the API minimal, we reject Store when the slot holds an incompatible
        // everAllocated entry — caller must ReleaseSlotResources first.
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "TransientResourcePool: slot " + std::to_string(slot.value) +
                " holds an incompatible cached allocation; call ReleaseSlotResources first");
    }
    entry.key = std::move(key);
    entry.backingBlock = backingBlock;
    entry.placedResources = std::move(placedResources);
    entry.everAllocated = true;
    entry.inUse = true;
    return Result<void>::Ok();
}

auto TransientResourcePool::MarkReused(render::RenderFrameSlot slot, TransientPlanKey key)
    -> Result<void> {
    if (!ValidateSlot(slot)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: slot " + std::to_string(slot.value) +
                                     " out of range");
    }
    auto& entry = slots_[slot.value];
    if (entry.inUse) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: MarkReused on in-use slot " +
                                     std::to_string(slot.value));
    }
    if (!entry.everAllocated || !entry.key.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: MarkReused on empty slot " +
                                     std::to_string(slot.value));
    }
    if (entry.key.value() != key) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "TransientResourcePool: MarkReused key mismatch on slot " +
                std::to_string(slot.value));
    }
    entry.inUse = true;
    return Result<void>::Ok();
}

void TransientResourcePool::ReleaseEntryResources(TransientSlotEntry& entry,
                                                  rhi::RHIDevice& device,
                                                  ITransientLedgerSink& sink,
                                                  rhi::GpuRetirementToken token) noexcept {
    for (auto& placed : entry.placedResources) {
        if (placed.allocation.IsValid()) {
            (void)sink.Release(placed.allocation, token);
            placed.allocation = {};
        }
        if (placed.kind == frame_graph::FrameGraphResourceKind::TransientTexture &&
            placed.texture.IsValid()) {
            device.DestroyTexture(placed.texture);
            placed.texture = {};
        } else if (placed.kind == frame_graph::FrameGraphResourceKind::TransientBuffer &&
                   placed.buffer.IsValid()) {
            device.DestroyBuffer(placed.buffer);
            placed.buffer = {};
        }
    }
    entry.placedResources.clear();
    if (entry.backingBlock.IsValid()) {
        device.ReleaseBackingBlock(entry.backingBlock);
        entry.backingBlock = {};
    }
    entry.key.reset();
    entry.everAllocated = false;
    entry.inUse = false;
}

auto TransientResourcePool::ReleaseSlotResources(render::RenderFrameSlot slot,
                                                 rhi::RHIDevice& device,
                                                 ITransientLedgerSink& sink,
                                                 rhi::GpuRetirementToken token) -> Result<void> {
    if (!ValidateSlot(slot)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: slot " + std::to_string(slot.value) +
                                     " out of range");
    }
    auto& entry = slots_[slot.value];
    if (entry.inUse) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "TransientResourcePool: ReleaseSlotResources on in-use slot " +
                std::to_string(slot.value) +
                " (must wait for retirement or use AbortSlotResources)");
    }
    ReleaseEntryResources(entry, device, sink, token);
    return Result<void>::Ok();
}

auto TransientResourcePool::AbortSlotResources(render::RenderFrameSlot slot,
                                               rhi::RHIDevice& device,
                                               ITransientLedgerSink& sink,
                                               rhi::GpuRetirementToken token) -> Result<void> {
    if (!ValidateSlot(slot)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: slot " + std::to_string(slot.value) +
                                     " out of range");
    }
    auto& entry = slots_[slot.value];
    if (!entry.inUse) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: AbortSlotResources on idle slot " +
                                     std::to_string(slot.value));
    }
    // Release everything in the slot, including reused-cached resources. Spec: abort path rolls
    // back never-submitted work; we conservatively drop the slot's cached entries because the
    // frame did not complete successfully. (Reused-cached resources were marked in-use at
    // MarkReused; on abort they are released too, since their content from the previous frame
    // is no longer guaranteed coherent with this frame's attempted writes.)
    ReleaseEntryResources(entry, device, sink, token);
    return Result<void>::Ok();
}

void TransientResourcePool::Destroy(rhi::RHIDevice& device, ITransientLedgerSink& sink,
                                    rhi::GpuRetirementToken alreadyCompletedToken) noexcept {
    if (destroying_) {
        return;
    }
    destroying_ = true;
    if (subscribedLifecycle_ != nullptr) {
        (void)subscribedLifecycle_->UnregisterRetirementSubscriber(this);
        subscribedLifecycle_ = nullptr;
    }
    for (auto& entry : slots_) {
        ReleaseEntryResources(entry, device, sink, alreadyCompletedToken);
    }
    slots_.clear();
    maxFramesInFlight_ = 0;
    destroying_ = false;
}

auto TransientResourcePool::SlotState(render::RenderFrameSlot slot) const
    -> Result<std::pair<bool, bool>> {
    if (!ValidateSlot(slot)) {
        return Result<std::pair<bool, bool>>::Err(
            ErrorCode::InvalidData,
            "TransientResourcePool: slot " + std::to_string(slot.value) + " out of range");
    }
    const auto& entry = slots_[slot.value];
    return Result<std::pair<bool, bool>>::Ok({entry.inUse, entry.everAllocated});
}

void TransientResourcePool::OnFrameSlotRetired(render::RenderFrameSlot slot,
                                               render::RenderFrameSerial /*serial*/) {
    if (!ValidateSlot(slot)) {
        return;
    }
    slots_[slot.value].inUse = false;
}

} // namespace duct::render_transient_runtime
