#include "engine/rendering/render_transient_runtime/transient_resource_pool.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace duct::render_transient_runtime {

namespace {

constexpr log::Category kLogCategory{"TransientResourcePool"};

[[nodiscard]] auto
OptimizedClearValuesEqual(const std::optional<rhi::TextureOptimizedClearValue>& a,
                          const std::optional<rhi::TextureOptimizedClearValue>& b) noexcept
    -> bool {
    if (a.has_value() != b.has_value()) {
        return false;
    }
    if (!a.has_value()) {
        return true;
    }
    return a->color.r == b->color.r && a->color.g == b->color.g && a->color.b == b->color.b &&
           a->color.a == b->color.a && a->depth == b->depth;
}

} // namespace

auto TransientPlanKey::operator==(const TransientPlanKey& other) const noexcept -> bool {
    if (mergedBackingSize != other.mergedBackingSize ||
        mergedBackingAlignment != other.mergedBackingAlignment ||
        mergedCompatibilityKey != other.mergedCompatibilityKey ||
        budgetClass != other.budgetClass || domain != other.domain ||
        heapClass != other.heapClass || dedicated != other.dedicated) {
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
            a.placedAlignment != b.placedAlignment || a.backingOffset != b.backingOffset ||
            a.compatibilityKey != b.compatibilityKey || a.width != b.width ||
            a.height != b.height || a.depth != b.depth || a.mipLevels != b.mipLevels ||
            a.arrayLayers != b.arrayLayers || a.dimension != b.dimension ||
            a.textureUsage != b.textureUsage || a.samples != b.samples || a.format != b.format ||
            !OptimizedClearValuesEqual(a.optimizedClearValue, b.optimizedClearValue) ||
            a.bufferSize != b.bufferSize || a.bufferUsage != b.bufferUsage ||
            a.memoryUsage != b.memoryUsage) {
            return false;
        }
    }
    return true;
}

TransientResourcePool::~TransientResourcePool() = default;

auto TransientResourcePool::Initialize(std::uint32_t maxFramesInFlight, TransientPoolPolicy policy)
    -> Result<void> {
    if (maxFramesInFlight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: maxFramesInFlight must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (maxFramesInFlight_ != 0 && !slots_.empty() &&
        static_cast<std::uint32_t>(slots_.size()) != maxFramesInFlight) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "TransientResourcePool: re-Initialize with different slot count requires Destroy",
            duct::ErrorSubsystem::Rendering);
    }
    maxFramesInFlight_ = maxFramesInFlight;
    policy_ = policy;
    slots_.assign(maxFramesInFlight, TransientFrameSlotEntries{});
    return Result<void>::Ok();
}

auto TransientResourcePool::SubscribeTo(render::FrameLifecycle& lifecycle) -> Result<void> {
    if (subscribedLifecycle_ != nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: already subscribed to a lifecycle",
                                 duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(lifecycle.RegisterRetirementSubscriber(this));
    subscribedLifecycle_ = &lifecycle;
    return Result<void>::Ok();
}

auto TransientResourcePool::UnsubscribeFrom(render::FrameLifecycle& lifecycle) -> Result<void> {
    if (subscribedLifecycle_ != &lifecycle) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: not subscribed to this lifecycle",
                                 duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(lifecycle.UnregisterRetirementSubscriber(this));
    subscribedLifecycle_ = nullptr;
    return Result<void>::Ok();
}

auto TransientResourcePool::ValidateSlot(render::FrameSlot slot) const noexcept -> bool {
    return slot.value < slots_.size();
}

auto TransientResourcePool::IsActiveState(TransientSlotState state) noexcept -> bool {
    return state == TransientSlotState::ActiveFresh || state == TransientSlotState::ActiveReused ||
           state == TransientSlotState::SubmittedPending;
}

auto TransientResourcePool::FindEntry(render::FrameSlot slot, const TransientPlanKey& key)
    -> TransientSlotEntry* {
    if (!ValidateSlot(slot)) {
        return nullptr;
    }
    for (auto& entry : slots_[slot.value].entries) {
        if (entry.key.has_value() && entry.key.value() == key) {
            return &entry;
        }
    }
    return nullptr;
}

auto TransientResourcePool::FindEntry(render::FrameSlot slot, const TransientPlanKey& key) const
    -> const TransientSlotEntry* {
    if (!ValidateSlot(slot)) {
        return nullptr;
    }
    for (const auto& entry : slots_[slot.value].entries) {
        if (entry.key.has_value() && entry.key.value() == key) {
            return &entry;
        }
    }
    return nullptr;
}

auto TransientResourcePool::Lookup(render::FrameSlot slot, const TransientPlanKey& key) const
    -> Result<const TransientSlotEntry*> {
    if (!ValidateSlot(slot)) {
        return Result<const TransientSlotEntry*>::Err(
            ErrorCode::InvalidData,
            "TransientResourcePool: slot " + std::to_string(slot.value) + " out of range",
            duct::ErrorSubsystem::Rendering);
    }
    const auto* entry = FindEntry(slot, key);
    if (entry == nullptr || !policy_.enableReuse) {
        return Result<const TransientSlotEntry*>::Ok(nullptr);
    }
    if (entry->state == TransientSlotState::Poisoned) {
        return Result<const TransientSlotEntry*>::Err(
            ErrorCode::InvalidData,
            "TransientResourcePool: slot " + std::to_string(slot.value) + " entry is poisoned",
            duct::ErrorSubsystem::Rendering);
    }
    if (IsActiveState(entry->state)) {
        return Result<const TransientSlotEntry*>::Err(
            ErrorCode::InvalidData,
            "TransientResourcePool: slot " + std::to_string(slot.value) +
                " entry is still in-use (GPU work not retired)",
            duct::ErrorSubsystem::Rendering);
    }
    if (entry->state != TransientSlotState::CachedRetired) {
        return Result<const TransientSlotEntry*>::Ok(nullptr);
    }
    return Result<const TransientSlotEntry*>::Ok(entry);
}

auto TransientResourcePool::SlotHoldsIncompatibleKey(render::FrameSlot slot,
                                                     const TransientPlanKey& key) const -> bool {
    if (!ValidateSlot(slot)) {
        return false;
    }
    bool hasRetiredEntry = false;
    for (const auto& entry : slots_[slot.value].entries) {
        if (IsActiveState(entry.state)) {
            return false;
        }
        if (entry.state == TransientSlotState::Poisoned) {
            return true;
        }
        if (entry.state == TransientSlotState::CachedRetired && entry.key.has_value()) {
            if (entry.key.value() == key) {
                return false;
            }
            hasRetiredEntry = true;
        }
    }
    return hasRetiredEntry;
}

auto TransientResourcePool::Store(render::FrameSlot slot, TransientPlanKey key,
                                  rhi::BackingBlockHandle backingBlock,
                                  std::vector<TransientPlacedResource> placedResources,
                                  std::vector<TransientLedgerRecord> ledgerRecords,
                                  TransientBackingCharge backingCharge,
                                  std::vector<frame_graph::TransientRangeOwner> finalOwners)
    -> Result<void> {
    if (!ValidateSlot(slot)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: slot " + std::to_string(slot.value) +
                                     " out of range",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (FindEntry(slot, key) != nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: Store would replace an existing entry "
                                 "for slot " +
                                     std::to_string(slot.value),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (SlotHoldsIncompatibleKey(slot, key)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "TransientResourcePool: slot " + std::to_string(slot.value) +
                " holds incompatible cached entries; call ReleaseSlotResources first",
            duct::ErrorSubsystem::Rendering);
    }

    TransientSlotEntry entry;
    entry.state = TransientSlotState::ActiveFresh;
    entry.key = std::move(key);
    entry.backingBlock = backingBlock;
    entry.backingCharge = backingCharge;
    entry.placedResources = std::move(placedResources);
    entry.activeLedgerRecords = std::move(ledgerRecords);
    entry.pendingOwners = std::move(finalOwners);
    slots_[slot.value].entries.push_back(std::move(entry));
    return Result<void>::Ok();
}

auto TransientResourcePool::MarkReused(render::FrameSlot slot, TransientPlanKey key,
                                       std::vector<TransientLedgerRecord>&& ledgerRecords,
                                       std::vector<TransientResourceFinalState> finalStates,
                                       std::vector<frame_graph::TransientRangeOwner> finalOwners)
    -> Result<void> {
    if (!ValidateSlot(slot)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: slot " + std::to_string(slot.value) +
                                     " out of range",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto* entry = FindEntry(slot, key);
    if (entry == nullptr || entry->state != TransientSlotState::CachedRetired) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: MarkReused requires a retired cached "
                                 "entry for slot " +
                                     std::to_string(slot.value),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (finalStates.size() != entry->placedResources.size()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "TransientResourcePool: MarkReused requires one final state per placed resource",
            duct::ErrorSubsystem::Rendering);
    }
    for (const auto& placed : entry->placedResources) {
        const auto finalState =
            std::find_if(finalStates.begin(), finalStates.end(), [&](const auto& candidate) {
                return candidate.resource == placed.resource;
            });
        if (finalState == finalStates.end() || finalState->state == rhi::ResourceState::Undefined) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "TransientResourcePool: MarkReused is missing a concrete final state for "
                "resource " +
                    std::to_string(placed.resource),
                duct::ErrorSubsystem::Rendering);
        }
    }
    for (auto& placed : entry->placedResources) {
        const auto finalState =
            std::find_if(finalStates.begin(), finalStates.end(), [&](const auto& candidate) {
                return candidate.resource == placed.resource;
            });
        placed.pendingState = finalState->state;
    }
    entry->activeLedgerRecords.insert(entry->activeLedgerRecords.end(),
                                      std::make_move_iterator(ledgerRecords.begin()),
                                      std::make_move_iterator(ledgerRecords.end()));
    entry->pendingOwners = std::move(finalOwners);
    entry->state = TransientSlotState::ActiveReused;
    return Result<void>::Ok();
}

auto TransientResourcePool::ReleaseActiveLedgerRecords(TransientSlotEntry& entry,
                                                       ITransientLedgerSink& sink,
                                                       rhi::GpuRetirementToken token)
    -> Result<void> {
    std::optional<Error> releaseError;
    for (auto& record : entry.activeLedgerRecords) {
        if (!record.allocation.IsValid()) {
            continue;
        }
        auto release = sink.Release(record.allocation, token);
        if (release.IsErr()) {
            auto error = std::move(release).TakeError().WithContext(
                "TransientResourcePool: ledger release failed for resource " +
                std::to_string(record.resource));
            if (!releaseError.has_value()) {
                releaseError = std::move(error);
            } else {
                *releaseError = std::move(*releaseError).WithRelated(std::move(error));
            }
            continue;
        }
        record.allocation = {};
    }
    entry.activeLedgerRecords.clear();
    if (releaseError.has_value()) {
        return Result<void>::Err(std::move(*releaseError));
    }
    return Result<void>::Ok();
}

auto TransientResourcePool::Submit(render::FrameSlot slot, ITransientLedgerSink& sink,
                                   rhi::GpuRetirementToken token) -> Result<void> {
    if (!ValidateSlot(slot)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: slot " + std::to_string(slot.value) +
                                     " out of range",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!token.IsValid())
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: submission requires a GPU frontier",
                                 ErrorSubsystem::Rendering);
    bool submittedAny = false;
    for (auto& entry : slots_[slot.value].entries) {
        if (entry.state == TransientSlotState::ActiveFresh ||
            entry.state == TransientSlotState::ActiveReused) {
            DUCT_TRY(ReleaseActiveLedgerRecords(entry, sink, token));
            for (auto& placed : entry.placedResources) {
                placed.committedState = placed.pendingState;
            }
            // FrameLifecycle supplies the Graphics proof for this slot. Independent work
            // still needs its own queue completion, even after Graphics has retired.
            entry.committedOwners = std::move(entry.pendingOwners);
            entry.auxiliaryUses = token.frontier;
            entry.auxiliaryUses.values[rhi::QueueIndex(rhi::GpuQueueClass::Graphics)] = 0;
            entry.graphicsRetirementObserved = false;
            entry.state = TransientSlotState::SubmittedPending;
            submittedAny = true;
        }
    }
    if (!submittedAny) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: Submit requires at least one active "
                                 "entry for slot " +
                                     std::to_string(slot.value),
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto TransientResourcePool::ReleaseEntryResources(TransientSlotEntry& entry, rhi::Device& device,
                                                  ITransientLedgerSink& sink,
                                                  rhi::GpuRetirementToken token) -> Result<void> {
    auto release = ReleaseActiveLedgerRecords(entry, sink, token);
    for (auto& placed : entry.placedResources) {
        if (placed.kind == frame_graph::ResourceKind::TransientTexture &&
            placed.texture.IsValid()) {
            device.DestroyTexture(placed.texture);
            placed.texture = {};
        } else if (placed.kind == frame_graph::ResourceKind::TransientBuffer &&
                   placed.buffer.IsValid()) {
            device.DestroyBuffer(placed.buffer);
            placed.buffer = {};
        }
    }
    entry.placedResources.clear();
    if (entry.backingBlock.IsValid()) {
        device.ReleaseBackingBlock(entry.backingBlock);
        sink.TrackBackingRelease(entry.backingBlock, entry.backingCharge);
        entry.backingBlock = {};
        entry.backingCharge = {};
    }
    entry.key.reset();
    entry.committedOwners.clear();
    entry.pendingOwners.clear();
    entry.state = TransientSlotState::Empty;
    return release;
}

auto TransientResourcePool::ReleaseSlotResources(render::FrameSlot slot, rhi::Device& device,
                                                 ITransientLedgerSink& sink,
                                                 rhi::GpuRetirementToken token) -> Result<void> {
    if (!ValidateSlot(slot)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: slot " + std::to_string(slot.value) +
                                     " out of range",
                                 duct::ErrorSubsystem::Rendering);
    }
    for (const auto& entry : slots_[slot.value].entries) {
        if (IsActiveState(entry.state)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "TransientResourcePool: ReleaseSlotResources on in-use slot " +
                                         std::to_string(slot.value) +
                                         " (must wait for retirement or use AbortSlotResources)",
                                     duct::ErrorSubsystem::Rendering);
        }
    }
    for (auto& entry : slots_[slot.value].entries) {
        DUCT_TRY(ReleaseEntryResources(entry, device, sink, token));
    }
    slots_[slot.value].entries.clear();
    return Result<void>::Ok();
}

auto TransientResourcePool::QueueSlotResourcesForRelease(render::FrameSlot slot) -> Result<void> {
    if (!ValidateSlot(slot)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: slot " + std::to_string(slot.value) +
                                     " out of range",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto& entries = slots_[slot.value].entries;
    for (const auto& entry : entries) {
        if (IsActiveState(entry.state)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "TransientResourcePool: QueueSlotResourcesForRelease on in-use slot " +
                    std::to_string(slot.value) + " (must wait for retirement)",
                duct::ErrorSubsystem::Rendering);
        }
    }
    queuedReleases_.insert(queuedReleases_.end(), std::make_move_iterator(entries.begin()),
                           std::make_move_iterator(entries.end()));
    entries.clear();
    return Result<void>::Ok();
}

auto TransientResourcePool::QueueUnusedCachedResources(render::FrameSlot slot,
                                                       std::span<const TransientPlanKey> needed)
    -> Result<std::uint64_t> {
    if (!ValidateSlot(slot)) {
        return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                          "Cannot trim an invalid transient frame slot",
                                          ErrorSubsystem::Rendering);
    }
    std::uint64_t bytes = 0;
    std::erase_if(slots_[slot.value].entries, [&](auto& entry) {
        if (entry.state != TransientSlotState::CachedRetired ||
            std::ranges::find(needed, *entry.key) != needed.end()) {
            return false;
        }
        bytes += entry.key->mergedBackingSize;
        queuedReleases_.push_back(std::move(entry));
        return true;
    });
    return Result<std::uint64_t>::Ok(bytes);
}

void TransientResourcePool::QueueOwnedResourcesForRelease(
    rhi::BackingBlockHandle backingBlock, std::vector<TransientPlacedResource> placedResources,
    std::vector<TransientLedgerRecord> ledgerRecords, TransientBackingCharge backingCharge) {
    queuedReleases_.push_back(TransientSlotEntry{
        .state = TransientSlotState::Poisoned,
        .backingBlock = backingBlock,
        .backingCharge = backingCharge,
        .placedResources = std::move(placedResources),
        .activeLedgerRecords = std::move(ledgerRecords),
    });
}

auto TransientResourcePool::QueueAbortSlotResourcesForRelease(render::FrameSlot slot,
                                                              ITransientLedgerSink& sink,
                                                              rhi::GpuRetirementToken token)
    -> Result<void> {
    if (!ValidateSlot(slot)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: slot " + std::to_string(slot.value) +
                                     " out of range",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto& entries = slots_[slot.value].entries;
    bool abortedAny = false;
    for (auto& entry : entries) {
        if (entry.state == TransientSlotState::ActiveReused) {
            DUCT_TRY(ReleaseActiveLedgerRecords(entry, sink, token));
        }
        abortedAny = abortedAny || entry.state == TransientSlotState::ActiveFresh ||
                     entry.state == TransientSlotState::ActiveReused;
    }
    if (!abortedAny) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "TransientResourcePool: QueueAbortSlotResourcesForRelease on slot " +
                std::to_string(slot.value) + " with no active never-submitted entries",
            duct::ErrorSubsystem::Rendering);
    }
    for (auto& entry : entries) {
        if (entry.state == TransientSlotState::ActiveFresh) {
            queuedReleases_.push_back(std::move(entry));
            entry = TransientSlotEntry{};
        } else if (entry.state == TransientSlotState::ActiveReused) {
            for (auto& placed : entry.placedResources) {
                placed.pendingState = placed.committedState;
            }
            entry.state = TransientSlotState::CachedRetired;
        }
    }
    entries.erase(std::remove_if(entries.begin(), entries.end(),
                                 [](const TransientSlotEntry& entry) {
                                     return entry.state == TransientSlotState::Empty;
                                 }),
                  entries.end());
    return Result<void>::Ok();
}

auto TransientResourcePool::ReleaseQueuedResources(rhi::Device& device, ITransientLedgerSink& sink,
                                                   rhi::GpuRetirementToken token) -> Result<void> {
    while (!queuedReleases_.empty()) {
        DUCT_TRY(ReleaseEntryResources(queuedReleases_.front(), device, sink, token));
        queuedReleases_.erase(queuedReleases_.begin());
    }
    return Result<void>::Ok();
}

auto TransientResourcePool::RetirePartialSubmission(render::FrameSlot slot, rhi::Device& device,
                                                    ITransientLedgerSink& sink,
                                                    rhi::GpuRetirementToken token) -> Result<void> {
    auto& entries = slots_[slot.value].entries;
    // A submitted prefix has no graph-final states or alias occupancy to cache. Release the
    // active placements through RHI retirement and charge their ledger to the actual frontier.
    for (auto& entry : entries) {
        if (entry.state == TransientSlotState::ActiveFresh ||
            entry.state == TransientSlotState::ActiveReused)
            DUCT_TRY(ReleaseEntryResources(entry, device, sink, token));
    }
    std::erase_if(entries,
                  [](const auto& entry) { return entry.state == TransientSlotState::Empty; });
    return Result<void>::Ok();
}

auto TransientResourcePool::AbortSlotResources(render::FrameSlot slot, rhi::Device& device,
                                               ITransientLedgerSink& sink,
                                               rhi::GpuRetirementToken token) -> Result<void> {
    if (!ValidateSlot(slot)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: slot " + std::to_string(slot.value) +
                                     " out of range",
                                 duct::ErrorSubsystem::Rendering);
    }
    bool abortedAny = false;
    auto& entries = slots_[slot.value].entries;
    for (auto& entry : entries) {
        if (entry.state == TransientSlotState::ActiveReused) {
            DUCT_TRY(ReleaseActiveLedgerRecords(entry, sink, token));
            for (auto& placed : entry.placedResources) {
                placed.pendingState = placed.committedState;
            }
            entry.state = TransientSlotState::CachedRetired;
            abortedAny = true;
        } else if (entry.state == TransientSlotState::ActiveFresh) {
            DUCT_TRY(ReleaseEntryResources(entry, device, sink, token));
            abortedAny = true;
        }
    }
    entries.erase(std::remove_if(entries.begin(), entries.end(),
                                 [](const TransientSlotEntry& entry) {
                                     return entry.state == TransientSlotState::Empty;
                                 }),
                  entries.end());
    if (!abortedAny) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransientResourcePool: AbortSlotResources on slot " +
                                     std::to_string(slot.value) +
                                     " with no active never-submitted entries",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

void TransientResourcePool::Destroy(rhi::Device& device, ITransientLedgerSink& sink,
                                    rhi::GpuRetirementToken alreadyCompletedToken) noexcept {
    if (destroying_) {
        return;
    }
    destroying_ = true;
    if (subscribedLifecycle_ != nullptr) {
        auto unregister = subscribedLifecycle_->UnregisterRetirementSubscriber(this);
        if (unregister.IsErr()) {
            DUCT_LOG_ERROR(
                kLogCategory, "Destroy: owner=%s could not unregister from the frame lifecycle: %s",
                "TransientResourcePool", std::string(unregister.GetError().Message()).c_str());
        }
        subscribedLifecycle_ = nullptr;
    }
    std::size_t entryCount = 0;
    std::size_t failedEntryCount = 0;
    std::string firstFailure;
    const auto releaseEntry = [&](TransientSlotEntry& entry) {
        ++entryCount;
        auto release = ReleaseEntryResources(entry, device, sink, alreadyCompletedToken);
        if (release.IsErr()) {
            ++failedEntryCount;
            if (firstFailure.empty()) {
                firstFailure = FormatError(release.GetError());
            }
        }
    };
    for (auto& frameSlot : slots_) {
        for (auto& entry : frameSlot.entries) {
            releaseEntry(entry);
        }
        frameSlot.entries.clear();
    }
    for (auto& entry : queuedReleases_) {
        releaseEntry(entry);
    }
    queuedReleases_.clear();
    if (failedEntryCount != 0) {
        DUCT_LOG_ERROR(
            kLogCategory,
            "Destroy: owner=%s processed %zu entries with %zu failures; first failure:\n%s",
            "TransientResourcePool", entryCount, failedEntryCount, firstFailure.c_str());
    }
    slots_.clear();
    maxFramesInFlight_ = 0;
    destroying_ = false;
}

auto TransientResourcePool::SlotState(render::FrameSlot slot) const
    -> Result<std::pair<bool, bool>> {
    if (!ValidateSlot(slot)) {
        return Result<std::pair<bool, bool>>::Err(ErrorCode::InvalidData,
                                                  "TransientResourcePool: slot " +
                                                      std::to_string(slot.value) + " out of range",
                                                  duct::ErrorSubsystem::Rendering);
    }
    bool anyActive = false;
    bool anyAllocated = false;
    for (const auto& entry : slots_[slot.value].entries) {
        anyActive = anyActive || IsActiveState(entry.state);
        anyAllocated = anyAllocated || !entry.placedResources.empty();
    }
    return Result<std::pair<bool, bool>>::Ok({anyActive, anyAllocated});
}

void TransientResourcePool::CollectRetiredSlot(render::FrameSlot slot,
                                               const rhi::Device& device) noexcept {
    if (!ValidateSlot(slot))
        return;
    for (auto& entry : slots_[slot.value].entries) {
        if (entry.state == TransientSlotState::SubmittedPending &&
            entry.graphicsRetirementObserved && device.IsFrontierRetired(entry.auxiliaryUses)) {
            entry.state = TransientSlotState::CachedRetired;
        }
    }
}

void TransientResourcePool::OnFrameSlotRetired(render::FrameSlot slot, render::FrameSerial serial) {
    if (!ValidateSlot(slot)) {
        return;
    }
    for (auto& entry : slots_[slot.value].entries) {
        if (entry.state == TransientSlotState::SubmittedPending) {
            entry.graphicsRetirementObserved = true;
            if (entry.auxiliaryUses.IsEmpty())
                entry.state = TransientSlotState::CachedRetired;
        } else if (entry.state == TransientSlotState::ActiveFresh ||
                   entry.state == TransientSlotState::ActiveReused) {
            DUCT_LOG_ERROR(
                kLogCategory,
                "Retirement notification for slot %u serial %llu reached never-submitted active "
                "transient resources; poisoning entry instead of recycling it",
                slot.value, static_cast<unsigned long long>(serial.value));
            entry.state = TransientSlotState::Poisoned;
        }
    }
}

void TransientResourcePool::OnFrameSlotCanceled(render::FrameSlot slot,
                                                render::FrameSerial serial) {
    if (!ValidateSlot(slot)) {
        return;
    }
    for (auto& entry : slots_[slot.value].entries) {
        if (entry.state == TransientSlotState::ActiveFresh ||
            entry.state == TransientSlotState::ActiveReused) {
            DUCT_LOG_ERROR(
                kLogCategory,
                "Cancellation notification for slot %u serial %llu reached active transient "
                "resources; poisoning entry instead of treating cancellation as retirement",
                slot.value, static_cast<unsigned long long>(serial.value));
            entry.state = TransientSlotState::Poisoned;
        }
    }
}

} // namespace duct::render_transient_runtime
