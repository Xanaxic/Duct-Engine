#pragma once

#include "engine/application/render_frame_completion.h"
#include "engine/core/error/result.h"
#include "engine/platform/event.h"

#include <cstdint>

namespace duct::app {

// Product policy for the primary window's first visible frame. Immediate preserves the existing
// runtime/Project Manager behavior. ShowAfterFirstPresentedFrame is reserved for startup flows
// that create the primary window deferred and own a StartupTransaction through readiness.
enum class ApplicationInitialFramePolicy : std::uint8_t {
    Immediate,
    ShowAfterFirstPresentedFrame,
};

enum class StartupReadinessPhase : std::uint8_t {
    AwaitingQualifyingPresent,
    AwaitingVisiblePresent,
    Complete,
};

enum class StartupHandoffAction : std::uint8_t {
    Continue,
    ShowWithoutActivation,
    // A native reveal occurred before Application could issue its owned Show call. Readiness still
    // requires a later event-pump generation and visible Present; the caller must not re-show.
    NativeRevealObserved,
    MarkReady,
};

// Pure readiness state machine. Platform/RHI side effects stay in Application; this type only
// decides whether typed frame facts qualify for show or Ready.
class StartupHandoffStateMachine final {
  public:
    explicit StartupHandoffStateMachine(ApplicationInitialFramePolicy policy) noexcept;

    [[nodiscard]] auto ObserveFrame(const RenderFrameCompletion& completion,
                                    FramebufferExtent currentFramebuffer,
                                    bool hasPendingFramebufferExtent, bool windowVisible,
                                    std::uint64_t completedEventPumpGeneration)
        -> Result<StartupHandoffAction>;

    // Called only after Window::Show(NoActivate) succeeds. Recording the completed event-pump
    // generation makes same-iteration Ready impossible by construction.
    [[nodiscard]] auto ConfirmShowAccepted(std::uint64_t completedEventPumpGeneration)
        -> Result<void>;

    [[nodiscard]] auto Phase() const noexcept -> StartupReadinessPhase { return phase_; }
    [[nodiscard]] auto Policy() const noexcept -> ApplicationInitialFramePolicy { return policy_; }

  private:
    ApplicationInitialFramePolicy policy_ = ApplicationInitialFramePolicy::Immediate;
    StartupReadinessPhase phase_ = StartupReadinessPhase::AwaitingQualifyingPresent;
    std::uint64_t revealEventPumpGeneration_ = 0;
};

// Pre-ready routing allow-list. Ordinary input/action events are deliberately excluded.
[[nodiscard]] auto IsStartupLifecycleEvent(platform::EventType type) noexcept -> bool;

} // namespace duct::app
