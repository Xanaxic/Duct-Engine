#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace duct::platform {

enum class WindowChromeMode : std::uint8_t {
    NativeDecorated = 0,
    // Generic undecorated top-level window. This mode owns no editor hit-test
    // policy and is suitable for engine integrations such as Dear ImGui
    // secondary platform windows.
    Borderless,
    CustomEditorChrome,
};

enum class WindowWorkAreaPolicy : std::uint8_t {
    None = 0,
    KeepAccessible,
};

// Product-owned logical-pixel constraints. Platform backends convert these to
// native pixels at the window's current DPI.
struct WindowSizeConstraints {
    std::uint32_t minimumWidth = 320;
    std::uint32_t minimumHeight = 200;
    WindowWorkAreaPolicy workAreaPolicy = WindowWorkAreaPolicy::None;
    std::uint32_t accessibleTitleBarHeight = 32;
    std::uint32_t accessibleHorizontalSpan = 64;

    auto operator==(const WindowSizeConstraints&) const noexcept -> bool = default;
};

enum class WindowHitTestRegion : std::uint8_t {
    Client = 0,
    Caption,
    ResizeLeft,
    ResizeRight,
    ResizeTop,
    ResizeBottom,
    ResizeTopLeft,
    ResizeTopRight,
    ResizeBottomLeft,
    ResizeBottomRight,
    MinimizeButton,
    MaximizeButton,
    CloseButton,
};

struct WindowChromeRect {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
};

struct WindowHitTestRect {
    WindowHitTestRegion region = WindowHitTestRegion::Client;
    WindowChromeRect rect{};
};

enum class WindowMaximizeButtonPaintPolicy : std::uint8_t {
    PlatformRendered = 0,
    ClientDrawn,
};

enum class WindowMaximizeButtonActionOwner : std::uint8_t {
    Client = 0,
    Platform,
};

enum class WindowInteractiveResizePresentationOwner : std::uint8_t {
    ProductUi = 0,
    Platform,
};

struct WindowChromeColor {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 255;
};

inline constexpr WindowChromeColor kInteractiveResizeBackground{19, 19, 18, 255};
inline constexpr WindowChromeColor kInteractiveResizeLabelColor{214, 214, 210, 255};
inline constexpr float kInteractiveResizeLabelLogicalSize = 16.0F;
inline constexpr const char* kInteractiveResizeLabel = "Resizing...";
inline constexpr const wchar_t* kInteractiveResizeLabelWide = L"Resizing...";

struct WindowHitTestProvider {
    std::vector<WindowHitTestRect> regions{};
    std::int32_t fallbackTitleBarHeight = 32;
    std::int32_t fallbackResizeBorder = 6;
    WindowMaximizeButtonPaintPolicy maximizeButtonPaintPolicy =
        WindowMaximizeButtonPaintPolicy::PlatformRendered;
};

struct WindowChromeCapabilities {
    bool nativeDecorated = true;
    bool borderless = false;
    bool customEditorChrome = false;
    bool nativeHandleAvailable = false;
    bool stylePreserved = false;
    bool dwmFrameExtension = false;
    bool dwmCornerPreference = false;
    bool visibleFrameBorderThickness = false;
    bool snapLayoutHitTest = false;
    bool systemMenu = false;
    bool dpiAwareMetrics = false;
    bool clientChromeHitTest = false;
    WindowMaximizeButtonActionOwner maximizeButtonActionOwner =
        WindowMaximizeButtonActionOwner::Platform;
    WindowInteractiveResizePresentationOwner interactiveResizePresentationOwner =
        WindowInteractiveResizePresentationOwner::Platform;
    std::uint32_t dpi = 96;
    std::uint32_t visibleFrameBorderThicknessPx = 0;
    std::string videoDriver{};
    std::string diagnostic{};
};

struct WindowPlacement {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool maximized = false;
};

} // namespace duct::platform
