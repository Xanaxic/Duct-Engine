#include "presentation_target_retirement_internal.h"

#include <algorithm>
#include <utility>

namespace duct::rhi::detail {

namespace {

[[nodiscard]] auto RetirementError(ErrorCode code, std::string message) -> Error {
    return Error(code, std::move(message), ErrorSubsystem::Rendering);
}

[[nodiscard]] auto OperationName(const char* operation) -> std::string {
    return operation != nullptr ? operation : "presentation target retirement";
}

[[nodiscard]] constexpr auto IsKnownWsiMode(BackendPresentationWsiRetirementMode mode) noexcept
    -> bool {
    switch (mode) {
    case BackendPresentationWsiRetirementMode::AlreadyComplete:
    case BackendPresentationWsiRetirementMode::PollableCompletion:
    case BackendPresentationWsiRetirementMode::SharedPresentQueueDrain:
        return true;
    }
    return false;
}

[[nodiscard]] constexpr auto
IsKnownServiceMode(BackendPresentationRetirementServiceMode mode) noexcept -> bool {
    switch (mode) {
    case BackendPresentationRetirementServiceMode::PollOnly:
    case BackendPresentationRetirementServiceMode::AllowPresentQueueDrain:
        return true;
    }
    return false;
}

[[nodiscard]] constexpr auto SameRegistrySlot(BackendPresentationTargetRetirementKey left,
                                              BackendPresentationTargetRetirementKey right) noexcept
    -> bool {
    return left.index == right.index;
}

} // namespace

auto BackendPresentationTargetRetirementTracker::Create(std::uint32_t maxOutstandingTickets)
    -> Result<BackendPresentationTargetRetirementTracker> {
    if (maxOutstandingTickets == 0) {
        return Result<BackendPresentationTargetRetirementTracker>::Err(RetirementError(
            ErrorCode::InvalidData, "Presentation target retirement capacity must be non-zero"));
    }
    return Result<BackendPresentationTargetRetirementTracker>::Ok(
        BackendPresentationTargetRetirementTracker(maxOutstandingTickets));
}

auto BackendPresentationTargetRetirementTracker::Enqueue(
    BackendPresentationTargetRetirementRequest request) -> Result<void> {
    if (!request.key.IsValid()) {
        return Result<void>::Err(RetirementError(
            ErrorCode::InvalidData, "Presentation target retirement requires a valid key"));
    }
    if (!IsKnownWsiMode(request.wsiMode)) {
        return Result<void>::Err(RetirementError(
            ErrorCode::InvalidData, "Presentation target retirement received an unknown WSI mode"));
    }
    switch (request.wsiMode) {
    case BackendPresentationWsiRetirementMode::AlreadyComplete:
    case BackendPresentationWsiRetirementMode::SharedPresentQueueDrain:
        if (request.wsiCompletionIdentity != 0) {
            return Result<void>::Err(RetirementError(
                ErrorCode::InvalidData,
                "Only pollable presentation retirement may carry a WSI completion identity"));
        }
        break;
    case BackendPresentationWsiRetirementMode::PollableCompletion:
        if (request.wsiCompletionIdentity == 0) {
            return Result<void>::Err(RetirementError(
                ErrorCode::InvalidData,
                "Pollable presentation retirement requires a WSI completion identity"));
        }
        break;
    }

    for (const Entry& entry : entries_) {
        if (entry.request.key == request.key) {
            return Result<void>::Err(RetirementError(
                ErrorCode::AlreadyExists, "Presentation target retirement key is already queued"));
        }
        if (SameRegistrySlot(entry.request.key, request.key)) {
            return Result<void>::Err(RetirementError(
                ErrorCode::InvalidState,
                "Presentation target registry slot already has another retirement queued"));
        }
    }
    if (entries_.size() >= maxOutstandingTickets_) {
        return Result<void>::Err(RetirementError(
            ErrorCode::PoolExhausted, "Presentation target retirement queue budget is exhausted"));
    }

    Entry entry{
        .request = request,
        .gpuComplete = !request.lastGpuProgress.IsValid() ||
                       (observedCompletedGpuProgress_.IsValid() &&
                        request.lastGpuProgress <= observedCompletedGpuProgress_),
        .wsiComplete = request.wsiMode == BackendPresentationWsiRetirementMode::AlreadyComplete,
    };
    RefreshEntryState(entry);
    entries_.push_back(std::move(entry));
    return Result<void>::Ok();
}

auto BackendPresentationTargetRetirementTracker::Service(
    BackendPresentationRetirementServiceMode mode,
    BackendPresentationRetirementServiceEvidence evidence)
    -> Result<BackendPresentationRetirementServiceResult> {
    if (!IsKnownServiceMode(mode)) {
        return Result<BackendPresentationRetirementServiceResult>::Err(
            RetirementError(ErrorCode::InvalidData,
                            "Presentation target retirement received an unknown service mode"));
    }
    if (evidence.completedGpuProgress.IsValid() && observedCompletedGpuProgress_.IsValid() &&
        evidence.completedGpuProgress < observedCompletedGpuProgress_) {
        return Result<BackendPresentationRetirementServiceResult>::Err(
            RetirementError(ErrorCode::InvalidData,
                            "Presentation target retirement GPU progress evidence regressed"));
    }
    if (evidence.sharedPresentQueueDrainCompleted &&
        mode != BackendPresentationRetirementServiceMode::AllowPresentQueueDrain) {
        return Result<BackendPresentationRetirementServiceResult>::Err(RetirementError(
            ErrorCode::InvalidData,
            "PollOnly retirement service cannot accept shared present-queue drain evidence"));
    }

    bool hasPendingSharedDrain = false;
    for (const Entry& entry : entries_) {
        if (entry.request.wsiMode ==
                BackendPresentationWsiRetirementMode::SharedPresentQueueDrain &&
            !entry.wsiComplete) {
            hasPendingSharedDrain = true;
            break;
        }
    }
    if (evidence.sharedPresentQueueDrainCompleted && !hasPendingSharedDrain) {
        return Result<BackendPresentationRetirementServiceResult>::Err(RetirementError(
            ErrorCode::InvalidState,
            "Shared present-queue drain evidence has no pending retirement to satisfy"));
    }

    // Validate every poll result before applying any evidence. A malformed later result must not
    // partially advance earlier tickets or the device GPU frontier.
    for (std::size_t index = 0; index < evidence.completedPollablePresentations.size(); ++index) {
        const auto& completion = evidence.completedPollablePresentations[index];
        if (!completion.key.IsValid() || completion.completionIdentity == 0) {
            return Result<BackendPresentationRetirementServiceResult>::Err(RetirementError(
                ErrorCode::InvalidData, "Pollable presentation completion evidence is invalid"));
        }
        for (std::size_t prior = 0; prior < index; ++prior) {
            if (evidence.completedPollablePresentations[prior].key == completion.key) {
                return Result<BackendPresentationRetirementServiceResult>::Err(RetirementError(
                    ErrorCode::InvalidData,
                    "Pollable presentation completion evidence contains a duplicate key"));
            }
        }
        const Entry* entry = FindEntry(completion.key);
        if (entry == nullptr) {
            return Result<BackendPresentationRetirementServiceResult>::Err(RetirementError(
                ErrorCode::InvalidData,
                "Pollable presentation completion references a stale retirement key"));
        }
        if (entry->request.wsiMode != BackendPresentationWsiRetirementMode::PollableCompletion) {
            return Result<BackendPresentationRetirementServiceResult>::Err(RetirementError(
                ErrorCode::InvalidData,
                "Pollable presentation completion references a non-pollable retirement"));
        }
        if (entry->request.wsiCompletionIdentity != completion.completionIdentity) {
            return Result<BackendPresentationRetirementServiceResult>::Err(RetirementError(
                ErrorCode::InvalidData,
                "Pollable presentation completion identity does not match the retirement"));
        }
    }

    if (evidence.completedGpuProgress.IsValid()) {
        observedCompletedGpuProgress_ = evidence.completedGpuProgress;
    }
    for (Entry& entry : entries_) {
        if (!entry.gpuComplete && observedCompletedGpuProgress_.IsValid() &&
            entry.request.lastGpuProgress <= observedCompletedGpuProgress_) {
            entry.gpuComplete = true;
        }
    }
    for (const auto& completion : evidence.completedPollablePresentations) {
        Entry* entry = FindEntry(completion.key);
        entry->wsiComplete = true;
    }
    if (evidence.sharedPresentQueueDrainCompleted) {
        for (Entry& entry : entries_) {
            if (entry.request.wsiMode ==
                BackendPresentationWsiRetirementMode::SharedPresentQueueDrain) {
                entry.wsiComplete = true;
            }
        }
    }

    BackendPresentationRetirementServiceResult result;
    result.outstandingTicketCount = static_cast<std::uint32_t>(entries_.size());
    result.readyForDestruction.reserve(entries_.size());
    for (Entry& entry : entries_) {
        RefreshEntryState(entry);
        if (entry.state == EntryState::ReadyForDestruction) {
            result.readyForDestruction.push_back(entry.request.key);
        }
        if (entry.request.wsiMode ==
                BackendPresentationWsiRetirementMode::SharedPresentQueueDrain &&
            !entry.wsiComplete) {
            result.presentQueueDrainRequired = true;
        }
    }
    return Result<BackendPresentationRetirementServiceResult>::Ok(std::move(result));
}

auto BackendPresentationTargetRetirementTracker::AcknowledgeDestruction(
    BackendPresentationTargetRetirementKey key) -> Result<void> {
    if (!key.IsValid()) {
        return Result<void>::Err(RetirementError(
            ErrorCode::InvalidData, "Presentation target destruction requires a valid key"));
    }
    const auto found = std::find_if(entries_.begin(), entries_.end(),
                                    [key](const Entry& entry) { return entry.request.key == key; });
    if (found == entries_.end()) {
        return Result<void>::Err(
            RetirementError(ErrorCode::InvalidData,
                            "Presentation target destruction references a stale retirement key"));
    }
    if (found->state != EntryState::ReadyForDestruction || !found->gpuComplete ||
        !found->wsiComplete) {
        return Result<void>::Err(RetirementError(
            ErrorCode::InvalidState,
            "Presentation target cannot be destroyed before GPU and WSI completion"));
    }
    entries_.erase(found);
    return Result<void>::Ok();
}

auto BackendPresentationTargetRetirementTracker::ValidateEmpty(const char* operation) const
    -> Result<void> {
    if (entries_.empty()) {
        return Result<void>::Ok();
    }
    return Result<void>::Err(RetirementError(
        ErrorCode::InvalidState,
        OperationName(operation) + ": presentation target retirement queue is not empty; tickets=" +
            std::to_string(entries_.size())));
}

auto BackendPresentationTargetRetirementTracker::OutstandingTicketCount() const noexcept
    -> std::uint32_t {
    return static_cast<std::uint32_t>(entries_.size());
}

auto BackendPresentationTargetRetirementTracker::FindEntry(
    BackendPresentationTargetRetirementKey key) noexcept -> Entry* {
    const auto found = std::find_if(entries_.begin(), entries_.end(),
                                    [key](const Entry& entry) { return entry.request.key == key; });
    return found != entries_.end() ? &*found : nullptr;
}

auto BackendPresentationTargetRetirementTracker::FindEntry(
    BackendPresentationTargetRetirementKey key) const noexcept -> const Entry* {
    const auto found = std::find_if(entries_.begin(), entries_.end(),
                                    [key](const Entry& entry) { return entry.request.key == key; });
    return found != entries_.end() ? &*found : nullptr;
}

void BackendPresentationTargetRetirementTracker::RefreshEntryState(Entry& entry) noexcept {
    entry.state = entry.gpuComplete && entry.wsiComplete ? EntryState::ReadyForDestruction
                                                         : EntryState::WaitingForCompletion;
}

} // namespace duct::rhi::detail
