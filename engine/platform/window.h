#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/window_chrome.h"
#include "engine/platform/window_id.h"
#include "engine/platform/window_types.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

namespace duct::platform {

class Platform;

// Axis-aligned rectangle in SDL window/logical coordinates (logical pixels).
// Used for SetTextInputArea to position the IME candidate window.
struct TextInputRect {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
};

enum class CursorShape : std::uint8_t {
    Arrow,
    TextInput,
    Crosshair,
    ResizeAll,
    ResizeNS,
    ResizeEW,
    ResizeNESW,
    ResizeNWSE,
    Hand,
    Wait,
    Progress,
    NotAllowed,
};

/// Result of the irreversible Live -> Retiring lifecycle transition.
///
/// An outer Result error means the transition did not occur. An Ok report means event routing was
/// quarantined and the Window is Retiring even when the best-effort native hide request failed.
struct WindowRetirementBeginReport {
    std::optional<Error> nativeHideFailure;
};

class Window {
  public:
    Window() noexcept;
    Window(Window&& other) noexcept;
    auto operator=(Window&& other) noexcept -> Window&;
    ~Window();

    Window(const Window&) = delete;
    auto operator=(const Window&) -> Window& = delete;

    [[nodiscard]] auto Id() const noexcept -> WindowId;

    auto GetLogicalSize() const -> Result<std::pair<std::uint32_t, std::uint32_t>>;
    auto GetFramebufferSize() const -> Result<std::pair<std::uint32_t, std::uint32_t>>;
    /// Returns the current ratio of framebuffer pixels to window logical coordinates.
    [[nodiscard]] auto GetPixelDensity() const -> Result<float>;
    /// Returns the latest virtual-desktop logical position reported by the window system.
    [[nodiscard]] auto GetPosition() const -> Result<WindowLogicalPosition>;
    /// Requests a virtual-desktop logical position. The window system may constrain or deny it.
    [[nodiscard]] auto SetPosition(WindowLogicalPosition position) -> Result<void>;

    [[nodiscard]] auto Show(WindowShowActivation activation) -> Result<void>;
    [[nodiscard]] auto Hide() -> Result<void>;
    [[nodiscard]] auto Activate() -> Result<void>;
    [[nodiscard]] auto IsVisible() const -> Result<bool>;
    [[nodiscard]] auto IsFocused() const -> Result<bool>;
    [[nodiscard]] auto IsMinimized() const -> Result<bool>;
    [[nodiscard]] auto SetTitle(std::string_view title) -> Result<void>;
    [[nodiscard]] auto SetOpacity(float opacity) -> Result<void>;
    /// Whether the native window composites the framebuffer alpha with the desktop.
    [[nodiscard]] auto HasTransparentFramebuffer() const -> Result<bool>;
    [[nodiscard]] auto SetAlwaysOnTop(bool alwaysOnTop) -> Result<void>;
    [[nodiscard]] auto SetParent(std::optional<WindowId> parent) -> Result<void>;
    [[nodiscard]] auto SetPointerInputMode(WindowPointerInputMode mode) -> Result<void>;
    [[nodiscard]] auto BeginRetirement() -> Result<WindowRetirementBeginReport>;

    // Return the native window handle (SDL_Window*) for backend-private surface creation.
    // This is an opaque pointer — cast to SDL_Window* when using SDL3.
    [[nodiscard]] auto GetNativeHandle() const -> Result<void*>;

    // ── Window chrome / OS window commands ─────────────────────────────────

    [[nodiscard]] auto SetChromeMode(WindowChromeMode mode) -> Result<void>;
    [[nodiscard]] auto SetHitTestProvider(WindowHitTestProvider provider) -> Result<void>;
    [[nodiscard]] auto ClearHitTestProvider() -> Result<void>;
    [[nodiscard]] auto Minimize() -> Result<void>;
    [[nodiscard]] auto MaximizeOrRestore() -> Result<void>;
    [[nodiscard]] auto RequestClose() -> Result<void>;
    [[nodiscard]] auto IsMaximized() const -> Result<bool>;
    [[nodiscard]] auto GetPlacement() const -> Result<WindowPlacement>;
    [[nodiscard]] auto SetPlacement(const WindowPlacement& placement) -> Result<void>;
    [[nodiscard]] auto SetSizeConstraints(const WindowSizeConstraints& constraints) -> Result<void>;
    [[nodiscard]] auto GetChromeCapabilities() const -> Result<WindowChromeCapabilities>;

    // ── Text-input lifecycle ─────────────────────────────────────────────────

    // Enable or disable SDL text input for this window.
    // When enabled, SDL_EVENT_TEXT_INPUT events are delivered.
    // SDL_StartTextInput / SDL_StopTextInput failures are returned as Err.
    [[nodiscard]] auto SetTextInputEnabled(bool enabled) -> Result<void>;

    // Returns whether SDL text input is currently active for this live window.
    // Retiring, stale, and uninitialized leases return Err rather than masquerading as false.
    [[nodiscard]] auto IsTextInputEnabled() const -> Result<bool>;

    // Set the IME candidate-window hint area (in SDL window/logical coordinates).
    // cursorPos is the text cursor position within the rect (also logical).
    // SDL_SetTextInputArea failure is returned as Err.
    [[nodiscard]] auto SetTextInputArea(const TextInputRect& rect, std::int32_t cursorPos)
        -> Result<void>;

    // ── OS cursor ────────────────────────────────────────────────────────────

    // Set the OS cursor shape through this window. Current v0 editor/runtime
    // paths drive SDL's process-current OS cursor from the active/main window.
    // The platform backend owns and caches native cursor objects; SDL failures
    // are returned as Err.
    [[nodiscard]] auto SetCursorShape(CursorShape shape) -> Result<void>;

    // Show or hide SDL's process-current OS cursor through this window. SDL
    // failures are returned as Err.
    [[nodiscard]] auto SetCursorVisible(bool visible) -> Result<void>;

    // ── Relative pointer mode ────────────────────────────────────────────────

    // Enter or leave relative pointer mode for this window. Relative mode hides
    // the cursor and reports continuous motion past the window and desktop
    // edges; mouse events carry no absolute position while it is active.
    //
    // At most one live window may hold relative mode at a time. Platform force
    // releases it on focus loss, window retirement, process quit, event-pump
    // failure, and teardown, so an abnormal exit cannot strand a hidden cursor.
    // Calling with the mode already in effect for this window is a no-op.
    // Backends without the relativePointerMode capability return an explicit
    // unsupported error rather than silently reporting success.
    [[nodiscard]] auto SetRelativePointerMode(WindowRelativePointerMode mode) -> Result<void>;

    // Returns whether this live window currently holds relative pointer mode.
    // Retiring, stale, and uninitialized leases return Err rather than false.
    [[nodiscard]] auto IsRelativePointerModeActive() const -> Result<bool>;

    // ── Display / content scale ──────────────────────────────────────────────

    // Query the current display/content scale for this window.
    // Returns Err if SDL returns 0.0f (meaning the scale could not be determined).
    // Never silently returns 1.0f for an error condition.
    [[nodiscard]] auto GetDisplayScale() const -> Result<float>;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;

    friend class Platform;
    explicit Window(std::unique_ptr<Impl> impl);
};

} // namespace duct::platform
