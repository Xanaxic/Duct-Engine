#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/window_id.h"
#include "engine/platform/window_types.h"

#include <SDL3/SDL.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace duct::platform::detail {

/// Snapshots the SDL pointer hints and restores their exact pre-Platform state after SDL teardown.
/// SingleWindowDefault does not change either hint during the live Platform lifetime.
class SdlPointerRoutingOwnership final {
  public:
    [[nodiscard]] static auto Acquire(PointerRoutingPolicy policy)
        -> Result<std::unique_ptr<SdlPointerRoutingOwnership>>;

    ~SdlPointerRoutingOwnership();

    SdlPointerRoutingOwnership(const SdlPointerRoutingOwnership&) = delete;
    auto operator=(const SdlPointerRoutingOwnership&) -> SdlPointerRoutingOwnership& = delete;

  private:
    SdlPointerRoutingOwnership() = default;

    static void RestoreHint(const char* name, const std::optional<std::string>& original,
                            const char* label) noexcept;

    bool restoresHints_ = false;
    std::optional<std::string> originalAutoCapture_;
    std::optional<std::string> originalFocusClickThrough_;
};

/// Small injectable SDL boundary used to prove capture state transitions without requiring real
/// user input in unit tests.
struct SdlPointerCaptureOperations {
    decltype(&SDL_CaptureMouse) captureMouse = &SDL_CaptureMouse;
    decltype(&SDL_GetWindowFlags) getWindowFlags = &SDL_GetWindowFlags;
    decltype(&SDL_GetMouseFocus) getMouseFocus = &SDL_GetMouseFocus;
    decltype(&SDL_GetKeyboardFocus) getKeyboardFocus = &SDL_GetKeyboardFocus;
    decltype(&SDL_GetError) getError = &SDL_GetError;
};

/// Tracks the single process-global capture burst while retaining the typed WindowId guard.
class SdlPointerCaptureController final {
  public:
    explicit SdlPointerCaptureController(SdlPointerCaptureOperations operations = {}) noexcept;

    void Configure(bool enabled) noexcept;

    [[nodiscard]] auto Begin(WindowId targetId, SDL_Window* targetWindow, SDL_Window* mouseFocus,
                             SDL_MouseButtonFlags buttonsDown)
        -> Result<PointerCaptureUpdateOutcome>;
    [[nodiscard]] auto Release() -> Result<void>;
    [[nodiscard]] auto ReleaseIfOwned(WindowId targetId) -> Result<void>;
    [[nodiscard]] auto ObserveButtonDown(WindowId targetId, Uint8 button) -> Result<void>;
    [[nodiscard]] auto ObserveButtonUp(WindowId targetId, Uint8 button) -> Result<void>;
    [[nodiscard]] auto ObserveFocusLost(WindowId targetId) -> Result<void>;
    [[nodiscard]] auto ReconcileNativeState(SDL_MouseButtonFlags buttonsDown) -> Result<void>;

    [[nodiscard]] auto Target() const noexcept -> std::optional<WindowId> { return targetId_; }

  private:
    [[nodiscard]] static auto ButtonMask(Uint8 button) -> Result<SDL_MouseButtonFlags>;
    [[nodiscard]] auto NativeFailure(const char* operation) const -> Error;

    SdlPointerCaptureOperations operations_;
    bool enabled_ = false;
    std::optional<WindowId> targetId_;
    SDL_Window* targetWindow_ = nullptr;
    SDL_MouseButtonFlags buttonsDown_ = 0;
};

/// Small injectable SDL boundary used to prove relative-pointer transitions without requiring a
/// real windowing session in unit tests.
struct SdlRelativePointerOperations {
    decltype(&SDL_SetWindowRelativeMouseMode) setRelativeMouseMode =
        &SDL_SetWindowRelativeMouseMode;
    decltype(&SDL_GetWindowRelativeMouseMode) getRelativeMouseMode =
        &SDL_GetWindowRelativeMouseMode;
    decltype(&SDL_GetGlobalMouseState) getGlobalMouseState = &SDL_GetGlobalMouseState;
    decltype(&SDL_GetWindowPosition) getWindowPosition = &SDL_GetWindowPosition;
    decltype(&SDL_WarpMouseInWindow) warpMouseInWindow = &SDL_WarpMouseInWindow;
    decltype(&SDL_GetError) getError = &SDL_GetError;
};

/// Owns the single process-global relative-pointer interval and the typed WindowId that holds it.
///
/// SDL does not restore the pointer position when relative mode ends, so the controller snapshots
/// the window-local position at Begin() and warps back to it before disabling. Release() is
/// idempotent and safe to call from teardown paths that cannot report failure to a caller.
class SdlRelativePointerController final {
  public:
    explicit SdlRelativePointerController(SdlRelativePointerOperations operations = {}) noexcept;

    void Configure(bool supported) noexcept;
    [[nodiscard]] auto IsSupported() const noexcept -> bool { return supported_; }

    [[nodiscard]] auto Begin(WindowId targetId, SDL_Window* targetWindow) -> Result<void>;
    [[nodiscard]] auto Release() -> Result<void>;
    [[nodiscard]] auto ReleaseIfOwned(WindowId targetId) -> Result<void>;
    [[nodiscard]] auto ObserveFocusLost(WindowId targetId) -> Result<void>;
    [[nodiscard]] auto ReconcileNativeState() -> Result<void>;

    [[nodiscard]] auto Target() const noexcept -> std::optional<WindowId> { return targetId_; }
    [[nodiscard]] auto IsActiveFor(WindowId targetId) const noexcept -> bool {
        return targetId_.has_value() && *targetId_ == targetId;
    }

  private:
    [[nodiscard]] auto NativeFailure(const char* operation) const -> Error;
    [[nodiscard]] auto OperationsComplete() const noexcept -> bool;
    void CaptureRestorePosition(SDL_Window* targetWindow) noexcept;
    void WarpToRestorePosition() noexcept;

    SdlRelativePointerOperations operations_;
    bool supported_ = false;
    std::optional<WindowId> targetId_;
    SDL_Window* targetWindow_ = nullptr;
    std::optional<std::pair<float, float>> restoreWindowLocalPosition_;
};

#if defined(_WIN32)
/// Resolves the Duct-owned SDL window physically under the desktop pointer. Unlike
/// SDL_GetMouseFocus(), this remains a hover query while another window owns mouse capture.
[[nodiscard]] auto GetWin32HoveredSdlWindow() -> Result<std::optional<SDL_Window*>>;
#endif

} // namespace duct::platform::detail
