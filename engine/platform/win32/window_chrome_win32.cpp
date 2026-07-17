#include "window_chrome_win32.h"

#if defined(_WIN32)

#include <SDL3/SDL.h>

#include <cmath>
#include <string>

namespace duct::platform::win32 {

auto MakeWin32Error(std::string_view operation, DWORD nativeCode, std::source_location location)
    -> Error {
    return Error(ErrorCode::PlatformFailure,
                 std::string(operation) + " failed with Win32 error " + std::to_string(nativeCode),
                 ErrorSubsystem::Platform,
                 NativeErrorCode{.domain = NativeErrorDomain::Win32,
                                 .value = static_cast<std::int64_t>(nativeCode)},
                 location);
}

auto MakeHResultError(std::string_view operation, HRESULT nativeCode, std::source_location location)
    -> Error {
    return Error(ErrorCode::PlatformFailure,
                 std::string(operation) + " failed with HRESULT " +
                     std::to_string(static_cast<std::int64_t>(nativeCode)),
                 ErrorSubsystem::Platform,
                 NativeErrorCode{.domain = NativeErrorDomain::HResult,
                                 .value = static_cast<std::int64_t>(nativeCode)},
                 location);
}

auto DpiForWindowOrDefault(HWND hwnd) noexcept -> UINT {
    const UINT dpi = GetDpiForWindow(hwnd);
    return dpi == 0 ? 96U : dpi;
}

auto ScaleLogicalToPhysical(int value, UINT dpi) noexcept -> int {
    return MulDiv(value, static_cast<int>(dpi), 96);
}

auto ScalePhysicalToLogical(int value, UINT dpi) noexcept -> int {
    return MulDiv(value, 96, static_cast<int>(dpi));
}

auto MapClientPointToProviderCoordinates(POINT clientPoint, SIZE clientExtent,
                                         SIZE providerExtent) noexcept -> std::optional<POINT> {
    if (clientExtent.cx <= 0 || clientExtent.cy <= 0 || providerExtent.cx <= 0 ||
        providerExtent.cy <= 0) {
        return std::nullopt;
    }
    const auto mapAxis = [](LONG value, LONG sourceExtent, LONG destinationExtent) {
        return static_cast<LONG>(
            std::floor(static_cast<double>(value) * static_cast<double>(destinationExtent) /
                       static_cast<double>(sourceExtent)));
    };
    return POINT{.x = mapAxis(clientPoint.x, clientExtent.cx, providerExtent.cx),
                 .y = mapAxis(clientPoint.y, clientExtent.cy, providerExtent.cy)};
}

auto ResolveFallbackHitTest(SIZE providerExtent, int xProvider, int yProvider, int resizeBorder,
                            int titleBarHeight) noexcept -> LRESULT {
    if (providerExtent.cx <= 0 || providerExtent.cy <= 0 || resizeBorder < 0 ||
        titleBarHeight < 0) {
        return HTCLIENT;
    }

    const bool left = xProvider < resizeBorder;
    const bool right = xProvider >= providerExtent.cx - resizeBorder;
    const bool top = yProvider < resizeBorder;
    const bool bottom = yProvider >= providerExtent.cy - resizeBorder;
    if (top && left) {
        return HTTOPLEFT;
    }
    if (top && right) {
        return HTTOPRIGHT;
    }
    if (bottom && left) {
        return HTBOTTOMLEFT;
    }
    if (bottom && right) {
        return HTBOTTOMRIGHT;
    }
    if (left) {
        return HTLEFT;
    }
    if (right) {
        return HTRIGHT;
    }
    if (top) {
        return HTTOP;
    }
    if (bottom) {
        return HTBOTTOM;
    }
    if (yProvider < titleBarHeight) {
        return HTCAPTION;
    }
    return HTCLIENT;
}

namespace {

[[nodiscard]] auto RectContains(const WindowChromeRect& rect, int x, int y) noexcept -> bool {
    return x >= rect.x && y >= rect.y && x < rect.x + rect.width && y < rect.y + rect.height;
}

[[nodiscard]] auto ToWin32HitTest(WindowHitTestRegion region) noexcept -> LRESULT {
    switch (region) {
    case WindowHitTestRegion::Client:
        return HTCLIENT;
    case WindowHitTestRegion::Caption:
        return HTCAPTION;
    case WindowHitTestRegion::ResizeLeft:
        return HTLEFT;
    case WindowHitTestRegion::ResizeRight:
        return HTRIGHT;
    case WindowHitTestRegion::ResizeTop:
        return HTTOP;
    case WindowHitTestRegion::ResizeBottom:
        return HTBOTTOM;
    case WindowHitTestRegion::ResizeTopLeft:
        return HTTOPLEFT;
    case WindowHitTestRegion::ResizeTopRight:
        return HTTOPRIGHT;
    case WindowHitTestRegion::ResizeBottomLeft:
        return HTBOTTOMLEFT;
    case WindowHitTestRegion::ResizeBottomRight:
        return HTBOTTOMRIGHT;
    case WindowHitTestRegion::MinimizeButton:
        return HTMINBUTTON;
    case WindowHitTestRegion::MaximizeButton:
        return HTMAXBUTTON;
    case WindowHitTestRegion::CloseButton:
        return HTCLOSE;
    }
    return HTCLIENT;
}

} // namespace

auto RequiredOverlappedStylePresent(HWND hwnd) noexcept -> bool {
    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    constexpr LONG_PTR kRequiredStyle =
        WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    return (style & kRequiredStyle) == kRequiredStyle;
}

auto ResolveWindowHwnd(SDL_Window* window) -> Result<HWND> {
    SDL_PropertiesID properties = SDL_GetWindowProperties(window);
    if (properties == 0) {
        return Result<HWND>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_GetWindowProperties failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    auto* hwnd = static_cast<HWND>(
        SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (hwnd == nullptr) {
        return Result<HWND>::Err(ErrorCode::InvalidData, "SDL window has no Win32 HWND property",
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<HWND>::Ok(hwnd);
}

void ApplyMaximizedWorkArea(const RECT& monitorRect, const RECT& workRect,
                            MINMAXINFO& minMax) noexcept {
    minMax.ptMaxPosition.x = workRect.left - monitorRect.left;
    minMax.ptMaxPosition.y = workRect.top - monitorRect.top;
    minMax.ptMaxSize.x = std::max(workRect.right - workRect.left, 1L);
    minMax.ptMaxSize.y = std::max(workRect.bottom - workRect.top, 1L);
}

void RefreshChromeMetrics(HWND hwnd, WindowChromeCapabilities& capabilities) noexcept {
    if (hwnd == nullptr) {
        return;
    }

    capabilities.dpi = DpiForWindowOrDefault(hwnd);
    UINT borderThickness = 0;
    const HRESULT borderResult = DwmGetWindowAttribute(hwnd, DWMWA_VISIBLE_FRAME_BORDER_THICKNESS,
                                                       &borderThickness, sizeof(borderThickness));
    if (SUCCEEDED(borderResult)) {
        capabilities.visibleFrameBorderThickness = true;
        capabilities.visibleFrameBorderThicknessPx = borderThickness;
    } else {
        const int frame = GetSystemMetricsForDpi(SM_CYSIZEFRAME, capabilities.dpi);
        const int padded = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, capabilities.dpi);
        capabilities.visibleFrameBorderThicknessPx = static_cast<std::uint32_t>(frame + padded);
        capabilities.visibleFrameBorderThickness = false;
    }
}

auto ResolveCaptionButtonCommand(WPARAM hitTest) noexcept -> Win32CaptionButtonCommand {
    switch (hitTest) {
    case HTMINBUTTON:
        return Win32CaptionButtonCommand::Minimize;
    case HTMAXBUTTON:
        return Win32CaptionButtonCommand::MaximizeOrRestore;
    case HTCLOSE:
        return Win32CaptionButtonCommand::Close;
    default:
        return Win32CaptionButtonCommand::None;
    }
}

auto ResolveClientDrawnMaximizeMessage(const std::optional<WindowHitTestProvider>& provider,
                                       UINT message, WPARAM hitTest) noexcept
    -> Win32MaximizeMessageDecision {
    if (!provider.has_value() ||
        provider->maximizeButtonPaintPolicy != WindowMaximizeButtonPaintPolicy::ClientDrawn) {
        return {};
    }
    if (message == WM_NCMOUSELEAVE) {
        return Win32MaximizeMessageDecision{.action = Win32MaximizeMessageAction::Leave};
    }

    if (hitTest != HTMAXBUTTON) {
        return {};
    }
    switch (message) {
    case WM_NCMOUSEMOVE:
        return Win32MaximizeMessageDecision{
            .action = Win32MaximizeMessageAction::Hover,
        };
    case WM_NCLBUTTONDOWN:
        return Win32MaximizeMessageDecision{
            .action = Win32MaximizeMessageAction::Press,
        };
    case WM_NCLBUTTONUP:
        return Win32MaximizeMessageDecision{
            .action = Win32MaximizeMessageAction::Release,
        };
    default:
        return {};
    }
}

auto ApplyDwmCustomFrame(HWND hwnd, const std::optional<WindowHitTestProvider>& /*provider*/,
                         WindowChromeCapabilities& capabilities) -> Result<void> {
    if (hwnd == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "Custom chrome has no HWND",
                                 duct::ErrorSubsystem::Platform);
    }

    RefreshChromeMetrics(hwnd, capabilities);

    const DWMNCRENDERINGPOLICY nonClientRendering = DWMNCRP_ENABLED;
    (void)DwmSetWindowAttribute(hwnd, DWMWA_NCRENDERING_POLICY, &nonClientRendering,
                                sizeof(nonClientRendering));

    const COLORREF borderColor = DWMWA_COLOR_NONE;
    (void)DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &borderColor, sizeof(borderColor));
    const COLORREF captionColor = RGB(0x11, 0x11, 0x11);
    (void)DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &captionColor, sizeof(captionColor));
    const COLORREF textColor = RGB(0xD6, 0xD6, 0xDB);
    (void)DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR, &textColor, sizeof(textColor));

    const DWM_WINDOW_CORNER_PREFERENCE cornerPreference = DWMWCP_ROUND;
    const bool cornerPreferenceApplied = SUCCEEDED(DwmSetWindowAttribute(
        hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &cornerPreference, sizeof(cornerPreference)));

    const int sideMargin = static_cast<int>(capabilities.visibleFrameBorderThicknessPx);

    MARGINS margins{
        .cxLeftWidth = sideMargin,
        .cxRightWidth = sideMargin,
        .cyTopHeight = sideMargin,
        .cyBottomHeight = sideMargin,
    };
    const HRESULT extendResult = DwmExtendFrameIntoClientArea(hwnd, &margins);
    if (FAILED(extendResult)) {
        return Result<void>::Err(MakeHResultError("DwmExtendFrameIntoClientArea", extendResult));
    }

    capabilities.dwmFrameExtension = true;
    capabilities.dwmCornerPreference = cornerPreferenceApplied;
    capabilities.dpiAwareMetrics = true;
    return Result<void>::Ok();
}

auto FallbackHitTest(const std::optional<WindowHitTestProvider>& provider, SIZE providerExtent,
                     int xProvider, int yProvider) noexcept -> LRESULT {
    const int resizeBorder =
        provider.has_value() ? provider->fallbackResizeBorder : kDefaultCustomChromeResizeBorder;
    const int titlebarHeight = provider.has_value() ? provider->fallbackTitleBarHeight
                                                    : kDefaultCustomChromeTitleBarHeight;
    return ResolveFallbackHitTest(providerExtent, xProvider, yProvider, resizeBorder,
                                  titlebarHeight);
}

auto HitTestFromProvider(const std::optional<WindowHitTestProvider>& provider, SIZE providerExtent,
                         int xProvider, int yProvider) noexcept -> LRESULT {
    if (provider.has_value()) {
        for (const auto& region : provider->regions) {
            if (RectContains(region.rect, xProvider, yProvider)) {
                return ToWin32HitTest(region.region);
            }
        }
    }
    return FallbackHitTest(provider, providerExtent, xProvider, yProvider);
}

} // namespace duct::platform::win32

#endif
