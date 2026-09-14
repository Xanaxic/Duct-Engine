#include "presentation_target_registry_internal.h"

#include <limits>
#include <string_view>
#include <utility>

namespace duct::rhi::detail {

namespace {

[[nodiscard]] auto OperationName(const char* operation) -> std::string {
    return operation != nullptr ? operation : "presentation target registry";
}

[[nodiscard]] auto StateName(PresentationTargetRegistryState state) noexcept -> std::string_view {
    switch (state) {
    case PresentationTargetRegistryState::Creating:
        return "Creating";
    case PresentationTargetRegistryState::Live:
        return "Live";
    case PresentationTargetRegistryState::Retiring:
        return "Retiring";
    }
    return "Unknown";
}

[[nodiscard]] constexpr auto IsKnownPacingRole(PresentationTargetPacingRole pacingRole) noexcept
    -> bool {
    switch (pacingRole) {
    case PresentationTargetPacingRole::PrimaryFramePacer:
    case PresentationTargetPacingRole::Follower:
        return true;
    }
    return false;
}

} // namespace

auto PresentationTargetRegistry::ReserveCreation(platform::WindowId windowId,
                                                 PresentationTargetPacingRole pacingRole,
                                                 std::string debugName)
    -> Result<PresentationTargetRegistryHandle> {
    if (!windowId.IsValid()) {
        return Result<PresentationTargetRegistryHandle>::Err(
            Error(ErrorCode::InvalidData, "Presentation target creation requires a valid WindowId",
                  ErrorSubsystem::Rendering));
    }
    if (!IsKnownPacingRole(pacingRole)) {
        return Result<PresentationTargetRegistryHandle>::Err(Error(
            ErrorCode::InvalidData, "Presentation target creation received an unknown pacing role",
            ErrorSubsystem::Rendering));
    }
    if (windowSlots_.contains(windowId)) {
        return Result<PresentationTargetRegistryHandle>::Err(Error(
            ErrorCode::AlreadyExists, "A presentation target already owns the requested WindowId",
            ErrorSubsystem::Rendering));
    }

    if (pacingRole == PresentationTargetPacingRole::PrimaryFramePacer) {
        if (primarySlot_.has_value() || primaryEverCommitted_) {
            return Result<PresentationTargetRegistryHandle>::Err(
                Error(ErrorCode::AlreadyExists,
                      "A device may commit exactly one primary presentation target",
                      ErrorSubsystem::Rendering));
        }
    } else if (!HasLivePrimary()) {
        return Result<PresentationTargetRegistryHandle>::Err(
            Error(ErrorCode::InvalidState,
                  "Follower presentation target creation requires a live primary target",
                  ErrorSubsystem::Rendering));
    }

    std::uint32_t index = 0;
    if (!freeIndices_.empty()) {
        index = freeIndices_.back();
        Slot& candidate = slots_[index];
        if (candidate.permanentlyRetired || candidate.record.has_value() ||
            candidate.generation == 0) {
            return Result<PresentationTargetRegistryHandle>::Err(
                Error(ErrorCode::InvalidState, "Presentation target free-list invariant is broken",
                      ErrorSubsystem::Rendering));
        }
        freeIndices_.pop_back();
    } else {
        if (slots_.size() >= PresentationTargetRegistryHandle::kInvalidIndex) {
            return Result<PresentationTargetRegistryHandle>::Err(
                Error(ErrorCode::PoolExhausted,
                      "Presentation target registry exhausted usable slot indices",
                      ErrorSubsystem::Rendering));
        }
        index = static_cast<std::uint32_t>(slots_.size());
        slots_.emplace_back();
    }

    Slot& slot = slots_[index];
    const PresentationTargetRegistryHandle handle{.index = index, .generation = slot.generation};
    slot.record.emplace(PresentationTargetRegistryRecord{
        .handle = handle,
        .windowId = windowId,
        .pacingRole = pacingRole,
        .state = PresentationTargetRegistryState::Creating,
        .retirementSerial = 0,
        .debugName = std::move(debugName),
    });

    const auto [_, inserted] = windowSlots_.emplace(windowId, index);
    if (!inserted) {
        slot.record.reset();
        freeIndices_.push_back(index);
        return Result<PresentationTargetRegistryHandle>::Err(
            Error(ErrorCode::AlreadyExists,
                  "A presentation target concurrently reserved the requested WindowId",
                  ErrorSubsystem::Rendering));
    }

    ++targetCount_;
    if (pacingRole == PresentationTargetPacingRole::PrimaryFramePacer) {
        primarySlot_ = index;
    } else {
        ++followerCount_;
    }
    return Result<PresentationTargetRegistryHandle>::Ok(handle);
}

auto PresentationTargetRegistry::CommitCreation(PresentationTargetRegistryHandle handle)
    -> Result<void> {
    auto slotResult = ResolveSlot(handle, "Commit presentation target creation");
    if (slotResult.IsErr()) {
        return Result<void>::Err(std::move(slotResult).TakeError());
    }
    PresentationTargetRegistryRecord& record = *slotResult.Unwrap().get().record;
    if (record.state != PresentationTargetRegistryState::Creating) {
        return Result<void>::Err(
            Error(ErrorCode::InvalidState,
                  "Presentation target creation can only commit from Creating; current state=" +
                      std::string(StateName(record.state)),
                  ErrorSubsystem::Rendering));
    }
    if (record.pacingRole == PresentationTargetPacingRole::Follower && !HasLivePrimary()) {
        return Result<void>::Err(
            Error(ErrorCode::InvalidState,
                  "Follower presentation target commit requires a live primary target",
                  ErrorSubsystem::Rendering));
    }

    record.state = PresentationTargetRegistryState::Live;
    if (record.pacingRole == PresentationTargetPacingRole::PrimaryFramePacer) {
        primaryEverCommitted_ = true;
    }
    return Result<void>::Ok();
}

auto PresentationTargetRegistry::RollbackCreation(PresentationTargetRegistryHandle handle)
    -> Result<void> {
    auto slotResult = ResolveSlot(handle, "Rollback presentation target creation");
    if (slotResult.IsErr()) {
        return Result<void>::Err(std::move(slotResult).TakeError());
    }
    if (slotResult.Unwrap().get().record->state != PresentationTargetRegistryState::Creating) {
        return Result<void>::Err(
            Error(ErrorCode::InvalidState,
                  "Presentation target creation rollback requires Creating state",
                  ErrorSubsystem::Rendering));
    }

    return EraseRecordAndRecycle(handle.index, "Rollback presentation target creation");
}

auto PresentationTargetRegistry::Resolve(PresentationTargetRegistryHandle handle,
                                         const char* operation) const
    -> Result<std::reference_wrapper<const PresentationTargetRegistryRecord>> {
    return ResolveSlot(handle, operation).Map([&](auto slot) {
        return std::cref(*slot.get().record);
    });
}

auto PresentationTargetRegistry::ResolveLive(PresentationTargetRegistryHandle handle,
                                             const char* operation) const
    -> Result<std::reference_wrapper<const PresentationTargetRegistryRecord>> {
    auto recordResult = Resolve(handle, operation);
    if (recordResult.IsErr()) {
        return recordResult;
    }
    const PresentationTargetRegistryRecord& record = recordResult.Unwrap().get();
    if (record.state != PresentationTargetRegistryState::Live) {
        return Result<std::reference_wrapper<const PresentationTargetRegistryRecord>>::Err(Error(
            ErrorCode::InvalidState,
            OperationName(operation) +
                ": presentation target is not Live; state=" + std::string(StateName(record.state)),
            ErrorSubsystem::Rendering));
    }
    return recordResult;
}

auto PresentationTargetRegistry::BeginRetirement(PresentationTargetRegistryHandle handle)
    -> Result<PresentationTargetRetirementKey> {
    auto slotResult = ResolveSlot(handle, "Begin presentation target retirement");
    if (slotResult.IsErr()) {
        return Result<PresentationTargetRetirementKey>::Err(std::move(slotResult).TakeError());
    }
    PresentationTargetRegistryRecord& record = *slotResult.Unwrap().get().record;
    if (record.state != PresentationTargetRegistryState::Live) {
        return Result<PresentationTargetRetirementKey>::Err(
            Error(ErrorCode::InvalidState,
                  "Begin presentation target retirement: presentation target is not Live; state=" +
                      std::string(StateName(record.state)),
                  ErrorSubsystem::Rendering));
    }
    if (record.pacingRole == PresentationTargetPacingRole::PrimaryFramePacer &&
        followerCount_ != 0) {
        return Result<PresentationTargetRetirementKey>::Err(
            Error(ErrorCode::InvalidState,
                  "Primary presentation target must retire after every follower target",
                  ErrorSubsystem::Rendering));
    }
    if (nextRetirementSerial_ == 0) {
        return Result<PresentationTargetRetirementKey>::Err(Error(
            ErrorCode::PoolExhausted, "Presentation target retirement serial space is exhausted",
            ErrorSubsystem::Rendering));
    }

    const std::uint64_t serial = nextRetirementSerial_;
    if (nextRetirementSerial_ == std::numeric_limits<std::uint64_t>::max()) {
        nextRetirementSerial_ = 0;
    } else {
        ++nextRetirementSerial_;
    }
    record.state = PresentationTargetRegistryState::Retiring;
    record.retirementSerial = serial;
    return Result<PresentationTargetRetirementKey>::Ok({
        .serial = serial,
        .index = handle.index,
        .generation = handle.generation,
    });
}

auto PresentationTargetRegistry::ResolveRetiring(PresentationTargetRetirementKey key,
                                                 const char* operation) const
    -> Result<std::reference_wrapper<const PresentationTargetRegistryRecord>> {
    if (!key.IsValid()) {
        return Result<std::reference_wrapper<const PresentationTargetRegistryRecord>>::Err(
            Error(ErrorCode::InvalidData, OperationName(operation) + ": invalid retirement key",
                  ErrorSubsystem::Rendering));
    }
    const PresentationTargetRegistryHandle handle{.index = key.index, .generation = key.generation};
    auto recordResult = Resolve(handle, operation);
    if (recordResult.IsErr()) {
        return recordResult;
    }
    const PresentationTargetRegistryRecord& record = recordResult.Unwrap().get();
    if (record.state != PresentationTargetRegistryState::Retiring ||
        record.retirementSerial != key.serial) {
        return Result<std::reference_wrapper<const PresentationTargetRegistryRecord>>::Err(
            Error(ErrorCode::InvalidData,
                  OperationName(operation) + ": stale or mismatched retirement key",
                  ErrorSubsystem::Rendering));
    }
    return recordResult;
}

auto PresentationTargetRegistry::CompleteRetirement(PresentationTargetRetirementKey key)
    -> Result<void> {
    auto recordResult = ResolveRetiring(key, "Complete presentation target retirement");
    if (recordResult.IsErr()) {
        return Result<void>::Err(std::move(recordResult).TakeError());
    }
    return EraseRecordAndRecycle(key.index, "Complete presentation target retirement");
}

auto PresentationTargetRegistry::ValidateEmpty(const char* operation) const -> Result<void> {
    if (targetCount_ == 0 && windowSlots_.empty() && !primarySlot_.has_value()) {
        return Result<void>::Ok();
    }
    return Result<void>::Err(Error(
        ErrorCode::InvalidState,
        OperationName(operation) + ": presentation target registry is not empty; " + "targets=" +
            std::to_string(targetCount_) + ", followers=" + std::to_string(followerCount_),
        ErrorSubsystem::Rendering));
}

auto PresentationTargetRegistry::LiveTargetCount() const noexcept -> std::uint32_t {
    std::uint32_t liveCount = 0;
    for (const Slot& slot : slots_) {
        if (slot.record.has_value() &&
            slot.record->state == PresentationTargetRegistryState::Live) {
            ++liveCount;
        }
    }
    return liveCount;
}

auto PresentationTargetRegistry::HasLivePrimary() const noexcept -> bool {
    if (!primarySlot_.has_value() || *primarySlot_ >= slots_.size()) {
        return false;
    }
    const Slot& slot = slots_[*primarySlot_];
    return slot.record.has_value() &&
           slot.record->pacingRole == PresentationTargetPacingRole::PrimaryFramePacer &&
           slot.record->state == PresentationTargetRegistryState::Live;
}

auto PresentationTargetRegistry::ResolveSlot(PresentationTargetRegistryHandle handle,
                                             const char* operation)
    -> Result<std::reference_wrapper<Slot>> {
    if (!handle.IsValid()) {
        return Result<std::reference_wrapper<Slot>>::Err(
            Error(ErrorCode::InvalidData,
                  OperationName(operation) + ": invalid presentation target handle",
                  ErrorSubsystem::Rendering));
    }
    if (handle.index >= slots_.size()) {
        return Result<std::reference_wrapper<Slot>>::Err(
            Error(ErrorCode::InvalidData,
                  OperationName(operation) + ": stale or destroyed presentation target handle",
                  ErrorSubsystem::Rendering));
    }
    Slot& slot = slots_[handle.index];
    if (slot.permanentlyRetired || slot.generation != handle.generation ||
        !slot.record.has_value()) {
        return Result<std::reference_wrapper<Slot>>::Err(
            Error(ErrorCode::InvalidData,
                  OperationName(operation) + ": stale or destroyed presentation target handle",
                  ErrorSubsystem::Rendering));
    }
    return Result<std::reference_wrapper<Slot>>::Ok(std::ref(slot));
}

auto PresentationTargetRegistry::ResolveSlot(PresentationTargetRegistryHandle handle,
                                             const char* operation) const
    -> Result<std::reference_wrapper<const Slot>> {
    if (!handle.IsValid()) {
        return Result<std::reference_wrapper<const Slot>>::Err(
            Error(ErrorCode::InvalidData,
                  OperationName(operation) + ": invalid presentation target handle",
                  ErrorSubsystem::Rendering));
    }
    if (handle.index >= slots_.size()) {
        return Result<std::reference_wrapper<const Slot>>::Err(
            Error(ErrorCode::InvalidData,
                  OperationName(operation) + ": stale or destroyed presentation target handle",
                  ErrorSubsystem::Rendering));
    }
    const Slot& slot = slots_[handle.index];
    if (slot.permanentlyRetired || slot.generation != handle.generation ||
        !slot.record.has_value()) {
        return Result<std::reference_wrapper<const Slot>>::Err(
            Error(ErrorCode::InvalidData,
                  OperationName(operation) + ": stale or destroyed presentation target handle",
                  ErrorSubsystem::Rendering));
    }
    return Result<std::reference_wrapper<const Slot>>::Ok(std::cref(slot));
}

auto PresentationTargetRegistry::EraseRecordAndRecycle(std::uint32_t index, const char* operation)
    -> Result<void> {
    if (index >= slots_.size() || !slots_[index].record.has_value()) {
        return Result<void>::Err(
            Error(ErrorCode::InvalidState,
                  OperationName(operation) + ": presentation target slot invariant is broken",
                  ErrorSubsystem::Rendering));
    }
    Slot& slot = slots_[index];
    const PresentationTargetRegistryRecord& record = *slot.record;
    const auto windowIt = windowSlots_.find(record.windowId);
    if (windowIt == windowSlots_.end() || windowIt->second != index || targetCount_ == 0) {
        return Result<void>::Err(Error(
            ErrorCode::InvalidState,
            OperationName(operation) + ": presentation target registry index invariant is broken",
            ErrorSubsystem::Rendering));
    }
    if (record.pacingRole == PresentationTargetPacingRole::PrimaryFramePacer) {
        if (!primarySlot_.has_value() || *primarySlot_ != index) {
            return Result<void>::Err(Error(ErrorCode::InvalidState,
                                           OperationName(operation) +
                                               ": primary presentation target invariant is broken",
                                           ErrorSubsystem::Rendering));
        }
    } else if (followerCount_ == 0) {
        return Result<void>::Err(Error(
            ErrorCode::InvalidState,
            OperationName(operation) + ": follower presentation target count invariant is broken",
            ErrorSubsystem::Rendering));
    }

    windowSlots_.erase(windowIt);

    if (record.pacingRole == PresentationTargetPacingRole::PrimaryFramePacer) {
        primarySlot_.reset();
    } else {
        --followerCount_;
    }
    --targetCount_;

    slot.record.reset();
    if (slot.generation == std::numeric_limits<std::uint32_t>::max()) {
        slot.permanentlyRetired = true;
        return Result<void>::Ok();
    }
    ++slot.generation;
    freeIndices_.push_back(index);
    return Result<void>::Ok();
}

auto PresentationTargetRegistry::SetGenerationForTesting(PresentationTargetRegistryHandle handle,
                                                         std::uint32_t generation)
    -> Result<PresentationTargetRegistryHandle> {
    if (generation == 0) {
        return Result<PresentationTargetRegistryHandle>::Err(
            Error(ErrorCode::InvalidData, "Presentation target test generation must be non-zero",
                  ErrorSubsystem::Rendering));
    }
    auto slotResult = ResolveSlot(handle, "Set presentation target generation for testing");
    if (slotResult.IsErr()) {
        return Result<PresentationTargetRegistryHandle>::Err(std::move(slotResult).TakeError());
    }
    Slot& slot = slotResult.Unwrap().get();
    if (slot.record->state != PresentationTargetRegistryState::Creating) {
        return Result<PresentationTargetRegistryHandle>::Err(
            Error(ErrorCode::InvalidState,
                  "Presentation target test generation may change only while Creating",
                  ErrorSubsystem::Rendering));
    }

    slot.generation = generation;
    slot.record->handle.generation = generation;
    return Result<PresentationTargetRegistryHandle>::Ok(slot.record->handle);
}

} // namespace duct::rhi::detail
