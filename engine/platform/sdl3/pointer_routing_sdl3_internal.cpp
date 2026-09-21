#include "engine/platform/sdl3/pointer_routing_sdl3_internal.h"

#include "engine/core/log/log.h"

#if defined(_WIN32)
#include "engine/platform/win32/window_chrome_win32.h"

#include <windows.h>
#include <windowsx.h>
#endif

#include <memory>
#include <string_view>
#include <utility>

namespace duct::platform::detail {

namespace {
constexpr log::Category kLogCategory{"Platform"};

[[nodiscard]] auto CaptureHint(const char* name) -> std::optional<std::string> {
    const char* value = SDL_GetHint(name);
    return value != nullptr ? std::optional<std::string>{value} : std::nullopt;
}

[[nodiscard]] auto ApplyBooleanHint(const char* name, const char* value, bool expected,
                                    const char* label) -> Result<void> {
    (void)SDL_SetHint(name, value);
    if (SDL_GetHintBoolean(name, !expected) != expected) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL ") + label +
                                     " policy is overridden and cannot be honored",
                                 ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}
} // namespace

auto SdlPointerRoutingOwnership::Acquire(PointerRoutingPolicy policy)
    -> Result<std::unique_ptr<SdlPointerRoutingOwnership>> {
    auto ownership = std::unique_ptr<SdlPointerRoutingOwnership>(new SdlPointerRoutingOwnership());
    switch (policy) {
    case PointerRoutingPolicy::SingleWindowDefault:
        break;
    case PointerRoutingPolicy::CrossWindowDrag:
        break;
    default:
        return Result<std::unique_ptr<SdlPointerRoutingOwnership>>::Err(
            ErrorCode::InvalidData, "Unknown Platform pointer routing policy",
            ErrorSubsystem::Platform);
    }

    ownership->originalAutoCapture_ = CaptureHint(SDL_HINT_MOUSE_AUTO_CAPTURE);
    ownership->originalFocusClickThrough_ = CaptureHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH);
    ownership->restoresHints_ = true;

    if (policy == PointerRoutingPolicy::SingleWindowDefault) {
        return Result<std::unique_ptr<SdlPointerRoutingOwnership>>::Ok(std::move(ownership));
    }

    auto autoCapture =
        ApplyBooleanHint(SDL_HINT_MOUSE_AUTO_CAPTURE, "0", false, "mouse auto-capture");
    if (autoCapture.IsErr()) {
        return Result<std::unique_ptr<SdlPointerRoutingOwnership>>::Err(
            std::move(autoCapture).TakeError());
    }
    auto clickThrough =
        ApplyBooleanHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1", true, "mouse focus click-through");
    if (clickThrough.IsErr()) {
        return Result<std::unique_ptr<SdlPointerRoutingOwnership>>::Err(
            std::move(clickThrough).TakeError());
    }
    return Result<std::unique_ptr<SdlPointerRoutingOwnership>>::Ok(std::move(ownership));
}

SdlPointerRoutingOwnership::~SdlPointerRoutingOwnership() {
    if (!restoresHints_) {
        return;
    }
    RestoreHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, originalFocusClickThrough_,
                "mouse focus click-through");
    RestoreHint(SDL_HINT_MOUSE_AUTO_CAPTURE, originalAutoCapture_, "mouse auto-capture");
}

void SdlPointerRoutingOwnership::RestoreHint(const char* name,
                                             const std::optional<std::string>& original,
                                             const char* label) noexcept {
    const bool restored =
        original.has_value() ? SDL_SetHint(name, original->c_str()) : SDL_ResetHint(name);
    const char* effective = SDL_GetHint(name);
    const bool effectiveMatches =
        original.has_value() ? effective != nullptr && std::string_view{effective} == *original
                             : effective == nullptr;
    if (!effectiveMatches) {
        DUCT_LOG_ERROR(kLogCategory, "Failed to restore SDL %s policy (setter returned %s): %s",
                       label, restored ? "true" : "false", SDL_GetError());
    }
}

SdlPointerCaptureController::SdlPointerCaptureController(
    SdlPointerCaptureOperations operations) noexcept
    : operations_(operations) {}

void SdlPointerCaptureController::Configure(bool enabled) noexcept {
    enabled_ = enabled;
}

auto SdlPointerCaptureController::Begin(WindowId targetId, SDL_Window* targetWindow,
                                        SDL_Window* mouseFocus, SDL_MouseButtonFlags buttonsDown)
    -> Result<PointerCaptureUpdateOutcome> {
    if (!enabled_) {
        return Result<PointerCaptureUpdateOutcome>::Err(
            ErrorCode::InvalidState, "Cross-window pointer capture is not enabled",
            ErrorSubsystem::Platform);
    }
    if (!targetId.IsValid() || targetWindow == nullptr) {
        return Result<PointerCaptureUpdateOutcome>::Err(
            ErrorCode::InvalidData, "Pointer capture requires a live target window",
            ErrorSubsystem::Platform);
    }
    if (mouseFocus != targetWindow) {
        return Result<PointerCaptureUpdateOutcome>::Ok(
            PointerCaptureUpdateOutcome::DeferredFocusChanged);
    }
    if (buttonsDown == 0) {
        return Result<PointerCaptureUpdateOutcome>::Ok(
            PointerCaptureUpdateOutcome::DeferredButtonReleased);
    }
    if (operations_.captureMouse == nullptr || operations_.getWindowFlags == nullptr ||
        operations_.getMouseFocus == nullptr || operations_.getKeyboardFocus == nullptr ||
        operations_.getError == nullptr) {
        return Result<PointerCaptureUpdateOutcome>::Err(
            ErrorCode::InvalidState, "Pointer capture backend operations are incomplete",
            ErrorSubsystem::Platform);
    }
    // SDL requires keyboard focus even while the pointer still hovers the source window.
    if (operations_.getKeyboardFocus() == nullptr) {
        return Result<PointerCaptureUpdateOutcome>::Ok(
            PointerCaptureUpdateOutcome::DeferredFocusChanged);
    }
    if (targetId_.has_value()) {
        if (*targetId_ != targetId || targetWindow_ != targetWindow) {
            return Result<PointerCaptureUpdateOutcome>::Err(
                ErrorCode::InvalidState, "Pointer capture is already owned by another window",
                ErrorSubsystem::Platform);
        }
        if ((operations_.getWindowFlags(targetWindow_) & SDL_WINDOW_MOUSE_CAPTURE) != 0) {
            buttonsDown_ |= buttonsDown;
            return Result<PointerCaptureUpdateOutcome>::Ok(PointerCaptureUpdateOutcome::Applied);
        }
        // SDL may release native capture independently (for example, after an OS focus change).
        // Clear the stale logical owner before trying to reacquire for the current drag interval.
        targetId_.reset();
        targetWindow_ = nullptr;
        buttonsDown_ = 0;
    }
    if (!operations_.captureMouse(true)) {
        Error captureError = NativeFailure("SDL_CaptureMouse(true)");
        if (operations_.getMouseFocus() != targetWindow ||
            operations_.getKeyboardFocus() == nullptr) {
            return Result<PointerCaptureUpdateOutcome>::Ok(
                PointerCaptureUpdateOutcome::DeferredFocusChanged);
        }
        return Result<PointerCaptureUpdateOutcome>::Err(std::move(captureError));
    }
    if ((operations_.getWindowFlags(targetWindow) & SDL_WINDOW_MOUSE_CAPTURE) == 0) {
        const bool rolledBack = operations_.captureMouse(false);
        std::optional<Error> rollbackError;
        if (!rolledBack) {
            rollbackError.emplace(NativeFailure("SDL_CaptureMouse(false rollback)"));
        }
        const bool captureStillActive =
            (operations_.getWindowFlags(targetWindow) & SDL_WINDOW_MOUSE_CAPTURE) != 0;
        if (rolledBack && !captureStillActive) {
            return Result<PointerCaptureUpdateOutcome>::Ok(
                PointerCaptureUpdateOutcome::DeferredFocusChanged);
        }
        if (captureStillActive) {
            targetId_ = targetId;
            targetWindow_ = targetWindow;
            buttonsDown_ = buttonsDown;
        }
        Error error(
            ErrorCode::PlatformFailure,
            "SDL_CaptureMouse reported success without activating capture on the target window",
            ErrorSubsystem::Platform);
        if (rollbackError.has_value()) {
            error = std::move(error).WithRelated(std::move(*rollbackError));
        }
        return Result<PointerCaptureUpdateOutcome>::Err(std::move(error));
    }
    targetId_ = targetId;
    targetWindow_ = targetWindow;
    buttonsDown_ = buttonsDown;
    return Result<PointerCaptureUpdateOutcome>::Ok(PointerCaptureUpdateOutcome::Applied);
}

auto SdlPointerCaptureController::Release() -> Result<void> {
    if (!targetId_.has_value()) {
        return Result<void>::Ok();
    }
    if (operations_.captureMouse == nullptr || operations_.getWindowFlags == nullptr ||
        operations_.getError == nullptr || targetWindow_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Pointer capture backend state is incomplete",
                                 ErrorSubsystem::Platform);
    }

    const bool released = operations_.captureMouse(false);
    std::optional<Error> releaseError;
    if (!released) {
        releaseError.emplace(NativeFailure("SDL_CaptureMouse(false)"));
    }
    const bool captureStillActive =
        (operations_.getWindowFlags(targetWindow_) & SDL_WINDOW_MOUSE_CAPTURE) != 0;
    if (!captureStillActive) {
        targetId_.reset();
        targetWindow_ = nullptr;
        buttonsDown_ = 0;
    }
    if (releaseError.has_value()) {
        return Result<void>::Err(std::move(*releaseError));
    }
    if (captureStillActive) {
        return Result<void>::Err(
            ErrorCode::PlatformFailure,
            "SDL_CaptureMouse reported success but native capture remained active",
            ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto SdlPointerCaptureController::ReleaseIfOwned(WindowId targetId) -> Result<void> {
    if (!targetId_.has_value() || *targetId_ != targetId) {
        return Result<void>::Ok();
    }
    return Release();
}

auto SdlPointerCaptureController::ObserveButtonDown(WindowId targetId, Uint8 button)
    -> Result<void> {
    if (!targetId_.has_value() || *targetId_ != targetId) {
        return Result<void>::Ok();
    }
    auto mask = ButtonMask(button);
    if (mask.IsErr()) {
        return Result<void>::Err(std::move(mask).TakeError());
    }
    buttonsDown_ |= mask.Unwrap();
    return Result<void>::Ok();
}

auto SdlPointerCaptureController::ObserveButtonUp(WindowId targetId, Uint8 button) -> Result<void> {
    if (!targetId_.has_value() || *targetId_ != targetId) {
        return Result<void>::Ok();
    }
    auto mask = ButtonMask(button);
    if (mask.IsErr()) {
        return Result<void>::Err(std::move(mask).TakeError());
    }
    buttonsDown_ &= ~mask.Unwrap();
    return buttonsDown_ == 0 ? Release() : Result<void>::Ok();
}

auto SdlPointerCaptureController::ObserveFocusLost(WindowId targetId) -> Result<void> {
    return ReleaseIfOwned(targetId);
}

auto SdlPointerCaptureController::ReconcileNativeState(SDL_MouseButtonFlags buttonsDown)
    -> Result<void> {
    if (!targetId_.has_value()) {
        return Result<void>::Ok();
    }
    if (operations_.getWindowFlags == nullptr || targetWindow_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Pointer capture backend state is incomplete",
                                 ErrorSubsystem::Platform);
    }
    if ((operations_.getWindowFlags(targetWindow_) & SDL_WINDOW_MOUSE_CAPTURE) == 0) {
        targetId_.reset();
        targetWindow_ = nullptr;
        buttonsDown_ = 0;
        return Result<void>::Ok();
    }
    buttonsDown_ = buttonsDown;
    return buttonsDown_ == 0 ? Release() : Result<void>::Ok();
}

auto SdlPointerCaptureController::ButtonMask(Uint8 button) -> Result<SDL_MouseButtonFlags> {
    constexpr Uint8 kMouseButtonFlagBits = sizeof(SDL_MouseButtonFlags) * 8U;
    if (button == 0 || button > kMouseButtonFlagBits) {
        return Result<SDL_MouseButtonFlags>::Err(ErrorCode::InvalidData,
                                                 "SDL mouse button is outside the capture mask",
                                                 ErrorSubsystem::Platform);
    }
    return Result<SDL_MouseButtonFlags>::Ok(SDL_BUTTON_MASK(button));
}

auto SdlPointerCaptureController::NativeFailure(const char* operation) const -> Error {
    const char* message = operations_.getError != nullptr ? operations_.getError() : nullptr;
    return Error(ErrorCode::PlatformFailure,
                 std::string(operation) + " failed: " +
                     (message != nullptr && message[0] != '\0' ? message : "unknown SDL error"),
                 ErrorSubsystem::Platform);
}

SdlRelativePointerController::SdlRelativePointerController(
    SdlRelativePointerOperations operations) noexcept
    : operations_(operations) {}

void SdlRelativePointerController::Configure(bool supported) noexcept {
    supported_ = supported;
}

auto SdlRelativePointerController::OperationsComplete() const noexcept -> bool {
    return operations_.setRelativeMouseMode != nullptr &&
           operations_.getRelativeMouseMode != nullptr && operations_.getError != nullptr;
}

void SdlRelativePointerController::CaptureRestorePosition(SDL_Window* targetWindow) noexcept {
    restoreWindowLocalPosition_.reset();
    if (operations_.getGlobalMouseState == nullptr || operations_.getWindowPosition == nullptr) {
        return;
    }
    float globalX = 0.0F;
    float globalY = 0.0F;
    (void)operations_.getGlobalMouseState(&globalX, &globalY);
    int windowX = 0;
    int windowY = 0;
    if (!operations_.getWindowPosition(targetWindow, &windowX, &windowY)) {
        return;
    }
    restoreWindowLocalPosition_ = std::pair<float, float>{globalX - static_cast<float>(windowX),
                                                          globalY - static_cast<float>(windowY)};
}

void SdlRelativePointerController::WarpToRestorePosition() noexcept {
    if (!restoreWindowLocalPosition_.has_value() || targetWindow_ == nullptr ||
        operations_.warpMouseInWindow == nullptr) {
        return;
    }
    // SDL does not restore the pre-relative position on its own; place the cursor back where the
    // gesture started so the user does not lose it after a look.
    operations_.warpMouseInWindow(targetWindow_, restoreWindowLocalPosition_->first,
                                  restoreWindowLocalPosition_->second);
}

auto SdlRelativePointerController::Begin(WindowId targetId, SDL_Window* targetWindow)
    -> Result<void> {
    if (!supported_) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Relative pointer mode is unsupported by the active SDL video driver",
            ErrorSubsystem::Platform);
    }
    if (!targetId.IsValid() || targetWindow == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Relative pointer mode requires a live target window",
                                 ErrorSubsystem::Platform);
    }
    if (!OperationsComplete()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Relative pointer backend operations are incomplete",
                                 ErrorSubsystem::Platform);
    }
    if (targetId_.has_value()) {
        if (*targetId_ != targetId || targetWindow_ != targetWindow) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Relative pointer mode is already owned by another window",
                                     ErrorSubsystem::Platform);
        }
        if (operations_.getRelativeMouseMode(targetWindow_)) {
            return Result<void>::Ok();
        }
        // SDL can drop relative mode on its own (for example after an OS focus change). Clear the
        // stale logical owner before reacquiring for the current gesture.
        targetId_.reset();
        targetWindow_ = nullptr;
        restoreWindowLocalPosition_.reset();
    }

    CaptureRestorePosition(targetWindow);
    if (!operations_.setRelativeMouseMode(targetWindow, true)) {
        restoreWindowLocalPosition_.reset();
        return Result<void>::Err(NativeFailure("SDL_SetWindowRelativeMouseMode(true)"));
    }
    if (!operations_.getRelativeMouseMode(targetWindow)) {
        const bool rolledBack = operations_.setRelativeMouseMode(targetWindow, false);
        Error error(ErrorCode::PlatformFailure,
                    "SDL_SetWindowRelativeMouseMode reported success without activating relative "
                    "mode on the target window",
                    ErrorSubsystem::Platform);
        if (!rolledBack) {
            error = std::move(error).WithRelated(
                NativeFailure("SDL_SetWindowRelativeMouseMode(false rollback)"));
        }
        restoreWindowLocalPosition_.reset();
        return Result<void>::Err(std::move(error));
    }
    targetId_ = targetId;
    targetWindow_ = targetWindow;
    return Result<void>::Ok();
}

auto SdlRelativePointerController::Release() -> Result<void> {
    if (!targetId_.has_value()) {
        return Result<void>::Ok();
    }
    if (!OperationsComplete() || targetWindow_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Relative pointer backend state is incomplete",
                                 ErrorSubsystem::Platform);
    }

    WarpToRestorePosition();
    const bool released = operations_.setRelativeMouseMode(targetWindow_, false);
    std::optional<Error> releaseError;
    if (!released) {
        releaseError.emplace(NativeFailure("SDL_SetWindowRelativeMouseMode(false)"));
    }
    const bool stillActive = operations_.getRelativeMouseMode(targetWindow_);
    if (!stillActive) {
        targetId_.reset();
        targetWindow_ = nullptr;
        restoreWindowLocalPosition_.reset();
    }
    if (releaseError.has_value()) {
        return Result<void>::Err(std::move(*releaseError));
    }
    if (stillActive) {
        return Result<void>::Err(
            ErrorCode::PlatformFailure,
            "SDL_SetWindowRelativeMouseMode reported success but relative mode remained active",
            ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto SdlRelativePointerController::ReleaseIfOwned(WindowId targetId) -> Result<void> {
    if (!targetId_.has_value() || *targetId_ != targetId) {
        return Result<void>::Ok();
    }
    return Release();
}

auto SdlRelativePointerController::ObserveFocusLost(WindowId targetId) -> Result<void> {
    return ReleaseIfOwned(targetId);
}

auto SdlRelativePointerController::ReconcileNativeState() -> Result<void> {
    if (!targetId_.has_value()) {
        return Result<void>::Ok();
    }
    if (!OperationsComplete() || targetWindow_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Relative pointer backend state is incomplete",
                                 ErrorSubsystem::Platform);
    }
    if (!operations_.getRelativeMouseMode(targetWindow_)) {
        targetId_.reset();
        targetWindow_ = nullptr;
        restoreWindowLocalPosition_.reset();
    }
    return Result<void>::Ok();
}

auto SdlRelativePointerController::NativeFailure(const char* operation) const -> Error {
    const char* message = operations_.getError != nullptr ? operations_.getError() : nullptr;
    return Error(ErrorCode::PlatformFailure,
                 std::string(operation) + " failed: " +
                     (message != nullptr && message[0] != '\0' ? message : "unknown SDL error"),
                 ErrorSubsystem::Platform);
}

#if defined(_WIN32)
namespace {

[[nodiscard]] auto FindNextVisibleTopLevelWindowAtPoint(HWND current, POINT point) noexcept
    -> HWND {
    for (HWND candidate = GetWindow(current, GW_HWNDNEXT); candidate != nullptr;
         candidate = GetWindow(candidate, GW_HWNDNEXT)) {
        if (!IsWindowVisible(candidate) || IsIconic(candidate)) {
            continue;
        }
        RECT bounds{};
        if (GetWindowRect(candidate, &bounds) && PtInRect(&bounds, point)) {
            return candidate;
        }
    }
    return nullptr;
}

} // namespace

auto GetWin32HoveredSdlWindow() -> Result<std::optional<SDL_Window*>> {
    POINT point{};
    if (!GetCursorPos(&point)) {
        return Result<std::optional<SDL_Window*>>::Err(
            win32::MakeWin32Error("GetCursorPos", GetLastError()));
    }

    int windowCount = 0;
    std::unique_ptr<SDL_Window*, decltype(&SDL_free)> windows(SDL_GetWindows(&windowCount),
                                                              &SDL_free);
    if (!windows) {
        return Result<std::optional<SDL_Window*>>::Err(
            ErrorCode::PlatformFailure,
            std::string("SDL_GetWindows failed while resolving pointer hover: ") + SDL_GetError(),
            ErrorSubsystem::Platform);
    }

    HWND candidate = WindowFromPoint(point);
    if (candidate != nullptr) {
        candidate = GetAncestor(candidate, GA_ROOT);
    }
    while (candidate != nullptr) {
        SDL_Window* matchedWindow = nullptr;
        for (int index = 0; index < windowCount; ++index) {
            auto hwnd = win32::ResolveWindowHwnd(windows.get()[index]);
            if (hwnd.IsErr()) {
                return Result<std::optional<SDL_Window*>>::Err(
                    std::move(hwnd).TakeError().WithContext(
                        "Could not resolve an SDL window during pointer hover lookup"));
            }
            if (hwnd.Unwrap() == candidate) {
                matchedWindow = windows.get()[index];
                break;
            }
        }
        if (matchedWindow == nullptr) {
            return Result<std::optional<SDL_Window*>>::Ok(std::nullopt);
        }

        const LRESULT hit = SendMessageW(candidate, WM_NCHITTEST, 0, MAKELPARAM(point.x, point.y));
        if (hit != HTTRANSPARENT) {
            return Result<std::optional<SDL_Window*>>::Ok(matchedWindow);
        }
        candidate = FindNextVisibleTopLevelWindowAtPoint(candidate, point);
    }
    return Result<std::optional<SDL_Window*>>::Ok(std::nullopt);
}
#endif

} // namespace duct::platform::detail
