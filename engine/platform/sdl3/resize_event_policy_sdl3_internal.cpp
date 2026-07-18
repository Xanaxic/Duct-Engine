#include "engine/platform/sdl3/resize_event_policy_sdl3_internal.h"

namespace duct::platform::detail {

void SdlResizeEventPolicy::SuppressInitialConfigure(Clock::time_point now) noexcept {
    lastChange_ = now;
    hasChange_ = true;
    suppressed_ = true;
}

auto SdlResizeEventPolicy::Observe(SdlResizeSignal signal, Clock::time_point now,
                                   bool primaryPointerButtonPressed) noexcept -> SdlResizeAction {
    lastChange_ = now;
    hasChange_ = true;

    if (signal == SdlResizeSignal::NonInteractiveTransition) {
        suppressed_ = true;
        if (interactive_) {
            interactive_ = false;
            return SdlResizeAction::EndInteractive;
        }
        return SdlResizeAction::None;
    }

    if (suppressed_ || !primaryPointerButtonPressed) {
        return SdlResizeAction::None;
    }
    if (!interactive_) {
        interactive_ = true;
        return SdlResizeAction::BeginInteractive;
    }
    return SdlResizeAction::None;
}

auto SdlResizeEventPolicy::ObservePrimaryPointerButton(bool pressed) noexcept -> SdlResizeAction {
    if (pressed || !interactive_) {
        return SdlResizeAction::None;
    }
    interactive_ = false;
    return SdlResizeAction::EndInteractive;
}

auto SdlResizeEventPolicy::ObserveQuietPeriod(Clock::time_point now,
                                              Clock::duration quietPeriod) noexcept
    -> SdlResizeAction {
    if (!hasChange_ || now - lastChange_ < quietPeriod) {
        return SdlResizeAction::None;
    }

    hasChange_ = false;
    suppressed_ = false;
    return SdlResizeAction::None;
}

} // namespace duct::platform::detail
