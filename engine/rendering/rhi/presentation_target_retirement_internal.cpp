#include "presentation_target_retirement_internal.h"

#include <algorithm>
#include <limits>
#include <new>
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

} // namespace

auto BackendPresentationResourceRetirementTracker::Create(std::uint32_t maxOutstandingRetirements)
    -> Result<BackendPresentationResourceRetirementTracker> {
    if (maxOutstandingRetirements == 0) {
        return Result<BackendPresentationResourceRetirementTracker>::Err(RetirementError(
            ErrorCode::InvalidData, "Presentation resource retirement capacity must be non-zero"));
    }
    BackendPresentationResourceRetirementTracker tracker(maxOutstandingRetirements);
    try {
        tracker.entries_.reserve(maxOutstandingRetirements);
    } catch (const std::bad_alloc&) {
        return Result<BackendPresentationResourceRetirementTracker>::Err(
            RetirementError(ErrorCode::PoolExhausted,
                            "Presentation resource retirement storage allocation failed"));
    }
    return Result<BackendPresentationResourceRetirementTracker>::Ok(std::move(tracker));
}

auto BackendPresentationResourceRetirementTracker::Reserve(
    BackendPresentationResourceRetirementRequest request)
    -> Result<BackendPresentationRetirementId> {
    if (!IsKnownWsiMode(request.wsiMode)) {
        return Result<BackendPresentationRetirementId>::Err(RetirementError(
            ErrorCode::InvalidData, "Presentation target retirement received an unknown WSI mode"));
    }
    switch (request.wsiMode) {
    case BackendPresentationWsiRetirementMode::AlreadyComplete:
    case BackendPresentationWsiRetirementMode::SharedPresentQueueDrain:
        if (request.wsiCompletionIdentity != 0) {
            return Result<BackendPresentationRetirementId>::Err(RetirementError(
                ErrorCode::InvalidData,
                "Only pollable presentation retirement may carry a WSI completion identity"));
        }
        break;
    case BackendPresentationWsiRetirementMode::PollableCompletion:
        if (request.wsiCompletionIdentity == 0) {
            return Result<BackendPresentationRetirementId>::Err(RetirementError(
                ErrorCode::InvalidData,
                "Pollable presentation retirement requires a WSI completion identity"));
        }
        break;
    }

    if (entries_.size() >= maxOutstandingRetirements_ || nextRetirementId_ == 0) {
        return Result<BackendPresentationRetirementId>::Err(RetirementError(
            ErrorCode::PoolExhausted, "Presentation resource retirement budget is exhausted"));
    }

    const BackendPresentationRetirementId id{nextRetirementId_};
    nextRetirementId_ =
        nextRetirementId_ == std::numeric_limits<std::uint64_t>::max() ? 0 : nextRetirementId_ + 1;
    Entry entry{
        .id = id,
        .request = request,
        .gpuComplete = !request.lastGpuProgress.IsValid() ||
                       (observedCompletedGpuProgress_.IsValid() &&
                        request.lastGpuProgress <= observedCompletedGpuProgress_),
        .wsiComplete = request.wsiMode == BackendPresentationWsiRetirementMode::AlreadyComplete,
    };
    entries_.push_back(std::move(entry));
    return Result<BackendPresentationRetirementId>::Ok(id);
}

auto BackendPresentationResourceRetirementTracker::CommitReservation(
    BackendPresentationRetirementId id) -> Result<void> {
    Entry* entry = FindEntry(id);
    if (entry == nullptr) {
        return Result<void>::Err(RetirementError(
            ErrorCode::InvalidData, "Presentation retirement commit references a stale id"));
    }
    if (entry->state != EntryState::Reserved) {
        return Result<void>::Err(RetirementError(
            ErrorCode::InvalidState, "Presentation retirement reservation is already committed"));
    }
    entry->state = EntryState::WaitingForCompletion;
    RefreshEntryState(*entry);
    return Result<void>::Ok();
}

auto BackendPresentationResourceRetirementTracker::CancelReservation(
    BackendPresentationRetirementId id) -> Result<void> {
    const auto found = std::find_if(entries_.begin(), entries_.end(),
                                    [id](const Entry& entry) { return entry.id == id; });
    if (found == entries_.end()) {
        return Result<void>::Err(RetirementError(
            ErrorCode::InvalidData, "Presentation retirement cancel references a stale id"));
    }
    if (found->state != EntryState::Reserved) {
        return Result<void>::Err(RetirementError(
            ErrorCode::InvalidState, "Committed presentation retirement cannot be cancelled"));
    }
    entries_.erase(found);
    return Result<void>::Ok();
}

auto BackendPresentationResourceRetirementTracker::Service(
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
        if (entry.state == EntryState::Reserved) {
            continue;
        }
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
        if (!completion.id.IsValid() || completion.completionIdentity == 0) {
            return Result<BackendPresentationRetirementServiceResult>::Err(RetirementError(
                ErrorCode::InvalidData, "Pollable presentation completion evidence is invalid"));
        }
        for (std::size_t prior = 0; prior < index; ++prior) {
            if (evidence.completedPollablePresentations[prior].id == completion.id) {
                return Result<BackendPresentationRetirementServiceResult>::Err(RetirementError(
                    ErrorCode::InvalidData,
                    "Pollable presentation completion evidence contains a duplicate key"));
            }
        }
        const Entry* entry = FindEntry(completion.id);
        if (entry == nullptr) {
            return Result<BackendPresentationRetirementServiceResult>::Err(RetirementError(
                ErrorCode::InvalidData,
                "Pollable presentation completion references a stale retirement key"));
        }
        if (entry->state == EntryState::Reserved) {
            return Result<BackendPresentationRetirementServiceResult>::Err(RetirementError(
                ErrorCode::InvalidState,
                "Pollable presentation completion references an uncommitted reservation"));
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
        if (entry.state == EntryState::Reserved) {
            continue;
        }
        if (!entry.gpuComplete && observedCompletedGpuProgress_.IsValid() &&
            entry.request.lastGpuProgress <= observedCompletedGpuProgress_) {
            entry.gpuComplete = true;
        }
    }
    for (const auto& completion : evidence.completedPollablePresentations) {
        Entry* entry = FindEntry(completion.id);
        entry->wsiComplete = true;
    }
    if (evidence.sharedPresentQueueDrainCompleted) {
        for (Entry& entry : entries_) {
            if (entry.state == EntryState::Reserved) {
                continue;
            }
            if (entry.request.wsiMode ==
                BackendPresentationWsiRetirementMode::SharedPresentQueueDrain) {
                entry.wsiComplete = true;
            }
        }
    }

    BackendPresentationRetirementServiceResult result;
    result.outstandingRetirementCount = static_cast<std::uint32_t>(entries_.size());
    result.readyForDestruction.reserve(entries_.size());
    for (Entry& entry : entries_) {
        if (entry.state == EntryState::Reserved) {
            continue;
        }
        RefreshEntryState(entry);
        if (entry.state == EntryState::ReadyForDestruction) {
            result.readyForDestruction.push_back(entry.id);
        }
        if (entry.request.wsiMode ==
                BackendPresentationWsiRetirementMode::SharedPresentQueueDrain &&
            !entry.wsiComplete) {
            result.presentQueueDrainRequired = true;
        }
    }
    return Result<BackendPresentationRetirementServiceResult>::Ok(std::move(result));
}

auto BackendPresentationResourceRetirementTracker::AcknowledgeDestruction(
    BackendPresentationRetirementId id) -> Result<void> {
    if (!id.IsValid()) {
        return Result<void>::Err(RetirementError(
            ErrorCode::InvalidData, "Presentation resource destruction requires a valid id"));
    }
    const auto found = std::find_if(entries_.begin(), entries_.end(),
                                    [id](const Entry& entry) { return entry.id == id; });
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

auto BackendPresentationResourceRetirementTracker::ValidateEmpty(const char* operation) const
    -> Result<void> {
    if (entries_.empty()) {
        return Result<void>::Ok();
    }
    return Result<void>::Err(RetirementError(
        ErrorCode::InvalidState,
        OperationName(operation) + ": presentation resource retirement queue is not empty; count=" +
            std::to_string(entries_.size())));
}

auto BackendPresentationResourceRetirementTracker::OutstandingRetirementCount() const noexcept
    -> std::uint32_t {
    return static_cast<std::uint32_t>(entries_.size());
}

auto BackendPresentationResourceRetirementTracker::FindEntry(
    BackendPresentationRetirementId id) noexcept -> Entry* {
    const auto found = std::find_if(entries_.begin(), entries_.end(),
                                    [id](const Entry& entry) { return entry.id == id; });
    return found != entries_.end() ? &*found : nullptr;
}

auto BackendPresentationResourceRetirementTracker::FindEntry(
    BackendPresentationRetirementId id) const noexcept -> const Entry* {
    const auto found = std::find_if(entries_.begin(), entries_.end(),
                                    [id](const Entry& entry) { return entry.id == id; });
    return found != entries_.end() ? &*found : nullptr;
}

void BackendPresentationResourceRetirementTracker::RefreshEntryState(Entry& entry) noexcept {
    if (entry.state == EntryState::Reserved) {
        return;
    }
    entry.state = entry.gpuComplete && entry.wsiComplete ? EntryState::ReadyForDestruction
                                                         : EntryState::WaitingForCompletion;
}

} // namespace duct::rhi::detail
