#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace duct::platform {

enum class WindowChromeMode : std::uint8_t {
    NativeDecorated = 0,
    CustomEditorChrome,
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

struct WindowHitTestProvider {
    std::vector<WindowHitTestRect> regions{};
    std::int32_t fallbackTitleBarHeight = 32;
    std::int32_t fallbackResizeBorder = 6;
};

struct WindowChromeCapabilities {
    bool nativeDecorated = true;
    bool customEditorChrome = false;
    bool nativeHandleAvailable = false;
    bool stylePreserved = false;
    bool dwmFrameExtension = false;
    bool dwmCornerPreference = false;
    bool visibleFrameBorderThickness = false;
    bool snapLayoutHitTest = false;
    bool systemMenu = false;
    bool dpiAwareMetrics = false;
    std::uint32_t dpi = 96;
    std::uint32_t visibleFrameBorderThicknessPx = 0;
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
