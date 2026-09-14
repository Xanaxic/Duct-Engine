#include "presentation_target_retirement_internal.h"

#include <algorithm>
#include <limits>
#include <new>
#include <utility>

namespace duct::rhi::detail {

namespace {

[[nodiscard]] auto OperationName(const char* operation) -> std::string {
    return operation != nullptr ? operation : "presentation target retirement";
}

[[nodiscard]] constexpr auto IsKnownWsiMode(WsiRetirementMode mode) noexcept -> bool {
    switch (mode) {
    case WsiRetirementMode::AlreadyComplete:
    case WsiRetirementMode::PollableCompletion:
    case WsiRetirementMode::SharedPresentQueueDrain:
        return true;
    }
    return false;
}

[[nodiscard]] constexpr auto IsKnownServiceMode(PresentationRetirementMode mode) noexcept -> bool {
    switch (mode) {
    case PresentationRetirementMode::PollOnly:
    case PresentationRetirementMode::AllowPresentQueueDrain:
        return true;
    }
    return false;
}

} // namespace

auto PresentationRetirementTracker::Create(std::uint32_t maxOutstandingRetirements)
    -> Result<PresentationRetirementTracker> {
    if (maxOutstandingRetirements == 0) {
        return Result<PresentationRetirementTracker>::Err(Error(
            ErrorCode::InvalidData, "Presentation resource retirement capacity must be non-zero",
            ErrorSubsystem::Rendering));
    }
    PresentationRetirementTracker tracker(maxOutstandingRetirements);
    try {
        tracker.entries_.reserve(maxOutstandingRetirements);
    } catch (const std::bad_alloc&) {
        return Result<PresentationRetirementTracker>::Err(Error(
            ErrorCode::PoolExhausted, "Presentation resource retirement storage allocation failed",
            ErrorSubsystem::Rendering));
    }
    return Result<PresentationRetirementTracker>::Ok(std::move(tracker));
}

auto PresentationRetirementTracker::Reserve(PresentationRetirementRequest request)
    -> Result<PresentationRetirementId> {
    if (!IsKnownWsiMode(request.wsiMode)) {
        return Result<PresentationRetirementId>::Err(Error(
            ErrorCode::InvalidData, "Presentation target retirement received an unknown WSI mode",
            ErrorSubsystem::Rendering));
    }
    switch (request.wsiMode) {
    case WsiRetirementMode::AlreadyComplete:
    case WsiRetirementMode::SharedPresentQueueDrain:
        if (request.wsiCompletionIdentity != 0) {
            return Result<PresentationRetirementId>::Err(
                Error(ErrorCode::InvalidData,
                      "Only pollable presentation retirement may carry a WSI completion identity",
                      ErrorSubsystem::Rendering));
        }
        break;
    case WsiRetirementMode::PollableCompletion:
        if (request.wsiCompletionIdentity == 0) {
            return Result<PresentationRetirementId>::Err(
                Error(ErrorCode::InvalidData,
                      "Pollable presentation retirement requires a WSI completion identity",
                      ErrorSubsystem::Rendering));
        }
        break;
    }

    if (entries_.size() >= maxOutstandingRetirements_ || nextRetirementId_ == 0) {
        return Result<PresentationRetirementId>::Err(
            Error(ErrorCode::PoolExhausted, "Presentation resource retirement budget is exhausted",
                  ErrorSubsystem::Rendering));
    }

    const PresentationRetirementId id{nextRetirementId_};
    nextRetirementId_ =
        nextRetirementId_ == std::numeric_limits<std::uint64_t>::max() ? 0 : nextRetirementId_ + 1;
    Entry entry{
        .id = id,
        .request = request,
        .gpuComplete = !request.lastGpuProgress.IsValid() ||
                       (observedCompletedGpuProgress_.IsValid() &&
                        request.lastGpuProgress <= observedCompletedGpuProgress_),
        .wsiComplete = request.wsiMode == WsiRetirementMode::AlreadyComplete,
    };
    entries_.push_back(std::move(entry));
    return Result<PresentationRetirementId>::Ok(id);
}

auto PresentationRetirementTracker::CommitReservation(PresentationRetirementId id) -> Result<void> {
    Entry* entry = FindEntry(id);
    if (entry == nullptr) {
        return Result<void>::Err(Error(ErrorCode::InvalidData,
                                       "Presentation retirement commit references a stale id",
                                       ErrorSubsystem::Rendering));
    }
    if (entry->state != EntryState::Reserved) {
        return Result<void>::Err(Error(ErrorCode::InvalidState,
                                       "Presentation retirement reservation is already committed",
                                       ErrorSubsystem::Rendering));
    }
    entry->state = EntryState::WaitingForCompletion;
    RefreshEntryState(*entry);
    return Result<void>::Ok();
}

auto PresentationRetirementTracker::CancelReservation(PresentationRetirementId id) -> Result<void> {
    const auto found = std::find_if(entries_.begin(), entries_.end(),
                                    [id](const Entry& entry) { return entry.id == id; });
    if (found == entries_.end()) {
        return Result<void>::Err(Error(ErrorCode::InvalidData,
                                       "Presentation retirement cancel references a stale id",
                                       ErrorSubsystem::Rendering));
    }
    if (found->state != EntryState::Reserved) {
        return Result<void>::Err(Error(ErrorCode::InvalidState,
                                       "Committed presentation retirement cannot be cancelled",
                                       ErrorSubsystem::Rendering));
    }
    entries_.erase(found);
    return Result<void>::Ok();
}

auto PresentationRetirementTracker::Service(PresentationRetirementMode mode,
                                            PresentationRetirementEvidence evidence)
    -> Result<PresentationRetirementStatus> {
    if (!IsKnownServiceMode(mode)) {
        return Result<PresentationRetirementStatus>::Err(
            Error(ErrorCode::InvalidData,
                  "Presentation target retirement received an unknown service mode",
                  ErrorSubsystem::Rendering));
    }
    if (evidence.completedGpuProgress.IsValid() && observedCompletedGpuProgress_.IsValid() &&
        evidence.completedGpuProgress < observedCompletedGpuProgress_) {
        return Result<PresentationRetirementStatus>::Err(
            Error(ErrorCode::InvalidData,
                  "Presentation target retirement GPU progress evidence regressed",
                  ErrorSubsystem::Rendering));
    }
    if (evidence.sharedPresentQueueDrainCompleted &&
        mode != PresentationRetirementMode::AllowPresentQueueDrain) {
        return Result<PresentationRetirementStatus>::Err(
            Error(ErrorCode::InvalidData,
                  "PollOnly retirement service cannot accept shared present-queue drain evidence",
                  ErrorSubsystem::Rendering));
    }

    bool hasPendingSharedDrain = false;
    for (const Entry& entry : entries_) {
        if (entry.state == EntryState::Reserved) {
            continue;
        }
        if (entry.request.wsiMode == WsiRetirementMode::SharedPresentQueueDrain &&
            !entry.wsiComplete) {
            hasPendingSharedDrain = true;
            break;
        }
    }
    if (evidence.sharedPresentQueueDrainCompleted && !hasPendingSharedDrain) {
        return Result<PresentationRetirementStatus>::Err(
            Error(ErrorCode::InvalidState,
                  "Shared present-queue drain evidence has no pending retirement to satisfy",
                  ErrorSubsystem::Rendering));
    }

    // Validate every poll result before applying any evidence. A malformed later result must not
    // partially advance earlier tickets or the device GPU frontier.
    for (std::size_t index = 0; index < evidence.completedPollablePresentations.size(); ++index) {
        const auto& completion = evidence.completedPollablePresentations[index];
        if (!completion.id.IsValid() || completion.completionIdentity == 0) {
            return Result<PresentationRetirementStatus>::Err(Error(
                ErrorCode::InvalidData, "Pollable presentation completion evidence is invalid",
                ErrorSubsystem::Rendering));
        }
        for (std::size_t prior = 0; prior < index; ++prior) {
            if (evidence.completedPollablePresentations[prior].id == completion.id) {
                return Result<PresentationRetirementStatus>::Err(
                    Error(ErrorCode::InvalidData,
                          "Pollable presentation completion evidence contains a duplicate key",
                          ErrorSubsystem::Rendering));
            }
        }
        const Entry* entry = FindEntry(completion.id);
        if (entry == nullptr) {
            return Result<PresentationRetirementStatus>::Err(
                Error(ErrorCode::InvalidData,
                      "Pollable presentation completion references a stale retirement key",
                      ErrorSubsystem::Rendering));
        }
        if (entry->state == EntryState::Reserved) {
            return Result<PresentationRetirementStatus>::Err(
                Error(ErrorCode::InvalidState,
                      "Pollable presentation completion references an uncommitted reservation",
                      ErrorSubsystem::Rendering));
        }
        if (entry->request.wsiMode != WsiRetirementMode::PollableCompletion) {
            return Result<PresentationRetirementStatus>::Err(
                Error(ErrorCode::InvalidData,
                      "Pollable presentation completion references a non-pollable retirement",
                      ErrorSubsystem::Rendering));
        }
        if (entry->request.wsiCompletionIdentity != completion.completionIdentity) {
            return Result<PresentationRetirementStatus>::Err(
                Error(ErrorCode::InvalidData,
                      "Pollable presentation completion identity does not match the retirement",
                      ErrorSubsystem::Rendering));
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
            if (entry.request.wsiMode == WsiRetirementMode::SharedPresentQueueDrain) {
                entry.wsiComplete = true;
            }
        }
    }

    PresentationRetirementStatus result;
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
        if (entry.request.wsiMode == WsiRetirementMode::SharedPresentQueueDrain &&
            !entry.wsiComplete) {
            result.presentQueueDrainRequired = true;
        }
    }
    return Result<PresentationRetirementStatus>::Ok(std::move(result));
}

auto PresentationRetirementTracker::AcknowledgeDestruction(PresentationRetirementId id)
    -> Result<void> {
    if (!id.IsValid()) {
        return Result<void>::Err(Error(ErrorCode::InvalidData,
                                       "Presentation resource destruction requires a valid id",
                                       ErrorSubsystem::Rendering));
    }
    const auto found = std::find_if(entries_.begin(), entries_.end(),
                                    [id](const Entry& entry) { return entry.id == id; });
    if (found == entries_.end()) {
        return Result<void>::Err(
            Error(ErrorCode::InvalidData,
                  "Presentation target destruction references a stale retirement key",
                  ErrorSubsystem::Rendering));
    }
    if (found->state != EntryState::ReadyForDestruction || !found->gpuComplete ||
        !found->wsiComplete) {
        return Result<void>::Err(
            Error(ErrorCode::InvalidState,
                  "Presentation target cannot be destroyed before GPU and WSI completion",
                  ErrorSubsystem::Rendering));
    }
    entries_.erase(found);
    return Result<void>::Ok();
}

auto PresentationRetirementTracker::ValidateEmpty(const char* operation) const -> Result<void> {
    if (entries_.empty()) {
        return Result<void>::Ok();
    }
    return Result<void>::Err(Error(
        ErrorCode::InvalidState,
        OperationName(operation) + ": presentation resource retirement queue is not empty; count=" +
            std::to_string(entries_.size()),
        ErrorSubsystem::Rendering));
}

auto PresentationRetirementTracker::OutstandingRetirementCount() const noexcept -> std::uint32_t {
    return static_cast<std::uint32_t>(entries_.size());
}

auto PresentationRetirementTracker::FindEntry(PresentationRetirementId id) noexcept -> Entry* {
    const auto found = std::find_if(entries_.begin(), entries_.end(),
                                    [id](const Entry& entry) { return entry.id == id; });
    return found != entries_.end() ? &*found : nullptr;
}

auto PresentationRetirementTracker::FindEntry(PresentationRetirementId id) const noexcept
    -> const Entry* {
    const auto found = std::find_if(entries_.begin(), entries_.end(),
                                    [id](const Entry& entry) { return entry.id == id; });
    return found != entries_.end() ? &*found : nullptr;
}

void PresentationRetirementTracker::RefreshEntryState(Entry& entry) noexcept {
    if (entry.state == EntryState::Reserved) {
        return;
    }
    entry.state = entry.gpuComplete && entry.wsiComplete ? EntryState::ReadyForDestruction
                                                         : EntryState::WaitingForCompletion;
}

} // namespace duct::rhi::detail
