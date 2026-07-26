#include "presentation_target_registry_internal.h"

#include <limits>
#include <string_view>
#include <utility>

namespace duct::rhi::detail {

namespace {

[[nodiscard]] auto RegistryError(ErrorCode code, std::string message) -> Error {
    return Error(code, std::move(message), ErrorSubsystem::Rendering);
}

[[nodiscard]] auto OperationName(const char* operation) -> std::string {
    return operation != nullptr ? operation : "presentation target registry";
}

[[nodiscard]] auto StateName(BackendPresentationTargetRegistryState state) noexcept
    -> std::string_view {
    switch (state) {
    case BackendPresentationTargetRegistryState::Creating:
        return "Creating";
    case BackendPresentationTargetRegistryState::Live:
        return "Live";
    case BackendPresentationTargetRegistryState::Retiring:
        return "Retiring";
    }
    return "Unknown";
}

[[nodiscard]] constexpr auto
IsKnownPacingRole(BackendPresentationTargetPacingRole pacingRole) noexcept -> bool {
    switch (pacingRole) {
    case BackendPresentationTargetPacingRole::PrimaryFramePacer:
    case BackendPresentationTargetPacingRole::Follower:
        return true;
    }
    return false;
}

} // namespace

auto BackendPresentationTargetRegistry::ReserveCreation(
    platform::WindowId windowId, BackendPresentationTargetPacingRole pacingRole,
    std::string debugName) -> Result<BackendPresentationTargetHandle> {
    if (!windowId.IsValid()) {
        return Result<BackendPresentationTargetHandle>::Err(RegistryError(
            ErrorCode::InvalidData, "Presentation target creation requires a valid WindowId"));
    }
    if (!IsKnownPacingRole(pacingRole)) {
        return Result<BackendPresentationTargetHandle>::Err(
            RegistryError(ErrorCode::InvalidData,
                          "Presentation target creation received an unknown pacing role"));
    }
    if (windowSlots_.contains(windowId)) {
        return Result<BackendPresentationTargetHandle>::Err(RegistryError(
            ErrorCode::AlreadyExists, "A presentation target already owns the requested WindowId"));
    }

    if (pacingRole == BackendPresentationTargetPacingRole::PrimaryFramePacer) {
        if (primarySlot_.has_value() || primaryEverCommitted_) {
            return Result<BackendPresentationTargetHandle>::Err(
                RegistryError(ErrorCode::AlreadyExists,
                              "A device may commit exactly one primary presentation target"));
        }
    } else if (!HasLivePrimary()) {
        return Result<BackendPresentationTargetHandle>::Err(
            RegistryError(ErrorCode::InvalidState,
                          "Follower presentation target creation requires a live primary target"));
    }

    std::uint32_t index = 0;
    if (!freeIndices_.empty()) {
        index = freeIndices_.back();
        Slot& candidate = slots_[index];
        if (candidate.permanentlyRetired || candidate.record.has_value() ||
            candidate.generation == 0) {
            return Result<BackendPresentationTargetHandle>::Err(RegistryError(
                ErrorCode::InvalidState, "Presentation target free-list invariant is broken"));
        }
        freeIndices_.pop_back();
    } else {
        if (slots_.size() >= BackendPresentationTargetHandle::kInvalidIndex) {
            return Result<BackendPresentationTargetHandle>::Err(
                RegistryError(ErrorCode::PoolExhausted,
                              "Presentation target registry exhausted usable slot indices"));
        }
        index = static_cast<std::uint32_t>(slots_.size());
        slots_.emplace_back();
    }

    Slot& slot = slots_[index];
    const BackendPresentationTargetHandle handle{.index = index, .generation = slot.generation};
    slot.record.emplace(BackendPresentationTargetRegistryRecord{
        .handle = handle,
        .windowId = windowId,
        .pacingRole = pacingRole,
        .state = BackendPresentationTargetRegistryState::Creating,
        .retirementSerial = 0,
        .debugName = std::move(debugName),
    });

    const auto [_, inserted] = windowSlots_.emplace(windowId, index);
    if (!inserted) {
        slot.record.reset();
        freeIndices_.push_back(index);
        return Result<BackendPresentationTargetHandle>::Err(
            RegistryError(ErrorCode::AlreadyExists,
                          "A presentation target concurrently reserved the requested WindowId"));
    }

    ++targetCount_;
    if (pacingRole == BackendPresentationTargetPacingRole::PrimaryFramePacer) {
        primarySlot_ = index;
    } else {
        ++followerCount_;
    }
    return Result<BackendPresentationTargetHandle>::Ok(handle);
}

auto BackendPresentationTargetRegistry::CommitCreation(BackendPresentationTargetHandle handle)
    -> Result<void> {
    auto slotResult = ResolveSlot(handle, "Commit presentation target creation");
    if (slotResult.IsErr()) {
        return Result<void>::Err(std::move(slotResult).TakeError());
    }
    BackendPresentationTargetRegistryRecord& record = *slotResult.Unwrap().get().record;
    if (record.state != BackendPresentationTargetRegistryState::Creating) {
        return Result<void>::Err(RegistryError(
            ErrorCode::InvalidState,
            "Presentation target creation can only commit from Creating; current state=" +
                std::string(StateName(record.state))));
    }
    if (record.pacingRole == BackendPresentationTargetPacingRole::Follower && !HasLivePrimary()) {
        return Result<void>::Err(
            RegistryError(ErrorCode::InvalidState,
                          "Follower presentation target commit requires a live primary target"));
    }

    record.state = BackendPresentationTargetRegistryState::Live;
    if (record.pacingRole == BackendPresentationTargetPacingRole::PrimaryFramePacer) {
        primaryEverCommitted_ = true;
    }
    return Result<void>::Ok();
}

auto BackendPresentationTargetRegistry::RollbackCreation(BackendPresentationTargetHandle handle)
    -> Result<void> {
    auto slotResult = ResolveSlot(handle, "Rollback presentation target creation");
    if (slotResult.IsErr()) {
        return Result<void>::Err(std::move(slotResult).TakeError());
    }
    if (slotResult.Unwrap().get().record->state !=
        BackendPresentationTargetRegistryState::Creating) {
        return Result<void>::Err(
            RegistryError(ErrorCode::InvalidState,
                          "Presentation target creation rollback requires Creating state"));
    }

    return EraseRecordAndRecycle(handle.index, "Rollback presentation target creation");
}

auto BackendPresentationTargetRegistry::Resolve(BackendPresentationTargetHandle handle,
                                                const char* operation) const
    -> Result<std::reference_wrapper<const BackendPresentationTargetRegistryRecord>> {
    auto slotResult = ResolveSlot(handle, operation);
    if (slotResult.IsErr()) {
        return Result<std::reference_wrapper<const BackendPresentationTargetRegistryRecord>>::Err(
            std::move(slotResult).TakeError());
    }
    return Result<std::reference_wrapper<const BackendPresentationTargetRegistryRecord>>::Ok(
        std::cref(*slotResult.Unwrap().get().record));
}

auto BackendPresentationTargetRegistry::ResolveLive(BackendPresentationTargetHandle handle,
                                                    const char* operation) const
    -> Result<std::reference_wrapper<const BackendPresentationTargetRegistryRecord>> {
    auto recordResult = Resolve(handle, operation);
    if (recordResult.IsErr()) {
        return recordResult;
    }
    const BackendPresentationTargetRegistryRecord& record = recordResult.Unwrap().get();
    if (record.state != BackendPresentationTargetRegistryState::Live) {
        return Result<std::reference_wrapper<const BackendPresentationTargetRegistryRecord>>::Err(
            RegistryError(ErrorCode::InvalidState, OperationName(operation) +
                                                       ": presentation target is not Live; state=" +
                                                       std::string(StateName(record.state))));
    }
    return recordResult;
}

auto BackendPresentationTargetRegistry::BeginRetirement(BackendPresentationTargetHandle handle)
    -> Result<BackendPresentationTargetRetirementKey> {
    auto slotResult = ResolveSlot(handle, "Begin presentation target retirement");
    if (slotResult.IsErr()) {
        return Result<BackendPresentationTargetRetirementKey>::Err(
            std::move(slotResult).TakeError());
    }
    BackendPresentationTargetRegistryRecord& record = *slotResult.Unwrap().get().record;
    if (record.state != BackendPresentationTargetRegistryState::Live) {
        return Result<BackendPresentationTargetRetirementKey>::Err(RegistryError(
            ErrorCode::InvalidState,
            "Begin presentation target retirement: presentation target is not Live; state=" +
                std::string(StateName(record.state))));
    }
    if (record.pacingRole == BackendPresentationTargetPacingRole::PrimaryFramePacer &&
        followerCount_ != 0) {
        return Result<BackendPresentationTargetRetirementKey>::Err(
            RegistryError(ErrorCode::InvalidState,
                          "Primary presentation target must retire after every follower target"));
    }
    if (nextRetirementSerial_ == 0) {
        return Result<BackendPresentationTargetRetirementKey>::Err(RegistryError(
            ErrorCode::PoolExhausted, "Presentation target retirement serial space is exhausted"));
    }

    const std::uint64_t serial = nextRetirementSerial_;
    if (nextRetirementSerial_ == std::numeric_limits<std::uint64_t>::max()) {
        nextRetirementSerial_ = 0;
    } else {
        ++nextRetirementSerial_;
    }
    record.state = BackendPresentationTargetRegistryState::Retiring;
    record.retirementSerial = serial;
    return Result<BackendPresentationTargetRetirementKey>::Ok({
        .serial = serial,
        .index = handle.index,
        .generation = handle.generation,
    });
}

auto BackendPresentationTargetRegistry::ResolveRetiring(BackendPresentationTargetRetirementKey key,
                                                        const char* operation) const
    -> Result<std::reference_wrapper<const BackendPresentationTargetRegistryRecord>> {
    if (!key.IsValid()) {
        return Result<std::reference_wrapper<const BackendPresentationTargetRegistryRecord>>::Err(
            RegistryError(ErrorCode::InvalidData,
                          OperationName(operation) + ": invalid retirement key"));
    }
    const BackendPresentationTargetHandle handle{.index = key.index, .generation = key.generation};
    auto recordResult = Resolve(handle, operation);
    if (recordResult.IsErr()) {
        return recordResult;
    }
    const BackendPresentationTargetRegistryRecord& record = recordResult.Unwrap().get();
    if (record.state != BackendPresentationTargetRegistryState::Retiring ||
        record.retirementSerial != key.serial) {
        return Result<std::reference_wrapper<const BackendPresentationTargetRegistryRecord>>::Err(
            RegistryError(ErrorCode::InvalidData,
                          OperationName(operation) + ": stale or mismatched retirement key"));
    }
    return recordResult;
}

auto BackendPresentationTargetRegistry::CompleteRetirement(
    BackendPresentationTargetRetirementKey key) -> Result<void> {
    auto recordResult = ResolveRetiring(key, "Complete presentation target retirement");
    if (recordResult.IsErr()) {
        return Result<void>::Err(std::move(recordResult).TakeError());
    }
    return EraseRecordAndRecycle(key.index, "Complete presentation target retirement");
}

auto BackendPresentationTargetRegistry::ValidateEmpty(const char* operation) const -> Result<void> {
    if (targetCount_ == 0 && windowSlots_.empty() && !primarySlot_.has_value()) {
        return Result<void>::Ok();
    }
    return Result<void>::Err(RegistryError(
        ErrorCode::InvalidState,
        OperationName(operation) + ": presentation target registry is not empty; " + "targets=" +
            std::to_string(targetCount_) + ", followers=" + std::to_string(followerCount_)));
}

auto BackendPresentationTargetRegistry::LiveTargetCount() const noexcept -> std::uint32_t {
    std::uint32_t liveCount = 0;
    for (const Slot& slot : slots_) {
        if (slot.record.has_value() &&
            slot.record->state == BackendPresentationTargetRegistryState::Live) {
            ++liveCount;
        }
    }
    return liveCount;
}

auto BackendPresentationTargetRegistry::HasLivePrimary() const noexcept -> bool {
    if (!primarySlot_.has_value() || *primarySlot_ >= slots_.size()) {
        return false;
    }
    const Slot& slot = slots_[*primarySlot_];
    return slot.record.has_value() &&
           slot.record->pacingRole == BackendPresentationTargetPacingRole::PrimaryFramePacer &&
           slot.record->state == BackendPresentationTargetRegistryState::Live;
}

auto BackendPresentationTargetRegistry::ResolveSlot(BackendPresentationTargetHandle handle,
                                                    const char* operation)
    -> Result<std::reference_wrapper<Slot>> {
    if (!handle.IsValid()) {
        return Result<std::reference_wrapper<Slot>>::Err(
            RegistryError(ErrorCode::InvalidData,
                          OperationName(operation) + ": invalid presentation target handle"));
    }
    if (handle.index >= slots_.size()) {
        return Result<std::reference_wrapper<Slot>>::Err(RegistryError(
            ErrorCode::InvalidData,
            OperationName(operation) + ": stale or destroyed presentation target handle"));
    }
    Slot& slot = slots_[handle.index];
    if (slot.permanentlyRetired || slot.generation != handle.generation ||
        !slot.record.has_value()) {
        return Result<std::reference_wrapper<Slot>>::Err(RegistryError(
            ErrorCode::InvalidData,
            OperationName(operation) + ": stale or destroyed presentation target handle"));
    }
    return Result<std::reference_wrapper<Slot>>::Ok(std::ref(slot));
}

auto BackendPresentationTargetRegistry::ResolveSlot(BackendPresentationTargetHandle handle,
                                                    const char* operation) const
    -> Result<std::reference_wrapper<const Slot>> {
    if (!handle.IsValid()) {
        return Result<std::reference_wrapper<const Slot>>::Err(
            RegistryError(ErrorCode::InvalidData,
                          OperationName(operation) + ": invalid presentation target handle"));
    }
    if (handle.index >= slots_.size()) {
        return Result<std::reference_wrapper<const Slot>>::Err(RegistryError(
            ErrorCode::InvalidData,
            OperationName(operation) + ": stale or destroyed presentation target handle"));
    }
    const Slot& slot = slots_[handle.index];
    if (slot.permanentlyRetired || slot.generation != handle.generation ||
        !slot.record.has_value()) {
        return Result<std::reference_wrapper<const Slot>>::Err(RegistryError(
            ErrorCode::InvalidData,
            OperationName(operation) + ": stale or destroyed presentation target handle"));
    }
    return Result<std::reference_wrapper<const Slot>>::Ok(std::cref(slot));
}

auto BackendPresentationTargetRegistry::EraseRecordAndRecycle(std::uint32_t index,
                                                              const char* operation)
    -> Result<void> {
    if (index >= slots_.size() || !slots_[index].record.has_value()) {
        return Result<void>::Err(RegistryError(
            ErrorCode::InvalidState,
            OperationName(operation) + ": presentation target slot invariant is broken"));
    }
    Slot& slot = slots_[index];
    const BackendPresentationTargetRegistryRecord& record = *slot.record;
    const auto windowIt = windowSlots_.find(record.windowId);
    if (windowIt == windowSlots_.end() || windowIt->second != index || targetCount_ == 0) {
        return Result<void>::Err(RegistryError(
            ErrorCode::InvalidState,
            OperationName(operation) + ": presentation target registry index invariant is broken"));
    }
    if (record.pacingRole == BackendPresentationTargetPacingRole::PrimaryFramePacer) {
        if (!primarySlot_.has_value() || *primarySlot_ != index) {
            return Result<void>::Err(RegistryError(
                ErrorCode::InvalidState,
                OperationName(operation) + ": primary presentation target invariant is broken"));
        }
    } else if (followerCount_ == 0) {
        return Result<void>::Err(RegistryError(
            ErrorCode::InvalidState,
            OperationName(operation) + ": follower presentation target count invariant is broken"));
    }

    windowSlots_.erase(windowIt);

    if (record.pacingRole == BackendPresentationTargetPacingRole::PrimaryFramePacer) {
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

auto BackendPresentationTargetRegistry::SetGenerationForTesting(
    BackendPresentationTargetHandle handle, std::uint32_t generation)
    -> Result<BackendPresentationTargetHandle> {
    if (generation == 0) {
        return Result<BackendPresentationTargetHandle>::Err(RegistryError(
            ErrorCode::InvalidData, "Presentation target test generation must be non-zero"));
    }
    auto slotResult = ResolveSlot(handle, "Set presentation target generation for testing");
    if (slotResult.IsErr()) {
        return Result<BackendPresentationTargetHandle>::Err(std::move(slotResult).TakeError());
    }
    Slot& slot = slotResult.Unwrap().get();
    if (slot.record->state != BackendPresentationTargetRegistryState::Creating) {
        return Result<BackendPresentationTargetHandle>::Err(
            RegistryError(ErrorCode::InvalidState,
                          "Presentation target test generation may change only while Creating"));
    }

    slot.generation = generation;
    slot.record->handle.generation = generation;
    return Result<BackendPresentationTargetHandle>::Ok(slot.record->handle);
}

} // namespace duct::rhi::detail
