#include "engine/platform/sdl3/window_registry_sdl3_internal.h"

#include "engine/core/log/log.h"

#include <limits>
#include <new>
#include <string>
#include <utility>

namespace duct::platform::detail {

namespace {

constexpr log::Category kLogCategory{"Platform"};

} // namespace

auto SdlWindowGenerationDomain::GenerationForSlot(std::uint32_t slotIndex)
    -> Result<std::uint32_t> {
    if (slotIndex >= WindowId::kInvalidIndex) {
        return Result<std::uint32_t>::Err(Error(
            ErrorCode::PoolExhausted, "SDL window generation domain exhausted usable slot indices",
            duct::ErrorSubsystem::Platform));
    }
    if (slotIndex >= generations_.size()) {
        generations_.resize(static_cast<std::size_t>(slotIndex) + 1U,
                            SdlWindowRegistry::kInitialGeneration);
    }
    return Result<std::uint32_t>::Ok(generations_[slotIndex]);
}

auto SdlWindowGenerationDomain::Advance(std::uint32_t slotIndex,
                                        std::uint32_t currentGeneration) noexcept -> bool {
    if (currentGeneration == 0 || slotIndex >= generations_.size()) {
        return false;
    }
    if (generations_[slotIndex] != currentGeneration) {
        // Fail closed: a corrupted domain must never cycle back to an outstanding identity.
        generations_[slotIndex] = 0;
        return false;
    }
    generations_[slotIndex] =
        currentGeneration == std::numeric_limits<std::uint32_t>::max() ? 0 : currentGeneration + 1U;
    return true;
}

SdlWindowRegistry::SdlWindowRegistry(SdlWindowGenerationDomain* generationDomain) noexcept
    : generationDomain_(generationDomain) {}

SdlWindowRegistry::~SdlWindowRegistry() {
    if (generationDomain_ == nullptr) {
        return;
    }
    for (const Slot& slot : slots_) {
        if (slot.record.has_value() &&
            !generationDomain_->Advance(slot.record->id.index, slot.record->id.generation)) {
            DUCT_LOG_ERROR(kLogCategory,
                           "Failed to retire WindowId generation %u for slot %u during registry "
                           "teardown; slot permanently quarantined where possible",
                           slot.record->id.generation, slot.record->id.index);
        }
    }
}

auto SdlWindowRegistry::Register(SDL_Window* window, SDL_WindowID sdlId,
                                 std::uint64_t creationTimestampNs, std::optional<WindowId> parent)
    -> Result<WindowId> {
    if (window == nullptr) {
        return Result<WindowId>::Err(Error(ErrorCode::InvalidData,
                                           "SDL window registry requires a native window",
                                           duct::ErrorSubsystem::Platform));
    }
    if (sdlId == 0) {
        return Result<WindowId>::Err(Error(ErrorCode::InvalidData,
                                           "SDL window registry ID must be non-zero",
                                           duct::ErrorSubsystem::Platform));
    }
    if (liveBySdlId_.contains(sdlId)) {
        return Result<WindowId>::Err(
            Error(ErrorCode::InvalidData, "SDL window registry already owns the live SDL window ID",
                  duct::ErrorSubsystem::Platform));
    }
    if (liveByWindow_.contains(window)) {
        return Result<WindowId>::Err(Error(ErrorCode::InvalidData,
                                           "SDL window registry already owns the native window",
                                           duct::ErrorSubsystem::Platform));
    }
    if (parent.has_value()) {
        auto parentResult = ResolveLive(*parent);
        if (parentResult.IsErr()) {
            return Result<WindowId>::Err(
                std::move(parentResult).TakeError().WithContext("Window parent is not live"));
        }
    }

    std::uint32_t slotIndex = 0;
    bool reusingSlot = false;
    if (!freeSlots_.empty()) {
        slotIndex = freeSlots_.back();
        freeSlots_.pop_back();
        reusingSlot = true;
    } else {
        for (;;) {
            if (slots_.size() >= static_cast<std::size_t>(WindowId::kInvalidIndex)) {
                return Result<WindowId>::Err(
                    Error(ErrorCode::PoolExhausted,
                          "SDL window registry has exhausted usable slot indices",
                          duct::ErrorSubsystem::Platform));
            }
            // Keep one free-list element of capacity per slot. Release can then return a reusable
            // slot without allocating after it has quarantined the live native identity.
            freeSlots_.reserve(slots_.size() + 1U);
            slotIndex = static_cast<std::uint32_t>(slots_.size());
            std::uint32_t initialGeneration = kInitialGeneration;
            if (generationDomain_ != nullptr) {
                auto generation = generationDomain_->GenerationForSlot(slotIndex);
                if (generation.IsErr()) {
                    return Result<WindowId>::Err(std::move(generation).TakeError());
                }
                initialGeneration = generation.Unwrap();
            }
            if (initialGeneration == 0) {
                slots_.push_back(Slot{.generation = 0, .permanentlyRetired = true});
                ++permanentlyRetiredSlotCount_;
                continue;
            }
            slots_.push_back(Slot{.generation = initialGeneration});
            break;
        }
    }

    Slot& slot = slots_[slotIndex];
    if (slot.record.has_value() || slot.permanentlyRetired || slot.generation == 0) {
        if (reusingSlot) {
            freeSlots_.push_back(slotIndex);
        } else {
            slots_.pop_back();
        }
        return Result<WindowId>::Err(Error(ErrorCode::InvalidState,
                                           "SDL window registry free-slot invariant is broken",
                                           duct::ErrorSubsystem::Platform));
    }
    if (generationDomain_ != nullptr) {
        auto generation = generationDomain_->GenerationForSlot(slotIndex);
        if (generation.IsErr() || generation.Unwrap() != slot.generation) {
            if (reusingSlot) {
                freeSlots_.push_back(slotIndex);
            } else {
                slots_.pop_back();
            }
            return Result<WindowId>::Err(Error(ErrorCode::InvalidState,
                                               "SDL window generation domain is out of sync",
                                               duct::ErrorSubsystem::Platform));
        }
    }

    const WindowId id{.index = slotIndex, .generation = slot.generation};
    slot.record.emplace(SdlWindowRegistryRecord{
        .id = id,
        .window = window,
        .sdlId = sdlId,
        .creationTimestampNs = creationTimestampNs,
        .creationPollEpoch = pollEpoch_,
        .lifecycle = SdlWindowLifecycle::Live,
        .parent = parent,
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
        return Result<std::reference_wrapper<Slot>>::Err(Error(ErrorCode::InvalidData,
                                                               "SDL window registry ID is invalid",
                                                               duct::ErrorSubsystem::Platform));
    }
    if (id.index >= slots_.size()) {
        return Result<std::reference_wrapper<Slot>>::Err(
            Error(ErrorCode::InvalidData, "SDL window registry index is out of range",
                  duct::ErrorSubsystem::Platform));
    }

    Slot& slot = slots_[id.index];
    if (!slot.record.has_value()) {
        return Result<std::reference_wrapper<Slot>>::Err(
            Error(ErrorCode::InvalidData, "SDL window registry slot is not live",
                  duct::ErrorSubsystem::Platform));
    }
    if (slot.generation != id.generation) {
        return Result<std::reference_wrapper<Slot>>::Err(
            Error(ErrorCode::InvalidData, "SDL window registry generation mismatch",
                  duct::ErrorSubsystem::Platform));
    }
    return Result<std::reference_wrapper<Slot>>::Ok(std::ref(slot));
}

auto SdlWindowRegistry::ResolveSlot(WindowId id) const
    -> Result<std::reference_wrapper<const Slot>> {
    if (!id.IsValid()) {
        return Result<std::reference_wrapper<const Slot>>::Err(
            Error(ErrorCode::InvalidData, "SDL window registry ID is invalid",
                  duct::ErrorSubsystem::Platform));
    }
    if (id.index >= slots_.size()) {
        return Result<std::reference_wrapper<const Slot>>::Err(
            Error(ErrorCode::InvalidData, "SDL window registry index is out of range",
                  duct::ErrorSubsystem::Platform));
    }

    const Slot& slot = slots_[id.index];
    if (!slot.record.has_value()) {
        return Result<std::reference_wrapper<const Slot>>::Err(
            Error(ErrorCode::InvalidData, "SDL window registry slot is not live",
                  duct::ErrorSubsystem::Platform));
    }
    if (slot.generation != id.generation) {
        return Result<std::reference_wrapper<const Slot>>::Err(
            Error(ErrorCode::InvalidData, "SDL window registry generation mismatch",
                  duct::ErrorSubsystem::Platform));
    }
    return Result<std::reference_wrapper<const Slot>>::Ok(std::cref(slot));
}

auto SdlWindowRegistry::Resolve(WindowId id)
    -> Result<std::reference_wrapper<SdlWindowRegistryRecord>> {
    return ResolveSlot(id).Map([&](auto slot) { return std::ref(*slot.get().record); });
}

auto SdlWindowRegistry::Resolve(WindowId id) const
    -> Result<std::reference_wrapper<const SdlWindowRegistryRecord>> {
    return ResolveSlot(id).Map([&](auto slot) { return std::cref(*slot.get().record); });
}

auto SdlWindowRegistry::ResolveLive(WindowId id)
    -> Result<std::reference_wrapper<SdlWindowRegistryRecord>> {
    auto recordResult = Resolve(id);
    if (recordResult.IsErr()) {
        return recordResult;
    }
    if (recordResult.Unwrap().get().lifecycle != SdlWindowLifecycle::Live) {
        return Result<std::reference_wrapper<SdlWindowRegistryRecord>>::Err(
            Error(ErrorCode::InvalidState, "SDL window registry ID is retiring",
                  duct::ErrorSubsystem::Platform));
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
            Error(ErrorCode::InvalidState, "SDL window registry ID is retiring",
                  duct::ErrorSubsystem::Platform));
    }
    return recordResult;
}

auto SdlWindowRegistry::ResolveLiveWindow(const SDL_Window* window) const -> Result<WindowId> {
    if (window == nullptr) {
        return Result<WindowId>::Err(Error(ErrorCode::InvalidData,
                                           "SDL window pointer must not be null",
                                           duct::ErrorSubsystem::Platform));
    }
    const auto liveIt = liveByWindow_.find(const_cast<SDL_Window*>(window));
    if (liveIt == liveByWindow_.end()) {
        return Result<WindowId>::Err(Error(ErrorCode::InvalidState,
                                           "SDL pointer-focus window is not owned by this Platform",
                                           duct::ErrorSubsystem::Platform));
    }
    auto recordResult = ResolveLive(liveIt->second);
    if (recordResult.IsErr()) {
        return Result<WindowId>::Err(std::move(recordResult).TakeError());
    }
    const SdlWindowRegistryRecord& record = recordResult.Unwrap().get();
    if (record.window != window) {
        return Result<WindowId>::Err(Error(ErrorCode::InvalidState,
                                           "SDL live-window reverse mapping is inconsistent",
                                           duct::ErrorSubsystem::Platform));
    }
    return Result<WindowId>::Ok(record.id);
}

auto SdlWindowRegistry::MatchesLease(WindowId id, const SDL_Window* window) const noexcept -> bool {
    if (!id.IsValid() || window == nullptr || id.index >= slots_.size()) {
        return false;
    }
    const Slot& slot = slots_[id.index];
    return slot.generation == id.generation && slot.record.has_value() && slot.record->id == id &&
           slot.record->window == window;
}

auto SdlWindowRegistry::MatchesLive(WindowId id, const SDL_Window* window) const noexcept -> bool {
    return MatchesLease(id, window) &&
           slots_[id.index].record->lifecycle == SdlWindowLifecycle::Live;
}

auto SdlWindowRegistry::PrepareParentChange(WindowId child, std::optional<WindowId> parent) const
    -> Result<SdlWindowParentChange> {
    auto childResult = ResolveLive(child);
    if (childResult.IsErr()) {
        return Result<SdlWindowParentChange>::Err(std::move(childResult).TakeError());
    }
    const SdlWindowRegistryRecord& childRecord = childResult.Unwrap().get();
    if (parent.has_value() && *parent == child) {
        return Result<SdlWindowParentChange>::Err(Error(ErrorCode::InvalidData,
                                                        "A window cannot be its own parent",
                                                        duct::ErrorSubsystem::Platform));
    }
    if (childRecord.parent == parent) {
        return Result<SdlWindowParentChange>::Err(Error(ErrorCode::InvalidState,
                                                        "Window already has the requested parent",
                                                        duct::ErrorSubsystem::Platform));
    }

    SDL_Window* previousParentWindow = nullptr;
    if (childRecord.parent.has_value()) {
        auto previousResult = ResolveLive(*childRecord.parent);
        if (previousResult.IsErr()) {
            return Result<SdlWindowParentChange>::Err(Error(
                ErrorCode::InvalidState, "Live window has a non-live parent registry relation",
                duct::ErrorSubsystem::Platform));
        }
        previousParentWindow = previousResult.Unwrap().get().window;
    }

    SDL_Window* requestedParentWindow = nullptr;
    if (parent.has_value()) {
        auto parentResult = ResolveLive(*parent);
        if (parentResult.IsErr()) {
            return Result<SdlWindowParentChange>::Err(
                std::move(parentResult)
                    .TakeError()
                    .WithContext("Requested window parent is not live"));
        }
        requestedParentWindow = parentResult.Unwrap().get().window;

        if (childRecord.parent.has_value() &&
            parentResult.Unwrap().get().parent == childRecord.parent) {
            return Result<SdlWindowParentChange>::Err(
                Error(ErrorCode::InvalidData,
                      "Unparent the window before reparenting it to a current sibling",
                      duct::ErrorSubsystem::Platform));
        }

        std::optional<WindowId> ancestor = parent;
        std::size_t visited = 0;
        while (ancestor.has_value()) {
            if (*ancestor == child) {
                return Result<SdlWindowParentChange>::Err(
                    Error(ErrorCode::InvalidData, "Window parent relation would form a cycle",
                          duct::ErrorSubsystem::Platform));
            }
            if (++visited > slots_.size()) {
                return Result<SdlWindowParentChange>::Err(Error(
                    ErrorCode::InvalidState, "Window parent registry already contains a cycle",
                    duct::ErrorSubsystem::Platform));
            }
            auto ancestorResult = ResolveLive(*ancestor);
            if (ancestorResult.IsErr()) {
                return Result<SdlWindowParentChange>::Err(
                    Error(ErrorCode::InvalidState, "Window parent chain contains a non-live entry",
                          duct::ErrorSubsystem::Platform));
            }
            ancestor = ancestorResult.Unwrap().get().parent;
        }
    }

    return Result<SdlWindowParentChange>::Ok(SdlWindowParentChange{
        .childId = child,
        .previousParent = childRecord.parent,
        .requestedParent = parent,
        .childWindow = childRecord.window,
        .previousParentWindow = previousParentWindow,
        .requestedParentWindow = requestedParentWindow,
    });
}

auto SdlWindowRegistry::CommitParentChange(const SdlWindowParentChange& change) noexcept -> bool {
    if (!change.childId.IsValid() || change.childWindow == nullptr ||
        change.childId.index >= slots_.size()) {
        return false;
    }
    Slot& childSlot = slots_[change.childId.index];
    if (childSlot.generation != change.childId.generation || !childSlot.record.has_value() ||
        childSlot.record->lifecycle != SdlWindowLifecycle::Live ||
        childSlot.record->window != change.childWindow ||
        childSlot.record->parent != change.previousParent) {
        return false;
    }
    if (change.requestedParent.has_value()) {
        if (change.requestedParent->index >= slots_.size()) {
            return false;
        }
        const Slot& parentSlot = slots_[change.requestedParent->index];
        if (parentSlot.generation != change.requestedParent->generation ||
            !parentSlot.record.has_value() ||
            parentSlot.record->lifecycle != SdlWindowLifecycle::Live ||
            parentSlot.record->window != change.requestedParentWindow) {
            return false;
        }
    } else if (change.requestedParentWindow != nullptr) {
        return false;
    }
    childSlot.record->parent = change.requestedParent;
    return true;
}

auto SdlWindowRegistry::FindFirstChild(WindowId parent) const noexcept
    -> std::optional<SdlWindowChildSnapshot> {
    for (const Slot& slot : slots_) {
        if (slot.record.has_value() && slot.record->parent == parent) {
            return SdlWindowChildSnapshot{.id = slot.record->id,
                                          .window = slot.record->window,
                                          .lifecycle = slot.record->lifecycle};
        }
    }
    return std::nullopt;
}

auto SdlWindowRegistry::ClearParentForDestruction(WindowId child, WindowId expectedParent) noexcept
    -> bool {
    if (!child.IsValid() || child.index >= slots_.size()) {
        return false;
    }
    Slot& childSlot = slots_[child.index];
    if (childSlot.generation != child.generation || !childSlot.record.has_value() ||
        childSlot.record->id != child || childSlot.record->parent != expectedParent) {
        return false;
    }
    childSlot.record->parent.reset();
    return true;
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

    for (const Slot& slot : slots_) {
        if (slot.record.has_value() && slot.record->parent == id &&
            slot.record->lifecycle == SdlWindowLifecycle::Live) {
            return Result<void>::Err(
                Error(ErrorCode::InvalidState,
                      "Window cannot begin retirement while it still has a live child",
                      duct::ErrorSubsystem::Platform));
        }
    }

    SdlWindowRegistryRecord& record = recordResult.Unwrap().get();
    try {
        RecordTombstone(record, timestampNs);
    } catch (const std::bad_alloc&) {
        return Result<void>::Err(
            Error(ErrorCode::PoolExhausted,
                  "Window retirement could not reserve its stale-event tombstone",
                  duct::ErrorSubsystem::Platform));
    }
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
    if (FindFirstChild(id).has_value()) {
        return Result<void>::Err(
            Error(ErrorCode::InvalidState,
                  "Window lease cannot be released while child window leases still reference it",
                  duct::ErrorSubsystem::Platform));
    }
    if (generationDomain_ != nullptr && !generationDomain_->Advance(id.index, id.generation)) {
        return Result<void>::Err(Error(ErrorCode::InvalidState,
                                       "SDL window generation domain advance failed",
                                       duct::ErrorSubsystem::Platform));
    }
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

    record.parent.reset();
    slot.record.reset();
    --leaseCount_;
    if (slot.generation == std::numeric_limits<std::uint32_t>::max()) {
        slot.permanentlyRetired = true;
        ++permanentlyRetiredSlotCount_;
        if (!tombstonePreserved) {
            return Result<void>::Err(
                Error(ErrorCode::PoolExhausted,
                      "SDL window released without a tombstone after allocation failure",
                      duct::ErrorSubsystem::Platform));
        }
        return Result<void>::Ok();
    }

    ++slot.generation;
    freeSlots_.push_back(id.index);
    if (!tombstonePreserved) {
        return Result<void>::Err(
            Error(ErrorCode::PoolExhausted,
                  "SDL window released without a tombstone after allocation failure",
                  duct::ErrorSubsystem::Platform));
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
        return Result<void>::Err(Error(ErrorCode::PoolExhausted,
                                       "SDL window registry poll epoch is exhausted",
                                       duct::ErrorSubsystem::Platform));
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
        return Result<WindowId>::Err(Error(ErrorCode::InvalidData,
                                           "SDL window registry test generation must be non-zero",
                                           duct::ErrorSubsystem::Platform));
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
    for (Slot& other : slots_) {
        if (other.record.has_value() && other.record->parent == id) {
            other.record->parent = replacement;
        }
    }
    if (record.lifecycle == SdlWindowLifecycle::Live) {
        liveBySdlId_[record.sdlId] = replacement;
        liveByWindow_[record.window] = replacement;
    }
    return Result<WindowId>::Ok(replacement);
}

} // namespace duct::platform::detail
