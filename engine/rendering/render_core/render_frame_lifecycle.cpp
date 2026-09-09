#include "render_frame_lifecycle.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <string>

namespace duct::render {

FrameToken::FrameToken(FrameLifecycle* lifecycle, FrameSerial serial,
                       FrameSlot slot, std::uint64_t generation) noexcept
    : lifecycle_(lifecycle), serial_(serial), slot_(slot), generation_(generation) {}

auto FrameToken::GetFrameSlot() const -> Result<FrameSlot> {
    if (lifecycle_ == nullptr) {
        return Result<FrameSlot>::Err(ErrorCode::InvalidState,
                                            "FrameToken: token is not associated with a lifecycle",
                                            duct::ErrorSubsystem::Rendering);
    }
    if (auto validation = lifecycle_->ValidateToken(*this); validation.IsErr()) {
        return Result<FrameSlot>::Err(std::move(validation).TakeError());
    }
    return Result<FrameSlot>::Ok(slot_);
}

auto FrameToken::GetFrameSerial() const -> Result<FrameSerial> {
    if (lifecycle_ == nullptr) {
        return Result<FrameSerial>::Err(
            ErrorCode::InvalidState, "FrameToken: token is not associated with a lifecycle",
            duct::ErrorSubsystem::Rendering);
    }
    if (auto validation = lifecycle_->ValidateToken(*this); validation.IsErr()) {
        return Result<FrameSerial>::Err(std::move(validation).TakeError());
    }
    return Result<FrameSerial>::Ok(serial_);
}

auto FrameToken::GetResourceIdentity(const OutputId& outputId) const
    -> Result<FrameResourceIdentity> {
    if (lifecycle_ == nullptr) {
        return Result<FrameResourceIdentity>::Err(
            ErrorCode::InvalidState, "FrameToken: token is not associated with a lifecycle",
            duct::ErrorSubsystem::Rendering);
    }
    if (!IsValid(outputId)) {
        return Result<FrameResourceIdentity>::Err(ErrorCode::InvalidData,
                                                        "FrameToken: outputId must be non-empty",
                                                        duct::ErrorSubsystem::Rendering);
    }
    if (auto validation = lifecycle_->ValidateToken(*this); validation.IsErr()) {
        return Result<FrameResourceIdentity>::Err(std::move(validation).TakeError());
    }
    return Result<FrameResourceIdentity>::Ok(
        FrameResourceIdentity{serial_, slot_, outputId});
}

auto LifecycleStateName(FrameLifecycleState state) noexcept -> const char* {
    switch (state) {
    case FrameLifecycleState::Idle:
        return "Idle";
    case FrameLifecycleState::FrameBeginning:
        return "FrameBeginning";
    case FrameLifecycleState::OutputsAcquired:
        return "OutputsAcquired";
    case FrameLifecycleState::GraphBuilding:
        return "GraphBuilding";
    case FrameLifecycleState::SubmissionPrepared:
        return "SubmissionPrepared";
    case FrameLifecycleState::Submitted:
        return "Submitted";
    case FrameLifecycleState::Presenting:
        return "Presenting";
    case FrameLifecycleState::Retiring:
        return "Retiring";
    case FrameLifecycleState::Aborting:
        return "Aborting";
    case FrameLifecycleState::DeviceLost:
        return "DeviceLost";
    case FrameLifecycleState::Destroyed:
        return "Destroyed";
    }
    return "Unknown";
}

auto FrameLifecycle::Create(const FrameLifecycleDesc& desc)
    -> Result<FrameLifecycle> {
    if (auto configResult = ValidateFramesInFlightConfig(desc.framesInFlight);
        configResult.IsErr()) {
        return Result<FrameLifecycle>::Err(std::move(configResult).TakeError());
    }
    if (desc.ownerThreadPolicy == OwnerThreadAccessPolicy::SingleOwnerThread &&
        desc.ownerToken.ownerId == 0) {
        return Result<FrameLifecycle>::Err(
            ErrorCode::InvalidData,
            "RenderFrameLifecycleDesc: SingleOwnerThread requires a nonzero owner token",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.backPressurePolicy == FrameBackPressurePolicy::WaitForRetirement &&
        desc.retirementWaiter == nullptr) {
        return Result<FrameLifecycle>::Err(
            ErrorCode::InvalidData,
            "RenderFrameLifecycleDesc: WaitForRetirement requires retirementWaiter",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<FrameLifecycle>::Ok(FrameLifecycle(desc));
}

FrameLifecycle::FrameLifecycle(FrameLifecycleDesc desc) : desc_(desc) {
    slotSerials_.resize(desc_.framesInFlight.maxFramesInFlight);
    slotStates_.resize(desc_.framesInFlight.maxFramesInFlight, FrameSlotState::Free);
}

auto FrameLifecycle::ValidateOwner(OwnerThreadToken token) const -> Result<void> {
    if (desc_.ownerThreadPolicy == OwnerThreadAccessPolicy::SingleOwnerThread &&
        token.ownerId != desc_.ownerToken.ownerId) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderFrameLifecycle: owner-thread violation, expected owner " +
                                     std::to_string(desc_.ownerToken.ownerId) + " got " +
                                     std::to_string(token.ownerId),
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto FrameLifecycle::BeginFrame(const FrameBeginDesc& desc) -> Result<FrameToken> {
    if (auto ownerResult = ValidateOwner(desc.ownerToken); ownerResult.IsErr()) {
        diagnostics_.Add(DiagnosticSeverity::Error, "render.owner_thread_violation",
                         std::string(ownerResult.GetError().Message()));
        return Result<FrameToken>::Err(std::move(ownerResult).TakeError());
    }
    if (state_ == FrameLifecycleState::DeviceLost) {
        return Result<FrameToken>::Err(ErrorCode::DeviceLost,
                                       "RenderFrameLifecycle: BeginFrame rejected in DeviceLost",
                                       duct::ErrorSubsystem::Rendering);
    }
    if (state_ != FrameLifecycleState::Idle) {
        auto err = FailTransition("BeginFrame");
        return Result<FrameToken>::Err(std::move(err).TakeError());
    }
    if (auto outputResult = ValidateOutputSet(desc.outputSet, nullptr);
        outputResult.IsErr()) {
        return Result<FrameToken>::Err(std::move(outputResult).TakeError());
    }
    const std::uint32_t slotIndex = nextFrameSlot_;
    activeSlot_ = FrameSlot{slotIndex};

    if (auto pressureResult = ResolveBackPressureBeforeFrame(activeSlot_); pressureResult.IsErr()) {
        return Result<FrameToken>::Err(std::move(pressureResult).TakeError());
    }

    if (!ActiveSlotAvailable(activeSlot_)) {
        return Result<FrameToken>::Err(ErrorCode::FrameAllocatorExhausted,
                                       "RenderFrameLifecycle: frame slot " +
                                           std::to_string(slotIndex) +
                                           " still waits for GPU fence retirement",
                                       duct::ErrorSubsystem::Rendering);
    }

    activeSerial_ = nextSerial_;
    ++nextSerial_.value;
    state_ = FrameLifecycleState::FrameBeginning;
    slotStates_[slotIndex] = FrameSlotState::ActiveUnsubmitted;
    slotSerials_[slotIndex] = activeSerial_;
    ++inFlightCount_;
    return Result<FrameToken>::Ok(FrameToken(this, activeSerial_, activeSlot_, tokenGeneration_));
}

auto FrameLifecycle::AcquireOutputs(const FrameToken& token) -> Result<void> {
    if (auto tokenResult = ValidateToken(token); tokenResult.IsErr()) {
        return tokenResult;
    }
    if (state_ != FrameLifecycleState::FrameBeginning) {
        return FailTransition("AcquireOutputs");
    }
    state_ = FrameLifecycleState::OutputsAcquired;
    // BeginFrame serials count product frame attempts, including inactive presentation batches.
    // Device frame slots advance only after an RHI active batch exists; AcquireOutputs is the first
    // lifecycle transition that proves that boundary has been crossed.
    nextFrameSlot_ = (activeSlot_.value + 1U) % static_cast<std::uint32_t>(slotStates_.size());
    return Result<void>::Ok();
}

auto FrameLifecycle::BeginGraphBuild(const FrameToken& token) -> Result<void> {
    if (auto tokenResult = ValidateToken(token); tokenResult.IsErr()) {
        return tokenResult;
    }
    if (state_ != FrameLifecycleState::OutputsAcquired) {
        return FailTransition("BeginGraphBuild");
    }
    state_ = FrameLifecycleState::GraphBuilding;
    return Result<void>::Ok();
}

auto FrameLifecycle::PrepareSubmission(const FrameToken& token) -> Result<void> {
    if (auto tokenResult = ValidateToken(token); tokenResult.IsErr()) {
        return tokenResult;
    }
    if (state_ != FrameLifecycleState::GraphBuilding) {
        return FailTransition("PrepareSubmission");
    }
    state_ = FrameLifecycleState::SubmissionPrepared;
    ExpireActiveToken();
    return Result<void>::Ok();
}

auto FrameLifecycle::ConfirmGpuSubmission(FrameSerial submittedSerial) -> Result<void> {
    if (state_ != FrameLifecycleState::SubmissionPrepared) {
        return FailTransition("ConfirmGpuSubmission");
    }
    if (submittedSerial.value != activeSerial_.value) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderFrameLifecycle: submitted serial mismatch, active " +
                                     std::to_string(activeSerial_.value) + " submitted " +
                                     std::to_string(submittedSerial.value),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (activeSlot_.value >= slotStates_.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderFrameLifecycle: active frame slot is out of range during "
                                 "submission confirmation",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (slotSerials_[activeSlot_.value].value != submittedSerial.value) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RenderFrameLifecycle: active frame slot serial does not match submitted serial",
            duct::ErrorSubsystem::Rendering);
    }
    if (slotStates_[activeSlot_.value] != FrameSlotState::ActiveUnsubmitted) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "RenderFrameLifecycle: active frame slot is not awaiting GPU submission confirmation",
            duct::ErrorSubsystem::Rendering);
    }
    slotStates_[activeSlot_.value] = FrameSlotState::SubmittedPending;
    state_ = FrameLifecycleState::Submitted;
    return Result<void>::Ok();
}

auto FrameLifecycle::Present() -> Result<void> {
    if (state_ != FrameLifecycleState::Submitted) {
        return FailTransition("Present");
    }
    state_ = FrameLifecycleState::Presenting;
    return Result<void>::Ok();
}

auto FrameLifecycle::Abort(const FrameToken& token, FrameAbortReason reason)
    -> Result<void> {
    (void)reason;
    if (auto tokenResult = ValidateToken(token); tokenResult.IsErr()) {
        return tokenResult;
    }
    if (state_ == FrameLifecycleState::Submitted ||
        state_ == FrameLifecycleState::Presenting ||
        state_ == FrameLifecycleState::Retiring ||
        state_ == FrameLifecycleState::Aborting) {
        return FailTransition("Abort");
    }
    state_ = FrameLifecycleState::Aborting;
    ExpireActiveToken();
    return Result<void>::Ok();
}

auto FrameLifecycle::RetireFrame(FrameSerial completedSerial) -> Result<void> {
    if (state_ != FrameLifecycleState::Presenting &&
        state_ != FrameLifecycleState::Aborting &&
        state_ != FrameLifecycleState::SubmissionPrepared &&
        state_ != FrameLifecycleState::Submitted) {
        return FailTransition("RetireFrame");
    }
    if (completedSerial.value != activeSerial_.value) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderFrameLifecycle: retire serial mismatch, active " +
                                     std::to_string(activeSerial_.value) + " completed " +
                                     std::to_string(completedSerial.value),
                                 duct::ErrorSubsystem::Rendering);
    }
    state_ = FrameLifecycleState::Idle;
    return Result<void>::Ok();
}

auto FrameLifecycle::MarkGpuFenceRetired(FrameSerial completedSerial) -> Result<void> {
    const FrameSerial oldest = OldestInFlightSerial();
    if (oldest.value == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderFrameLifecycle: no in-flight frame for retired serial " +
                                     std::to_string(completedSerial.value),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (completedSerial.value != oldest.value) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RenderFrameLifecycle: GPU retirement must advance the oldest in-flight serial " +
                std::to_string(oldest.value) + ", got " + std::to_string(completedSerial.value),
            duct::ErrorSubsystem::Rendering);
    }

    FrameSlot retiredSlot{};
    FrameSerial retiredSerial{};
    for (std::size_t i = 0; i < slotSerials_.size(); ++i) {
        if (slotStates_[i] == FrameSlotState::SubmittedPending &&
            slotSerials_[i].value == completedSerial.value) {
            retiredSlot = FrameSlot{static_cast<std::uint32_t>(i)};
            retiredSerial = slotSerials_[i];
            slotStates_[i] = FrameSlotState::Free;
            slotSerials_[i] = FrameSerial{};
            if (inFlightCount_ > 0) {
                --inFlightCount_;
            }
            break;
        }
    }
    if (retiredSerial.value == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderFrameLifecycle: no in-flight frame for retired serial " +
                                     std::to_string(completedSerial.value),
                                 duct::ErrorSubsystem::Rendering);
    }
    lastRetiredSerial_ = retiredSerial;
    // Dispatch after lifecycle state is fully updated so subscribers observe the retired slot.
    // Subscribers must not call back into the lifecycle from within OnFrameSlotRetired.
    for (auto* subscriber : retirementSubscribers_) {
        subscriber->OnFrameSlotRetired(retiredSlot, retiredSerial);
    }
    return Result<void>::Ok();
}

auto FrameLifecycle::CancelUnsubmittedFrame(FrameSerial canceledSerial)
    -> Result<void> {
    if (state_ != FrameLifecycleState::Idle) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "RenderFrameLifecycle: cancellation requires Idle state after frame retirement",
            duct::ErrorSubsystem::Rendering);
    }
    if (canceledSerial.value == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderFrameLifecycle: canceled serial must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    FrameSlot canceledSlot{};
    bool found = false;
    for (std::size_t i = 0; i < slotSerials_.size(); ++i) {
        if (slotStates_[i] != FrameSlotState::ActiveUnsubmitted ||
            slotSerials_[i].value != canceledSerial.value) {
            continue;
        }
        canceledSlot = FrameSlot{static_cast<std::uint32_t>(i)};
        slotStates_[i] = FrameSlotState::Free;
        slotSerials_[i] = FrameSerial{};
        --inFlightCount_;
        found = true;
        break;
    }
    if (!found) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderFrameLifecycle: no unsubmitted frame for canceled serial " +
                                     std::to_string(canceledSerial.value),
                                 duct::ErrorSubsystem::Rendering);
    }

    for (auto* subscriber : retirementSubscribers_) {
        subscriber->OnFrameSlotCanceled(canceledSlot, canceledSerial);
    }
    return Result<void>::Ok();
}

auto FrameLifecycle::DrainInFlightFrames() -> Result<void> {
    if (state_ != FrameLifecycleState::Idle) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "RenderFrameLifecycle drain requires Idle state",
                                 duct::ErrorSubsystem::Rendering);
    }
    while (inFlightCount_ > 0) {
        const FrameSerial serial = OldestInFlightSerial();
        if (serial.value == 0) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "RenderFrameLifecycle drain found no serial for non-zero in-flight count",
                duct::ErrorSubsystem::Rendering);
        }
        auto retired =
            WaitAndRetire(serial, "render.explicit_drain_failed", "explicit lifecycle drain");
        if (retired.IsErr()) {
            return retired;
        }
    }
    return Result<void>::Ok();
}

auto FrameLifecycle::RegisterRetirementSubscriber(IFrameRetirementSubscriber* subscriber)
    -> Result<void> {
    if (subscriber == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderFrameLifecycle: retirement subscriber must not be null",
                                 duct::ErrorSubsystem::Rendering);
    }
    for (auto* existing : retirementSubscribers_) {
        if (existing == subscriber) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "RenderFrameLifecycle: retirement subscriber already registered",
                duct::ErrorSubsystem::Rendering);
        }
    }
    retirementSubscribers_.push_back(subscriber);
    return Result<void>::Ok();
}

auto FrameLifecycle::UnregisterRetirementSubscriber(IFrameRetirementSubscriber* subscriber)
    -> Result<void> {
    if (subscriber == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderFrameLifecycle: retirement subscriber must not be null",
                                 duct::ErrorSubsystem::Rendering);
    }
    for (auto it = retirementSubscribers_.begin(); it != retirementSubscribers_.end(); ++it) {
        if (*it == subscriber) {
            retirementSubscribers_.erase(it);
            return Result<void>::Ok();
        }
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             "RenderFrameLifecycle: retirement subscriber was not registered",
                             duct::ErrorSubsystem::Rendering);
}

auto FrameLifecycle::NotifyDeviceLost(std::string message) -> Result<void> {
    diagnostics_.Add(DiagnosticSeverity::Error, "render.device_lost", std::move(message));
    state_ = FrameLifecycleState::DeviceLost;
    ExpireActiveToken();
    return Result<void>::Ok();
}

auto FrameLifecycle::AbandonDeviceLostFrames() -> Result<void> {
    if (state_ != FrameLifecycleState::DeviceLost) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "RenderFrameLifecycle can abandon frames only from DeviceLost state",
            duct::ErrorSubsystem::Rendering);
    }

    diagnostics_.Add(
        DiagnosticSeverity::Warning, "render.device_lost_frames_abandoned",
        "Device-lost teardown abandoned frame slots without fabricating GPU retirement");
    std::fill(slotSerials_.begin(), slotSerials_.end(), FrameSerial{});
    std::fill(slotStates_.begin(), slotStates_.end(), FrameSlotState::Free);
    inFlightCount_ = 0;
    activeSerial_ = {};
    activeSlot_ = {};
    state_ = FrameLifecycleState::Destroyed;
    ExpireActiveToken();
    return Result<void>::Ok();
}

auto FrameLifecycle::ValidateToken(const FrameToken& token) const -> Result<void> {
    if (token.lifecycle_ != this) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderFrameLifecycle: FrameToken belongs to another lifecycle",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (token.generation_ != tokenGeneration_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "RenderFrameLifecycle: FrameToken expired for serial " +
                                     std::to_string(token.serial_.value),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (token.serial_.value != activeSerial_.value || token.slot_.value != activeSlot_.value) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderFrameLifecycle: FrameToken does not match active frame",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (state_ != FrameLifecycleState::FrameBeginning &&
        state_ != FrameLifecycleState::OutputsAcquired &&
        state_ != FrameLifecycleState::GraphBuilding) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "RenderFrameLifecycle: FrameToken cannot be used in state " +
                                     std::string(LifecycleStateName(state_)),
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto FrameLifecycle::FailTransition(const char* transition) const -> Result<void> {
    return Result<void>::Err(
        ErrorCode::InvalidState,
        "RenderFrameLifecycle: invalid transition '" + std::string(transition) + "' from state " +
            LifecycleStateName(state_) + " serial " + std::to_string(activeSerial_.value) +
            " slot " + std::to_string(activeSlot_.value),
        duct::ErrorSubsystem::Rendering);
}

auto FrameLifecycle::ResolveBackPressureBeforeFrame(FrameSlot nextSlot)
    -> Result<void> {
    while (inFlightCount_ >= desc_.framesInFlight.cpuSubmitLead ||
           inFlightCount_ >= desc_.framesInFlight.maxFramesInFlight) {
        if (desc_.backPressurePolicy == FrameBackPressurePolicy::RejectWhenUnsafe) {
            return RejectBackPressure(
                "render.back_pressure",
                "RenderFrameLifecycle: unsafe frame slot reuse rejected by back-pressure policy");
        }

        const FrameSerial serial = OldestInFlightSerial();
        if (serial.value == 0) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "RenderFrameLifecycle: in-flight counter has no matching frame serial",
                duct::ErrorSubsystem::Rendering);
        }
        if (auto waitResult = WaitAndRetire(serial, "render.back_pressure_wait_failed",
                                            "frames-in-flight policy");
            waitResult.IsErr()) {
            return waitResult;
        }
    }

    if (ActiveSlotAvailable(nextSlot)) {
        return Result<void>::Ok();
    }

    if (desc_.backPressurePolicy == FrameBackPressurePolicy::RejectWhenUnsafe) {
        return RejectBackPressure("render.slot_reuse_blocked",
                                  "RenderFrameLifecycle: frame slot " +
                                      std::to_string(nextSlot.value) +
                                      " still waits for GPU fence retirement");
    }

    if (auto waitResult = WaitAndRetire(slotSerials_[nextSlot.value],
                                        "render.slot_reuse_wait_failed", "slot reuse policy");
        waitResult.IsErr()) {
        return waitResult;
    }

    return ActiveSlotAvailable(nextSlot)
               ? Result<void>::Ok()
               : Result<void>::Err(ErrorCode::FrameAllocatorExhausted,
                                   "RenderFrameLifecycle: frame slot " +
                                       std::to_string(nextSlot.value) +
                                       " is still unavailable after retirement wait",
                                   duct::ErrorSubsystem::Rendering);
}

auto FrameLifecycle::RejectBackPressure(const char* diagnosticCode, std::string message)
    -> Result<void> {
    diagnostics_.Add(DiagnosticSeverity::Warning, diagnosticCode, message);
    return Result<void>::Err(ErrorCode::FrameAllocatorExhausted, std::move(message),
                             duct::ErrorSubsystem::Rendering);
}

auto FrameLifecycle::WaitAndRetire(FrameSerial serial, const char* diagnosticCode,
                                         std::string failureContext) -> Result<void> {
    if (serial.value == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderFrameLifecycle: cannot wait on invalid frame serial",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc_.retirementWaiter == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RenderFrameLifecycle: WaitForRetirement requires retirementWaiter",
            duct::ErrorSubsystem::Rendering);
    }

    if (auto waitResult = desc_.retirementWaiter->WaitForFrameRetirement(serial);
        waitResult.IsErr()) {
        diagnostics_.Add(DiagnosticSeverity::Error, diagnosticCode,
                         "RenderFrameLifecycle: retirement wait failed for " + failureContext);
        return waitResult;
    }
    return MarkGpuFenceRetired(serial);
}

auto FrameLifecycle::OldestInFlightSerial() const noexcept -> FrameSerial {
    FrameSerial oldest{};
    for (std::size_t i = 0; i < slotSerials_.size(); ++i) {
        if (slotStates_[i] != FrameSlotState::SubmittedPending || slotSerials_[i].value == 0) {
            continue;
        }
        if (oldest.value == 0 || slotSerials_[i].value < oldest.value) {
            oldest = slotSerials_[i];
        }
    }
    return oldest;
}

void FrameLifecycle::ExpireActiveToken() noexcept {
    ++tokenGeneration_;
}

auto FrameLifecycle::ActiveSlotAvailable(FrameSlot slot) const noexcept -> bool {
    if (slot.value >= slotStates_.size()) {
        return false;
    }
    return slotStates_[slot.value] == FrameSlotState::Free;
}

} // namespace duct::render
