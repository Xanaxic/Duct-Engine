#include "engine/ui/dgui/dgui_dock_host.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_dock_runtime.h"

#include <exception>

namespace duct::dgui {

DguiDockHostScope::~DguiDockHostScope() {
    if (!active_) {
        return;
    }
    auto ended = End();
    if (ended.IsErr()) {
        std::terminate();
    }
}

DguiDockHostScope::DguiDockHostScope(DguiDockHostScope&& other) noexcept
    : runtime_(other.runtime_), host_(other.host_), hostFrameSerial_(other.hostFrameSerial_),
      active_(other.active_) {
    other.runtime_ = nullptr;
    other.host_ = {};
    other.hostFrameSerial_ = 0;
    other.active_ = false;
}

auto DguiDockHostScope::operator=(DguiDockHostScope&& other) noexcept -> DguiDockHostScope& {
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
    host_ = other.host_;
    hostFrameSerial_ = other.hostFrameSerial_;
    active_ = other.active_;
    other.runtime_ = nullptr;
    other.host_ = {};
    other.hostFrameSerial_ = 0;
    other.active_ = false;
    return *this;
}

auto DguiDockHostScope::End() -> Result<void> {
    if (!active_ || runtime_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DguiDockHostScope::End called without an active scope",
                                 ErrorSubsystem::Editor);
    }
    auto ended = runtime_->EndHost(host_, hostFrameSerial_);
    runtime_ = nullptr;
    host_ = {};
    hostFrameSerial_ = 0;
    active_ = false;
    return ended;
}

} // namespace duct::dgui
