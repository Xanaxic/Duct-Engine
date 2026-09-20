#include "window_resize_coalescer.h"

#include <limits>

namespace duct::app {

void WindowResizeCoalescer::Observe(const platform::Event& event) noexcept {
    if (primaryWindowId_.IsValid() && event.windowId != primaryWindowId_) {
        return;
    }
    switch (event.type) {
    case platform::EventType::WindowInteractiveResizeBegin:
        interactiveResize_ = !minimized_;
        forceCommit_ = false;
        break;
    case platform::EventType::WindowInteractiveResizeEnd:
        if (interactiveResize_) {
            interactiveResize_ = false;
            forceCommit_ = true;
        }
        break;
    case platform::EventType::WindowMinimized:
        minimized_ = true;
        interactiveResize_ = false;
        pendingExtent_ = FramebufferExtent{};
        framebufferExtentReconciliationPending_ = false;
        break;
    case platform::EventType::WindowRestored:
        minimized_ = false;
        pendingExtent_.reset();
        framebufferExtentReconciliationPending_ = true;
        break;
    case platform::EventType::WindowDisplayScaleChanged:
        // A DPI/display-scale change (e.g. the window moved to another monitor) is not guaranteed
        // to emit a framebuffer-resize event. Reconcile the live framebuffer on the next loop.
        framebufferExtentReconciliationPending_ = !minimized_;
        break;
    case platform::EventType::WindowFramebufferResize: {
        const auto width = event.data.windowFramebufferResize.width;
        const auto height = event.data.windowFramebufferResize.height;
        if (!minimized_ && width > 0 && height > 0) {
            pendingExtent_ = FramebufferExtent{.width = width, .height = height};
            framebufferExtentReconciliationPending_ = false;
        }
        break;
    }
    default:
        break;
    }
}

void WindowResizeCoalescer::CompleteEventPump() noexcept {
    if (eventPumpGeneration_ != std::numeric_limits<std::uint64_t>::max()) {
        ++eventPumpGeneration_;
    }
}

auto WindowResizeCoalescer::TakeReadyExtent(Clock::time_point now) noexcept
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

bool WindowResizeCoalescer::NeedsFramebufferExtentReconciliation() const noexcept {
    return framebufferExtentReconciliationPending_;
}

void WindowResizeCoalescer::ConfirmFramebufferExtentReconciled() noexcept {
    framebufferExtentReconciliationPending_ = false;
}

bool WindowResizeCoalescer::IsInteractiveResize() const noexcept {
    return interactiveResize_;
}

bool WindowResizeCoalescer::HasPendingExtent() const noexcept {
    return pendingExtent_.has_value();
}

auto WindowResizeCoalescer::EventPumpGeneration() const noexcept -> std::uint64_t {
    return eventPumpGeneration_;
}

} // namespace duct::app
