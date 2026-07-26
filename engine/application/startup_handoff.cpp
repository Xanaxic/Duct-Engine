#include "startup_handoff.h"

#include "engine/core/error/error_code.h"

#include <variant>

namespace duct::app {

namespace {

[[nodiscard]] constexpr auto ExtentsMatch(FramebufferExtent lhs, FramebufferExtent rhs) noexcept
    -> bool {
    return lhs.width == rhs.width && lhs.height == rhs.height;
}

} // namespace

StartupHandoffStateMachine::StartupHandoffStateMachine(
    ApplicationInitialFramePolicy policy) noexcept
    : policy_(policy) {}

auto StartupHandoffStateMachine::ObserveFrame(const RenderFrameCompletion& completion,
                                              FramebufferExtent currentFramebuffer,
                                              bool hasPendingFramebufferExtent, bool windowVisible,
                                              std::uint64_t completedEventPumpGeneration)
    -> Result<StartupHandoffAction> {
    if (phase_ == StartupReadinessPhase::Complete) {
        return Result<StartupHandoffAction>::Err(ErrorCode::InvalidState,
                                                 "Startup handoff is already complete",
                                                 ErrorSubsystem::Application);
    }
    if (std::holds_alternative<RenderFrameNoRenderDevice>(completion)) {
        return Result<StartupHandoffAction>::Err(
            ErrorCode::InvalidState,
            "Startup handoff requires a rendering device and typed presentation result",
            ErrorSubsystem::Application);
    }
    if (std::holds_alternative<RenderFrameNotPresented>(completion)) {
        return Result<StartupHandoffAction>::Ok(StartupHandoffAction::Continue);
    }

    const auto& presented = std::get<RenderFramePresented>(completion);
    if (presented.presentedExtent.width == 0 || presented.presentedExtent.height == 0) {
        return Result<StartupHandoffAction>::Err(ErrorCode::InvalidState,
                                                 "Startup handoff received a zero presented extent",
                                                 ErrorSubsystem::Application);
    }
    if (!ExtentsMatch(presented.presentedExtent, currentFramebuffer) ||
        hasPendingFramebufferExtent) {
        return Result<StartupHandoffAction>::Ok(StartupHandoffAction::Continue);
    }

    switch (policy_) {
    case ApplicationInitialFramePolicy::Immediate:
        if (phase_ != StartupReadinessPhase::AwaitingQualifyingPresent) {
            return Result<StartupHandoffAction>::Err(
                ErrorCode::InvalidState,
                "Immediate startup handoff entered an invalid readiness phase",
                ErrorSubsystem::Application);
        }
        phase_ = StartupReadinessPhase::Complete;
        return Result<StartupHandoffAction>::Ok(StartupHandoffAction::MarkReady);

    case ApplicationInitialFramePolicy::ShowAfterFirstPresentedFrame:
        if (phase_ == StartupReadinessPhase::AwaitingQualifyingPresent) {
            if (windowVisible) {
                // A platform/native owner has already revealed the deferred window. Do not turn
                // the strict Window::Show contract into a no-op: record the observed reveal and
                // still require an event-pump boundary plus a second visible Present before Ready.
                revealEventPumpGeneration_ = completedEventPumpGeneration;
                phase_ = StartupReadinessPhase::AwaitingVisiblePresent;
                return Result<StartupHandoffAction>::Ok(StartupHandoffAction::NativeRevealObserved);
            }
            return Result<StartupHandoffAction>::Ok(StartupHandoffAction::ShowWithoutActivation);
        }
        if (phase_ != StartupReadinessPhase::AwaitingVisiblePresent) {
            return Result<StartupHandoffAction>::Err(
                ErrorCode::InvalidState,
                "Deferred startup handoff entered an invalid readiness phase",
                ErrorSubsystem::Application);
        }
        if (completedEventPumpGeneration <= revealEventPumpGeneration_ || !windowVisible) {
            return Result<StartupHandoffAction>::Ok(StartupHandoffAction::Continue);
        }
        phase_ = StartupReadinessPhase::Complete;
        return Result<StartupHandoffAction>::Ok(StartupHandoffAction::MarkReady);
    }

    return Result<StartupHandoffAction>::Err(ErrorCode::InvalidData,
                                             "Unknown ApplicationInitialFramePolicy",
                                             ErrorSubsystem::Application);
}

auto StartupHandoffStateMachine::ConfirmShowAccepted(std::uint64_t completedEventPumpGeneration)
    -> Result<void> {
    if (policy_ != ApplicationInitialFramePolicy::ShowAfterFirstPresentedFrame ||
        phase_ != StartupReadinessPhase::AwaitingQualifyingPresent) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Startup handoff can confirm Show only while awaiting the qualifying hidden Present",
            ErrorSubsystem::Application);
    }
    if (completedEventPumpGeneration == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Startup handoff Show confirmation requires a completed event-pump generation",
            ErrorSubsystem::Application);
    }

    revealEventPumpGeneration_ = completedEventPumpGeneration;
    phase_ = StartupReadinessPhase::AwaitingVisiblePresent;
    return Result<void>::Ok();
}

auto IsStartupLifecycleEvent(platform::EventType type) noexcept -> bool {
    switch (type) {
    case platform::EventType::Quit:
    case platform::EventType::WindowClose:
    case platform::EventType::WindowResize:
    case platform::EventType::WindowFramebufferResize:
    case platform::EventType::WindowInteractiveResizeBegin:
    case platform::EventType::WindowInteractiveResizeEnd:
    case platform::EventType::WindowFocus:
    case platform::EventType::WindowDisplayScaleChanged:
    case platform::EventType::WindowMoved:
    case platform::EventType::WindowMinimized:
    case platform::EventType::WindowRestored:
        return true;
    case platform::EventType::KeyDown:
    case platform::EventType::KeyUp:
    case platform::EventType::MouseMove:
    case platform::EventType::MouseButtonDown:
    case platform::EventType::MouseButtonUp:
    case platform::EventType::MouseWheel:
    case platform::EventType::TextInput:
    case platform::EventType::WindowPointerEnter:
    case platform::EventType::WindowPointerLeave:
        return false;
    }
    return false;
}

} // namespace duct::app
