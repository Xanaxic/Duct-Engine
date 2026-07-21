#include "window_resize_coordinator.h"

#include <limits>

namespace duct::app {

void WindowResizeCoordinator::Observe(const platform::Event& event) noexcept {
    if (primaryWindowId_.IsValid() && event.windowId != primaryWindowId_) {
        return;
    }
    switch (event.type) {
    case platform::EventType::WindowInteractiveResizeBegin:
        interactiveResize_ = true;
        forceCommit_ = false;
        break;
    case platform::EventType::WindowInteractiveResizeEnd:
        if (interactiveResize_) {
            interactiveResize_ = false;
            forceCommit_ = true;
        }
        break;
    case platform::EventType::WindowFramebufferResize: {
        const auto width = event.data.windowFramebufferResize.width;
        const auto height = event.data.windowFramebufferResize.height;
        if (width > 0 && height > 0) {
            pendingExtent_ = FramebufferExtent{.width = width, .height = height};
        }
        break;
    }
    default:
        break;
    }
}

void WindowResizeCoordinator::CompleteEventPump() noexcept {
    if (eventPumpGeneration_ != std::numeric_limits<std::uint64_t>::max()) {
        ++eventPumpGeneration_;
    }
}

auto WindowResizeCoordinator::TakeReadyExtent(Clock::time_point now) noexcept
    -> std::optional<FramebufferExtent> {
    if (!pendingExtent_.has_value()) {
        forceCommit_ = false;
        return std::nullopt;
    }
    const bool intervalElapsed =
        !lastCommit_.has_value() || now - *lastCommit_ >= kInteractiveCommitInterval;
    if (interactiveResize_ && !forceCommit_ && !intervalElapsed) {
        return std::nullopt;
    }

    auto extent = pendingExtent_;
    pendingExtent_.reset();
    lastCommit_ = now;
    forceCommit_ = false;
    return extent;
}

bool WindowResizeCoordinator::IsInteractiveResize() const noexcept {
    return interactiveResize_;
}

bool WindowResizeCoordinator::HasPendingExtent() const noexcept {
    return pendingExtent_.has_value();
}

auto WindowResizeCoordinator::EventPumpGeneration() const noexcept -> std::uint64_t {
    return eventPumpGeneration_;
}

} // namespace duct::app
