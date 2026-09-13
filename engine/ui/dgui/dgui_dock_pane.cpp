#include "engine/ui/dgui/dgui_dock_pane.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_dock_runtime.h"

#include <utility>

namespace duct::dgui {

DockPaneScope::~DockPaneScope() {
    if (active_ && runtime_ != nullptr) {
        runtime_->AbortPane(pane_, hostFrameSerial_);
    }
}

DockPaneScope::DockPaneScope(DockPaneScope&& other) noexcept
    : runtime_(other.runtime_), pane_(other.pane_), hostFrameSerial_(other.hostFrameSerial_),
      result_(other.result_), active_(other.active_) {
    other.runtime_ = nullptr;
    other.pane_ = {};
    other.hostFrameSerial_ = 0;
    other.result_ = {};
    other.active_ = false;
}

auto DockPaneScope::operator=(DockPaneScope&& other) noexcept -> DockPaneScope& {
    if (this == &other) {
        return *this;
    }
    if (active_ && runtime_ != nullptr) {
        runtime_->AbortPane(pane_, hostFrameSerial_);
    }
    runtime_ = other.runtime_;
    pane_ = other.pane_;
    hostFrameSerial_ = other.hostFrameSerial_;
    result_ = other.result_;
    active_ = other.active_;
    other.runtime_ = nullptr;
    other.pane_ = {};
    other.hostFrameSerial_ = 0;
    other.result_ = {};
    other.active_ = false;
    return *this;
}

auto DockPaneScope::End() -> Result<DockPaneResult> {
    if (!active_ || runtime_ == nullptr) {
        return Result<DockPaneResult>::Err(ErrorCode::InvalidState,
                                           "DockPaneScope::End called without an active scope",
                                           ErrorSubsystem::Editor);
    }
    auto ended = runtime_->EndPane(pane_, hostFrameSerial_);
    if (ended.IsOk()) {
        result_ = ended.Unwrap();
    }
    runtime_ = nullptr;
    pane_ = {};
    hostFrameSerial_ = 0;
    active_ = false;
    if (ended.IsErr()) {
        return ended;
    }
    return Result<DockPaneResult>::Ok(result_);
}

} // namespace duct::dgui
