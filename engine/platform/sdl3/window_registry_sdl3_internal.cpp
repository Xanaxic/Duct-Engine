#include "engine/platform/sdl3/window_registry_sdl3_internal.h"

#include <limits>
#include <string>
#include <utility>

namespace duct::platform::detail {

namespace {

[[nodiscard]] auto RegistryError(ErrorCode code, std::string message) -> Error {
    return Error(code, std::move(message), duct::ErrorSubsystem::Platform);
}

} // namespace

auto SdlWindowRegistry::Register(SDL_Window* window, SDL_WindowID sdlId,
                                 std::uint64_t creationTimestampNs) -> Result<WindowId> {
    if (window == nullptr) {
        return Result<WindowId>::Err(
            RegistryError(ErrorCode::InvalidData, "SDL window registry requires a native window"));
    }
    if (sdlId == 0) {
        return Result<WindowId>::Err(
            RegistryError(ErrorCode::InvalidData, "SDL window registry ID must be non-zero"));
    }
    if (liveBySdlId_.contains(sdlId)) {
        return Result<WindowId>::Err(RegistryError(
            ErrorCode::InvalidData, "SDL window registry already owns the live SDL window ID"));
    }
    if (liveByWindow_.contains(window)) {
        return Result<WindowId>::Err(RegistryError(
            ErrorCode::InvalidData, "SDL window registry already owns the native window"));
    }

    std::uint32_t slotIndex = 0;
    bool reusingSlot = false;
    if (!freeSlots_.empty()) {
        slotIndex = freeSlots_.back();
        freeSlots_.pop_back();
        reusingSlot = true;
    } else {
        if (slots_.size() >= static_cast<std::size_t>(WindowId::kInvalidIndex)) {
            return Result<WindowId>::Err(RegistryError(
                ErrorCode::PoolExhausted, "SDL window registry has exhausted usable slot indices"));
        }
        // Keep one free-list element of capacity per slot. Release can then return a reusable
        // slot without allocating after it has quarantined the live native identity.
        freeSlots_.reserve(slots_.size() + 1U);
        slotIndex = static_cast<std::uint32_t>(slots_.size());
        slots_.push_back(Slot{});
    }

    Slot& slot = slots_[slotIndex];
    if (slot.record.has_value() || slot.permanentlyRetired || slot.generation == 0) {
        if (reusingSlot) {
            freeSlots_.push_back(slotIndex);
        } else {
            slots_.pop_back();
        }
        return Result<WindowId>::Err(RegistryError(
            ErrorCode::InvalidState, "SDL window registry free-slot invariant is broken"));
    }

    const WindowId id{.index = slotIndex, .generation = slot.generation};
    slot.record.emplace(SdlWindowRegistryRecord{
        .id = id,
        .window = window,
        .sdlId = sdlId,
        .creationTimestampNs = creationTimestampNs,
        .creationPollEpoch = pollEpoch_,
        .lifecycle = SdlWindowLifecycle::Live,
    });

    try {
        liveBySdlId_.emplace(sdlId, id);
        try {
            liveByWindow_.emplace(window, id);
        } catch (...) {
            liveBySdlId_.erase(sdlId);
            throw;
        }
    } catch (...) {
        slot.record.reset();
        if (reusingSlot) {
            freeSlots_.push_back(slotIndex);
        } else {
            slots_.pop_back();
        }
        throw;
    }

    ++liveCount_;
    ++leaseCount_;
    return Result<WindowId>::Ok(id);
}

auto SdlWindowRegistry::ResolveSlot(WindowId id) -> Result<std::reference_wrapper<Slot>> {
    if (!id.IsValid()) {
        return Result<std::reference_wrapper<Slot>>::Err(
            RegistryError(ErrorCode::InvalidData, "SDL window registry ID is invalid"));
    }
    if (id.index >= slots_.size()) {
        return Result<std::reference_wrapper<Slot>>::Err(
            RegistryError(ErrorCode::InvalidData, "SDL window registry index is out of range"));
    }

    Slot& slot = slots_[id.index];
    if (!slot.record.has_value()) {
        return Result<std::reference_wrapper<Slot>>::Err(
            RegistryError(ErrorCode::InvalidData, "SDL window registry slot is not live"));
    }
    if (slot.generation != id.generation) {
        return Result<std::reference_wrapper<Slot>>::Err(
            RegistryError(ErrorCode::InvalidData, "SDL window registry generation mismatch"));
    }
    return Result<std::reference_wrapper<Slot>>::Ok(std::ref(slot));
}

auto SdlWindowRegistry::ResolveSlot(WindowId id) const
    -> Result<std::reference_wrapper<const Slot>> {
    if (!id.IsValid()) {
        return Result<std::reference_wrapper<const Slot>>::Err(
            RegistryError(ErrorCode::InvalidData, "SDL window registry ID is invalid"));
    }
    if (id.index >= slots_.size()) {
        return Result<std::reference_wrapper<const Slot>>::Err(
            RegistryError(ErrorCode::InvalidData, "SDL window registry index is out of range"));
    }

    const Slot& slot = slots_[id.index];
    if (!slot.record.has_value()) {
        return Result<std::reference_wrapper<const Slot>>::Err(
            RegistryError(ErrorCode::InvalidData, "SDL window registry slot is not live"));
    }
    if (slot.generation != id.generation) {
        return Result<std::reference_wrapper<const Slot>>::Err(
            RegistryError(ErrorCode::InvalidData, "SDL window registry generation mismatch"));
    }
    return Result<std::reference_wrapper<const Slot>>::Ok(std::cref(slot));
}

auto SdlWindowRegistry::Resolve(WindowId id)
    -> Result<std::reference_wrapper<SdlWindowRegistryRecord>> {
    auto slotResult = ResolveSlot(id);
    if (slotResult.IsErr()) {
        return Result<std::reference_wrapper<SdlWindowRegistryRecord>>::Err(
            std::move(slotResult).TakeError());
    }
    return Result<std::reference_wrapper<SdlWindowRegistryRecord>>::Ok(
        std::ref(*slotResult.Unwrap().get().record));
}

auto SdlWindowRegistry::Resolve(WindowId id) const
    -> Result<std::reference_wrapper<const SdlWindowRegistryRecord>> {
    auto slotResult = ResolveSlot(id);
    if (slotResult.IsErr()) {
        return Result<std::reference_wrapper<const SdlWindowRegistryRecord>>::Err(
            std::move(slotResult).TakeError());
    }
    return Result<std::reference_wrapper<const SdlWindowRegistryRecord>>::Ok(
        std::cref(*slotResult.Unwrap().get().record));
}

auto SdlWindowRegistry::ResolveLive(WindowId id)
    -> Result<std::reference_wrapper<SdlWindowRegistryRecord>> {
    auto recordResult = Resolve(id);
    if (recordResult.IsErr()) {
        return recordResult;
    }
    if (recordResult.Unwrap().get().lifecycle != SdlWindowLifecycle::Live) {
        return Result<std::reference_wrapper<SdlWindowRegistryRecord>>::Err(
            RegistryError(ErrorCode::InvalidState, "SDL window registry ID is retiring"));
    }
    return recordResult;
}

auto SdlWindowRegistry::ResolveLive(WindowId id) const
    -> Result<std::reference_wrapper<const SdlWindowRegistryRecord>> {
    auto recordResult = Resolve(id);
    if (recordResult.IsErr()) {
        return recordResult;
    }
    if (recordResult.Unwrap().get().lifecycle != SdlWindowLifecycle::Live) {
        return Result<std::reference_wrapper<const SdlWindowRegistryRecord>>::Err(
            RegistryError(ErrorCode::InvalidState, "SDL window registry ID is retiring"));
    }
    return recordResult;
}

auto SdlWindowRegistry::MatchesLive(WindowId id, const SDL_Window* window) const noexcept -> bool {
    if (!id.IsValid() || window == nullptr || id.index >= slots_.size()) {
        return false;
    }
    const Slot& slot = slots_[id.index];
    return slot.generation == id.generation && slot.record.has_value() &&
           slot.record->lifecycle == SdlWindowLifecycle::Live && slot.record->id == id &&
           slot.record->window == window;
}

void SdlWindowRegistry::RemoveLiveMappings(const SdlWindowRegistryRecord& record) noexcept {
    const auto sdlIt = liveBySdlId_.find(record.sdlId);
    if (sdlIt != liveBySdlId_.end() && sdlIt->second == record.id) {
        liveBySdlId_.erase(sdlIt);
    }
    const auto windowIt = liveByWindow_.find(record.window);
    if (windowIt != liveByWindow_.end() && windowIt->second == record.id) {
        liveByWindow_.erase(windowIt);
    }
}

void SdlWindowRegistry::RecordTombstone(const SdlWindowRegistryRecord& record,
                                        std::uint64_t timestampNs) {
    tombstonesBySdlId_.insert_or_assign(record.sdlId,
                                        Tombstone{.retiredId = record.id,
                                                  .retirementTimestampNs = timestampNs,
                                                  .retirementPollEpoch = pollEpoch_});
}

auto SdlWindowRegistry::BeginRetirement(WindowId id, std::uint64_t timestampNs) -> Result<void> {
    auto recordResult = ResolveLive(id);
    if (recordResult.IsErr()) {
        return Result<void>::Err(std::move(recordResult).TakeError());
    }

    SdlWindowRegistryRecord& record = recordResult.Unwrap().get();
    RecordTombstone(record, timestampNs);
    RemoveLiveMappings(record);
    record.lifecycle = SdlWindowLifecycle::Retiring;
    --liveCount_;
    return Result<void>::Ok();
}

auto SdlWindowRegistry::Release(WindowId id, std::uint64_t timestampNs) -> Result<void> {
    auto slotResult = ResolveSlot(id);
    if (slotResult.IsErr()) {
        return Result<void>::Err(std::move(slotResult).TakeError());
    }

    Slot& slot = slotResult.Unwrap().get();
    SdlWindowRegistryRecord& record = *slot.record;
    bool tombstonePreserved = true;
    if (record.lifecycle == SdlWindowLifecycle::Live) {
        // Quarantine routing before the only potentially allocating operation. If tombstone
        // allocation fails, the native lease can still be destroyed without leaving a live map
        // entry that points at released SDL state.
        RemoveLiveMappings(record);
        record.lifecycle = SdlWindowLifecycle::Retiring;
        --liveCount_;
        try {
            RecordTombstone(record, timestampNs);
        } catch (...) {
            tombstonePreserved = false;
        }
    }

    slot.record.reset();
    --leaseCount_;
    if (slot.generation == std::numeric_limits<std::uint32_t>::max()) {
        slot.permanentlyRetired = true;
        ++permanentlyRetiredSlotCount_;
        if (!tombstonePreserved) {
            return Result<void>::Err(
                RegistryError(ErrorCode::PoolExhausted,
                              "SDL window released without a tombstone after allocation failure"));
        }
        return Result<void>::Ok();
    }

    ++slot.generation;
    freeSlots_.push_back(id.index);
    if (!tombstonePreserved) {
        return Result<void>::Err(
            RegistryError(ErrorCode::PoolExhausted,
                          "SDL window released without a tombstone after allocation failure"));
    }
    return Result<void>::Ok();
}

auto SdlWindowRegistry::ClassifyEvent(SDL_WindowID sdlId, std::uint64_t eventTimestampNs) const
    -> Result<SdlWindowEventLookup> {
    if (sdlId == 0) {
        return Result<SdlWindowEventLookup>::Ok(
            SdlWindowEventLookup{.status = SdlWindowEventLookupStatus::Unknown});
    }

    const auto liveIt = liveBySdlId_.find(sdlId);
    if (liveIt != liveBySdlId_.end()) {
        auto recordResult = ResolveLive(liveIt->second);
        if (recordResult.IsErr()) {
            return Result<SdlWindowEventLookup>::Err(std::move(recordResult).TakeError());
        }
        const SdlWindowRegistryRecord& record = recordResult.Unwrap().get();
        if (eventTimestampNs != 0 && eventTimestampNs < record.creationTimestampNs) {
            return Result<SdlWindowEventLookup>::Ok(SdlWindowEventLookup{
                .status = SdlWindowEventLookupStatus::PredatesLiveWindow,
            });
        }
        if (eventTimestampNs == 0 && tombstonesBySdlId_.contains(sdlId)) {
            return Result<SdlWindowEventLookup>::Ok(SdlWindowEventLookup{
                .status = SdlWindowEventLookupStatus::AmbiguousAfterReuse,
            });
        }
        return Result<SdlWindowEventLookup>::Ok(SdlWindowEventLookup{
            .status = SdlWindowEventLookupStatus::Live,
            .windowId = record.id,
        });
    }

    return Result<SdlWindowEventLookup>::Ok(SdlWindowEventLookup{
        .status = tombstonesBySdlId_.contains(sdlId) ? SdlWindowEventLookupStatus::Retired
                                                     : SdlWindowEventLookupStatus::Unknown,
    });
}

auto SdlWindowRegistry::CompleteSuccessfulPoll() -> Result<void> {
    if (pollEpoch_ == std::numeric_limits<std::uint64_t>::max()) {
        return Result<void>::Err(
            RegistryError(ErrorCode::PoolExhausted, "SDL window registry poll epoch is exhausted"));
    }
    ++pollEpoch_;

    for (auto it = tombstonesBySdlId_.begin(); it != tombstonesBySdlId_.end();) {
        if (it->second.retirementPollEpoch < pollEpoch_) {
            it = tombstonesBySdlId_.erase(it);
        } else {
            ++it;
        }
    }
    return Result<void>::Ok();
}

auto SdlWindowRegistry::SetGenerationForTesting(WindowId id, std::uint32_t generation)
    -> Result<WindowId> {
    if (generation == 0) {
        return Result<WindowId>::Err(RegistryError(
            ErrorCode::InvalidData, "SDL window registry test generation must be non-zero"));
    }
    auto slotResult = ResolveSlot(id);
    if (slotResult.IsErr()) {
        return Result<WindowId>::Err(std::move(slotResult).TakeError());
    }

    Slot& slot = slotResult.Unwrap().get();
    SdlWindowRegistryRecord& record = *slot.record;
    const WindowId replacement{.index = id.index, .generation = generation};
    slot.generation = generation;
    record.id = replacement;
    if (record.lifecycle == SdlWindowLifecycle::Live) {
        liveBySdlId_[record.sdlId] = replacement;
        liveByWindow_[record.window] = replacement;
    }
    return Result<WindowId>::Ok(replacement);
}

} // namespace duct::platform::detail
