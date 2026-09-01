#pragma once

#include <cstdint>

namespace duct::platform {

/// Controls whether native presentation is permitted during window creation.
/// Deferred windows remain hidden until the first successful Window::Show call.
enum class WindowInitialVisibility : std::uint8_t {
    Visible,
    Deferred,
};

/// Controls whether showing a hidden window also requests input activation.
enum class WindowShowActivation : std::uint8_t {
    NoActivate,
    Activate,
};

/// Rendering-surface capability required when the native window is created.
/// This is backend-neutral so Platform never depends on RHI backend types.
enum class WindowSurfaceIntent : std::uint8_t {
    NativeHandleOnly,
    VulkanSurface,
};

/// Controls how a top-level native window participates in task switching UI.
enum class WindowTaskbarMode : std::uint8_t {
    Normal,
    Utility,
};

/// Controls whether a window participates in native pointer hit-testing.
/// Passthrough affects pointer input only; keyboard/IME ownership remains unchanged.
enum class WindowPointerInputMode : std::uint8_t {
    Normal,
    Passthrough,
};

/// Controls whether a window reports absolute pointer positions or continuous relative motion.
/// Relative hides the cursor, confines it to the window, and keeps reporting motion at the window
/// and desktop edges. Pointer events carry no absolute position while it is active.
enum class WindowRelativePointerMode : std::uint8_t {
    Absolute,
    Relative,
};

/// Immutable process-global pointer policy selected when Platform is created.
enum class PointerRoutingPolicy : std::uint8_t {
    SingleWindowDefault,
    CrossWindowDrag,
};

/// Outcome of a process-global pointer-capture update.
/// A focus change or a button release is an expected race while native windows are created or
/// retired during a drag; callers must retry on a later frame instead of treating either as a
/// platform failure.
enum class PointerCaptureUpdateOutcome : std::uint8_t {
    Applied,
    DeferredFocusChanged,
    DeferredButtonReleased,
};

/// Virtual-desktop position in native logical coordinates. Negative coordinates are valid.
struct WindowLogicalPosition {
    std::int32_t x = 0;
    std::int32_t y = 0;

    auto operator==(const WindowLogicalPosition&) const noexcept -> bool = default;
};

} // namespace duct::platform
