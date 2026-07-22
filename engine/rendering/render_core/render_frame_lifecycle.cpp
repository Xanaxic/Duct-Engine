#include "render_frame_lifecycle.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <string>

namespace duct::render {

FrameToken::FrameToken(RenderFrameLifecycle* lifecycle, RenderFrameSerial serial,
                       RenderFrameSlot slot, std::uint64_t generation) noexcept
    : lifecycle_(lifecycle), serial_(serial), slot_(slot), generation_(generation) {}

auto FrameToken::GetFrameSlot() const -> Result<RenderFrameSlot> {
    if (lifecycle_ == nullptr) {
        return Result<RenderFrameSlot>::Err(ErrorCode::InvalidState,
                                            "FrameToken: token is not associated with a lifecycle",
                                            duct::ErrorSubsystem::Rendering);
    }
    if (auto validation = lifecycle_->ValidateToken(*this); validation.IsErr()) {
        return Result<RenderFrameSlot>::Err(std::move(validation).TakeError());
    }
    return Result<RenderFrameSlot>::Ok(slot_);
}

auto FrameToken::GetFrameSerial() const -> Result<RenderFrameSerial> {
    if (lifecycle_ == nullptr) {
        return Result<RenderFrameSerial>::Err(
            ErrorCode::InvalidState, "FrameToken: token is not associated with a lifecycle",
            duct::ErrorSubsystem::Rendering);
    }
    if (auto validation = lifecycle_->ValidateToken(*this); validation.IsErr()) {
        return Result<RenderFrameSerial>::Err(std::move(validation).TakeError());
    }
    return Result<RenderFrameSerial>::Ok(serial_);
}

auto FrameToken::GetResourceIdentity(const RenderOutputId& outputId) const
    -> Result<RenderFrameResourceIdentity> {
    if (lifecycle_ == nullptr) {
        return Result<RenderFrameResourceIdentity>::Err(
            ErrorCode::InvalidState, "FrameToken: token is not associated with a lifecycle",
            duct::ErrorSubsystem::Rendering);
    }
    if (!IsValid(outputId)) {
        return Result<RenderFrameResourceIdentity>::Err(ErrorCode::InvalidData,
                                                        "FrameToken: outputId must be non-empty",
                                                        duct::ErrorSubsystem::Rendering);
    }
    if (auto validation = lifecycle_->ValidateToken(*this); validation.IsErr()) {
        return Result<RenderFrameResourceIdentity>::Err(std::move(validation).TakeError());
    }
    return Result<RenderFrameResourceIdentity>::Ok(
        RenderFrameResourceIdentity{serial_, slot_, outputId});
}

auto LifecycleStateName(RenderFrameLifecycleState state) noexcept -> const char* {
    switch (state) {
    case RenderFrameLifecycleState::Idle:
        return "Idle";
    case RenderFrameLifecycleState::FrameBeginning:
        return "FrameBeginning";
    case RenderFrameLifecycleState::OutputsAcquired:
        return "OutputsAcquired";
    case RenderFrameLifecycleState::GraphBuilding:
        return "GraphBuilding";
    case RenderFrameLifecycleState::SubmissionPrepared:
        return "SubmissionPrepared";
    case RenderFrameLifecycleState::Submitted:
        return "Submitted";
    case RenderFrameLifecycleState::Presenting:
        return "Presenting";
    case RenderFrameLifecycleState::Retiring:
        return "Retiring";
    case RenderFrameLifecycleState::Aborting:
        return "Aborting";
    case RenderFrameLifecycleState::DeviceLost:
        return "DeviceLost";
    case RenderFrameLifecycleState::Destroyed:
        return "Destroyed";
    }
    return "Unknown";
}

auto RenderFrameLifecycle::Create(const RenderFrameLifecycleDesc& desc)
    -> Result<RenderFrameLifecycle> {
    if (auto configResult = ValidateFramesInFlightConfig(desc.framesInFlight);
        configResult.IsErr()) {
        return Result<RenderFrameLifecycle>::Err(std::move(configResult).TakeError());
    }
    if (desc.ownerThreadPolicy == OwnerThreadAccessPolicy::SingleOwnerThread &&
        desc.ownerToken.ownerId == 0) {
        return Result<RenderFrameLifecycle>::Err(
            ErrorCode::InvalidData,
            "RenderFrameLifecycleDesc: SingleOwnerThread requires a nonzero owner token",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.backPressurePolicy == FrameBackPressurePolicy::WaitForRetirement &&
        desc.retirementWaiter == nullptr) {
        return Result<RenderFrameLifecycle>::Err(
            ErrorCode::InvalidData,
            "RenderFrameLifecycleDesc: WaitForRetirement requires retirementWaiter",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<RenderFrameLifecycle>::Ok(RenderFrameLifecycle(desc));
}

RenderFrameLifecycle::RenderFrameLifecycle(RenderFrameLifecycleDesc desc) : desc_(desc) {
    slotSerials_.resize(desc_.framesInFlight.maxFramesInFlight);
    slotStates_.resize(desc_.framesInFlight.maxFramesInFlight, FrameSlotState::Free);
}

auto RenderFrameLifecycle::ValidateOwner(OwnerThreadToken token) const -> Result<void> {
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

auto RenderFrameLifecycle::BeginFrame(const RenderFrameBeginDesc& desc) -> Result<FrameToken> {
    if (auto ownerResult = ValidateOwner(desc.ownerToken); ownerResult.IsErr()) {
        diagnostics_.Add(RenderDiagnosticSeverity::Error, "render.owner_thread_violation",
                         std::string(ownerResult.GetError().Message()));
        return Result<FrameToken>::Err(std::move(ownerResult).TakeError());
    }
    if (state_ == RenderFrameLifecycleState::DeviceLost) {
        return Result<FrameToken>::Err(ErrorCode::DeviceLost,
                                       "RenderFrameLifecycle: BeginFrame rejected in DeviceLost",
                                       duct::ErrorSubsystem::Rendering);
    }
    if (state_ != RenderFrameLifecycleState::Idle) {
        auto err = FailTransition("BeginFrame");
        return Result<FrameToken>::Err(std::move(err).TakeError());
    }
    if (auto outputResult = ValidateRenderOutputSet(desc.outputSet, nullptr);
        outputResult.IsErr()) {
        return Result<FrameToken>::Err(std::move(outputResult).TakeError());
    }
    const std::uint32_t slotIndex = nextFrameSlot_;
    activeSlot_ = RenderFrameSlot{slotIndex};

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
    state_ = RenderFrameLifecycleState::FrameBeginning;
    slotStates_[slotIndex] = FrameSlotState::ActiveUnsubmitted;
    slotSerials_[slotIndex] = activeSerial_;
    ++inFlightCount_;
    return Result<FrameToken>::Ok(FrameToken(this, activeSerial_, activeSlot_, tokenGeneration_));
}

auto RenderFrameLifecycle::AcquireOutputs(const FrameToken& token) -> Result<void> {
    if (auto tokenResult = ValidateToken(token); tokenResult.IsErr()) {
        return tokenResult;
    }
    if (state_ != RenderFrameLifecycleState::FrameBeginning) {
        return FailTransition("AcquireOutputs");
    }
    state_ = RenderFrameLifecycleState::OutputsAcquired;
    // BeginFrame serials count product frame attempts, including inactive presentation batches.
    // Device frame slots advance only after an RHI active batch exists; AcquireOutputs is the first
    // lifecycle transition that proves that boundary has been crossed.
    nextFrameSlot_ = (activeSlot_.value + 1U) % static_cast<std::uint32_t>(slotStates_.size());
    return Result<void>::Ok();
}

auto RenderFrameLifecycle::BeginGraphBuild(const FrameToken& token) -> Result<void> {
    if (auto tokenResult = ValidateToken(token); tokenResult.IsErr()) {
        return tokenResult;
    }
    if (state_ != RenderFrameLifecycleState::OutputsAcquired) {
        return FailTransition("BeginGraphBuild");
    }
    state_ = RenderFrameLifecycleState::GraphBuilding;
    return Result<void>::Ok();
}

auto RenderFrameLifecycle::PrepareSubmission(const FrameToken& token) -> Result<void> {
    if (auto tokenResult = ValidateToken(token); tokenResult.IsErr()) {
        return tokenResult;
    }
    if (state_ != RenderFrameLifecycleState::GraphBuilding) {
        return FailTransition("PrepareSubmission");
    }
    state_ = RenderFrameLifecycleState::SubmissionPrepared;
    ExpireActiveToken();
    return Result<void>::Ok();
}

auto RenderFrameLifecycle::ConfirmGpuSubmission(RenderFrameSerial submittedSerial) -> Result<void> {
    if (state_ != RenderFrameLifecycleState::SubmissionPrepared) {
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
    state_ = RenderFrameLifecycleState::Submitted;
    return Result<void>::Ok();
}

auto RenderFrameLifecycle::Present() -> Result<void> {
    if (state_ != RenderFrameLifecycleState::Submitted) {
        return FailTransition("Present");
    }
    state_ = RenderFrameLifecycleState::Presenting;
    return Result<void>::Ok();
}

auto RenderFrameLifecycle::Abort(const FrameToken& token, RenderFrameAbortReason reason)
    -> Result<void> {
    (void)reason;
    if (auto tokenResult = ValidateToken(token); tokenResult.IsErr()) {
        return tokenResult;
    }
    if (state_ == RenderFrameLifecycleState::Submitted ||
        state_ == RenderFrameLifecycleState::Presenting ||
        state_ == RenderFrameLifecycleState::Retiring ||
        state_ == RenderFrameLifecycleState::Aborting) {
        return FailTransition("Abort");
    }
    state_ = RenderFrameLifecycleState::Aborting;
    ExpireActiveToken();
    return Result<void>::Ok();
}

auto RenderFrameLifecycle::RetireFrame(RenderFrameSerial completedSerial) -> Result<void> {
    if (state_ != RenderFrameLifecycleState::Presenting &&
        state_ != RenderFrameLifecycleState::Aborting &&
        state_ != RenderFrameLifecycleState::SubmissionPrepared &&
        state_ != RenderFrameLifecycleState::Submitted) {
        return FailTransition("RetireFrame");
    }
    if (completedSerial.value != activeSerial_.value) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderFrameLifecycle: retire serial mismatch, active " +
                                     std::to_string(activeSerial_.value) + " completed " +
                                     std::to_string(completedSerial.value),
                                 duct::ErrorSubsystem::Rendering);
    }
    state_ = RenderFrameLifecycleState::Idle;
    return Result<void>::Ok();
}

auto RenderFrameLifecycle::MarkGpuFenceRetired(RenderFrameSerial completedSerial) -> Result<void> {
    const RenderFrameSerial oldest = OldestInFlightSerial();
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

    RenderFrameSlot retiredSlot{};
    RenderFrameSerial retiredSerial{};
    for (std::size_t i = 0; i < slotSerials_.size(); ++i) {
        if (slotStates_[i] == FrameSlotState::SubmittedPending &&
            slotSerials_[i].value == completedSerial.value) {
            retiredSlot = RenderFrameSlot{static_cast<std::uint32_t>(i)};
            retiredSerial = slotSerials_[i];
            slotStates_[i] = FrameSlotState::Free;
            slotSerials_[i] = RenderFrameSerial{};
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

auto RenderFrameLifecycle::CancelUnsubmittedFrame(RenderFrameSerial canceledSerial)
    -> Result<void> {
    if (state_ != RenderFrameLifecycleState::Idle) {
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
    RenderFrameSlot canceledSlot{};
    bool found = false;
    for (std::size_t i = 0; i < slotSerials_.size(); ++i) {
        if (slotStates_[i] != FrameSlotState::ActiveUnsubmitted ||
            slotSerials_[i].value != canceledSerial.value) {
            continue;
        }
        canceledSlot = RenderFrameSlot{static_cast<std::uint32_t>(i)};
        slotStates_[i] = FrameSlotState::Free;
        slotSerials_[i] = RenderFrameSerial{};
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

auto RenderFrameLifecycle::DrainInFlightFrames() -> Result<void> {
    if (state_ != RenderFrameLifecycleState::Idle) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "RenderFrameLifecycle drain requires Idle state",
                                 duct::ErrorSubsystem::Rendering);
    }
    while (inFlightCount_ > 0) {
        const RenderFrameSerial serial = OldestInFlightSerial();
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

auto RenderFrameLifecycle::RegisterRetirementSubscriber(IFrameRetirementSubscriber* subscriber)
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

auto RenderFrameLifecycle::UnregisterRetirementSubscriber(IFrameRetirementSubscriber* subscriber)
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

auto RenderFrameLifecycle::NotifyDeviceLost(std::string message) -> Result<void> {
    diagnostics_.Add(RenderDiagnosticSeverity::Error, "render.device_lost", std::move(message));
    state_ = RenderFrameLifecycleState::DeviceLost;
    ExpireActiveToken();
    return Result<void>::Ok();
}

auto RenderFrameLifecycle::AbandonDeviceLostFrames() -> Result<void> {
    if (state_ != RenderFrameLifecycleState::DeviceLost) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "RenderFrameLifecycle can abandon frames only from DeviceLost state",
            duct::ErrorSubsystem::Rendering);
    }

    diagnostics_.Add(
        RenderDiagnosticSeverity::Warning, "render.device_lost_frames_abandoned",
        "Device-lost teardown abandoned frame slots without fabricating GPU retirement");
    std::fill(slotSerials_.begin(), slotSerials_.end(), RenderFrameSerial{});
    std::fill(slotStates_.begin(), slotStates_.end(), FrameSlotState::Free);
    inFlightCount_ = 0;
    activeSerial_ = {};
    activeSlot_ = {};
    state_ = RenderFrameLifecycleState::Destroyed;
    ExpireActiveToken();
    return Result<void>::Ok();
}

auto RenderFrameLifecycle::ValidateToken(const FrameToken& token) const -> Result<void> {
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
    if (state_ != RenderFrameLifecycleState::FrameBeginning &&
        state_ != RenderFrameLifecycleState::OutputsAcquired &&
        state_ != RenderFrameLifecycleState::GraphBuilding) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "RenderFrameLifecycle: FrameToken cannot be used in state " +
                                     std::string(LifecycleStateName(state_)),
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto RenderFrameLifecycle::FailTransition(const char* transition) const -> Result<void> {
    return Result<void>::Err(
        ErrorCode::InvalidState,
        "RenderFrameLifecycle: invalid transition '" + std::string(transition) + "' from state " +
            LifecycleStateName(state_) + " serial " + std::to_string(activeSerial_.value) +
            " slot " + std::to_string(activeSlot_.value),
        duct::ErrorSubsystem::Rendering);
}

auto RenderFrameLifecycle::ResolveBackPressureBeforeFrame(RenderFrameSlot nextSlot)
    -> Result<void> {
    while (inFlightCount_ >= desc_.framesInFlight.cpuSubmitLead ||
           inFlightCount_ >= desc_.framesInFlight.maxFramesInFlight) {
        if (desc_.backPressurePolicy == FrameBackPressurePolicy::RejectWhenUnsafe) {
            return RejectBackPressure(
                "render.back_pressure",
                "RenderFrameLifecycle: unsafe frame slot reuse rejected by back-pressure policy");
        }

        const RenderFrameSerial serial = OldestInFlightSerial();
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

auto RenderFrameLifecycle::RejectBackPressure(const char* diagnosticCode, std::string message)
    -> Result<void> {
    diagnostics_.Add(RenderDiagnosticSeverity::Warning, diagnosticCode, message);
    return Result<void>::Err(ErrorCode::FrameAllocatorExhausted, std::move(message),
                             duct::ErrorSubsystem::Rendering);
}

auto RenderFrameLifecycle::WaitAndRetire(RenderFrameSerial serial, const char* diagnosticCode,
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
        diagnostics_.Add(RenderDiagnosticSeverity::Error, diagnosticCode,
                         "RenderFrameLifecycle: retirement wait failed for " + failureContext);
        return waitResult;
    }
    return MarkGpuFenceRetired(serial);
}

auto RenderFrameLifecycle::OldestInFlightSerial() const noexcept -> RenderFrameSerial {
    RenderFrameSerial oldest{};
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

void RenderFrameLifecycle::ExpireActiveToken() noexcept {
    ++tokenGeneration_;
}

auto RenderFrameLifecycle::ActiveSlotAvailable(RenderFrameSlot slot) const noexcept -> bool {
    if (slot.value >= slotStates_.size()) {
        return false;
    }
    return slotStates_[slot.value] == FrameSlotState::Free;
}

} // namespace duct::render
