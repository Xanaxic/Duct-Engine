#include "engine/ui/dgui/dgui_dock_pane.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_dock_runtime.h"

#include <exception>
#include <utility>

namespace duct::dgui {

DguiDockPaneScope::~DguiDockPaneScope() {
    if (!active_) {
        return;
    }
    auto ended = End();
    if (ended.IsErr()) {
        std::terminate();
    }
}

DguiDockPaneScope::DguiDockPaneScope(DguiDockPaneScope&& other) noexcept
    : runtime_(other.runtime_), pane_(other.pane_), hostFrameSerial_(other.hostFrameSerial_),
      result_(other.result_), active_(other.active_) {
    other.runtime_ = nullptr;
    other.pane_ = {};
    other.hostFrameSerial_ = 0;
    other.result_ = {};
    other.active_ = false;
}

auto DguiDockPaneScope::operator=(DguiDockPaneScope&& other) noexcept -> DguiDockPaneScope& {
    if (this == &other) {
        return *this;
    }
    if (active_) {
        auto ended = End();
        if (ended.IsErr()) {
            std::terminate();
        }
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

auto DguiDockPaneScope::End() -> Result<DguiDockPaneResult> {
    if (!active_ || runtime_ == nullptr) {
        return Result<DguiDockPaneResult>::Err(
            ErrorCode::InvalidState, "DguiDockPaneScope::End called without an active scope",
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
    return Result<DguiDockPaneResult>::Ok(result_);
}

} // namespace duct::dgui
