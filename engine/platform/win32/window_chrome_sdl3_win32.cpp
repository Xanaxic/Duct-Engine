#include "engine/platform/sdl3/window_sdl3_internal.h"

#if defined(_WIN32)

#include "engine/platform/win32/window_chrome_win32.h"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <string>

namespace duct::platform {

namespace {

constexpr int kRoundedChromeCornerRadius = 10;

[[nodiscard]] auto RectWidth(const RECT& rect) noexcept -> int {
    return rect.right - rect.left;
}

[[nodiscard]] auto RectHeight(const RECT& rect) noexcept -> int {
    return rect.bottom - rect.top;
}

[[nodiscard]] auto GetMonitorInfoForWindow(HWND hwnd, MONITORINFO& monitorInfo) noexcept -> bool {
    HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    monitorInfo = MONITORINFO{.cbSize = sizeof(MONITORINFO)};
    return GetMonitorInfoW(monitor, &monitorInfo) != FALSE;
}

[[nodiscard]] auto WorkAreaForWindow(HWND hwnd, RECT& workArea) noexcept -> bool {
    MONITORINFO monitorInfo{};
    if (!GetMonitorInfoForWindow(hwnd, monitorInfo)) {
        return false;
    }
    workArea = monitorInfo.rcWork;
    return true;
}

[[nodiscard]] auto IsResizeHitTest(LRESULT hitTest) noexcept -> bool {
    return hitTest == HTLEFT || hitTest == HTRIGHT || hitTest == HTTOP || hitTest == HTBOTTOM ||
           hitTest == HTTOPLEFT || hitTest == HTTOPRIGHT || hitTest == HTBOTTOMLEFT ||
           hitTest == HTBOTTOMRIGHT;
}

void ApplyMaximizedWorkArea(HWND hwnd, MINMAXINFO& minMax) noexcept {
    MONITORINFO monitorInfo{};
    if (!GetMonitorInfoForWindow(hwnd, monitorInfo)) {
        return;
    }

    const RECT& monitorRect = monitorInfo.rcMonitor;
    const RECT& workRect = monitorInfo.rcWork;
    const UINT dpi = win32::DpiForWindowOrDefault(hwnd);
    const int frameX = GetSystemMetricsForDpi(SM_CXFRAME, dpi) +
                       GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
    const int frameY = GetSystemMetricsForDpi(SM_CYFRAME, dpi) +
                       GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
    const int workWidth = workRect.right - workRect.left;
    const int workHeight = workRect.bottom - workRect.top;

    minMax.ptMaxPosition.x = workRect.left - monitorRect.left + frameX;
    minMax.ptMaxPosition.y = workRect.top - monitorRect.top + frameY;
    minMax.ptMaxSize.x = std::max(workWidth - 2 * frameX, 1);
    minMax.ptMaxSize.y = std::max(workHeight - 2 * frameY, 1);
}

void ApplyRoundedWindowRegion(HWND hwnd) noexcept {
    if (hwnd == nullptr) {
        return;
    }

    if (IsZoomed(hwnd)) {
        SetWindowRgn(hwnd, nullptr, TRUE);
        return;
    }

    RECT client{};
    if (!GetClientRect(hwnd, &client)) {
        return;
    }
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0) {
        return;
    }

    const UINT dpi = win32::DpiForWindowOrDefault(hwnd);
    const int radius = win32::ScaleLogicalToPhysical(kRoundedChromeCornerRadius, dpi);
    HRGN region = CreateRoundRectRgn(0, 0, width + 1, height + 1, radius, radius);
    if (region == nullptr) {
        return;
    }
    if (SetWindowRgn(hwnd, region, TRUE) == 0) {
        DeleteObject(region);
    }
}

} // namespace

void Window::Impl::RefreshChromeMetrics() noexcept {
    win32::RefreshChromeMetrics(hwnd_, chromeCapabilities_);
}

auto Window::Impl::ApplyDwmCustomFrame() -> Result<void> {
    return win32::ApplyDwmCustomFrame(hwnd_, hitTestProvider_, chromeCapabilities_);
}

auto Window::Impl::MaximizeOrRestoreWin32CustomChrome() -> Result<void> {
    if (hwnd_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "Custom chrome has no HWND");
    }

    if (!customChromePseudoMaximized_ && IsZoomed(hwnd_)) {
        ShowWindow(hwnd_, SW_RESTORE);
        ApplyRoundedWindowRegion(hwnd_);
        return Result<void>::Ok();
    }

    if (customChromePseudoMaximized_) {
        const RECT restoreRect = customChromeRestoreRect_;
        customChromePseudoMaximized_ = false;
        if (!SetWindowPos(hwnd_, nullptr, restoreRect.left, restoreRect.top,
                          RectWidth(restoreRect), RectHeight(restoreRect),
                          SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
            return Result<void>::Err(ErrorCode::Unknown,
                                     win32::Win32ErrorMessage("SetWindowPos restore"));
        }
        ApplyRoundedWindowRegion(hwnd_);
        return Result<void>::Ok();
    }

    RECT currentRect{};
    RECT workArea{};
    if (!GetWindowRect(hwnd_, &currentRect)) {
        return Result<void>::Err(ErrorCode::Unknown, win32::Win32ErrorMessage("GetWindowRect"));
    }
    if (!WorkAreaForWindow(hwnd_, workArea)) {
        return Result<void>::Err(ErrorCode::Unknown, win32::Win32ErrorMessage("GetMonitorInfoW"));
    }

    customChromeRestoreRect_ = currentRect;
    customChromePseudoMaximized_ = true;
    if (!SetWindowPos(hwnd_, nullptr, workArea.left, workArea.top, RectWidth(workArea),
                      RectHeight(workArea),
                      SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
        customChromePseudoMaximized_ = false;
        return Result<void>::Err(ErrorCode::Unknown,
                                 win32::Win32ErrorMessage("SetWindowPos maximize"));
    }
    SetWindowRgn(hwnd_, nullptr, TRUE);
    return Result<void>::Ok();
}

auto Window::Impl::IsWin32CustomChromeMaximized() const noexcept -> bool {
    return customChromePseudoMaximized_ || (hwnd_ != nullptr && IsZoomed(hwnd_));
}

auto Window::Impl::FallbackHitTest(int xLogical, int yLogical) const noexcept -> LRESULT {
    return win32::FallbackHitTest(hwnd_, chromeCapabilities_, hitTestProvider_, xLogical, yLogical);
}

auto Window::Impl::HitTestFromProvider(int xLogical, int yLogical) const noexcept -> LRESULT {
    return win32::HitTestFromProvider(hwnd_, chromeCapabilities_, hitTestProvider_, xLogical,
                                      yLogical);
}

LRESULT CALLBACK Window::Impl::ChromeWndProc(HWND hwnd, UINT message, WPARAM wParam,
                                             LPARAM lParam) {
    auto* impl = static_cast<Window::Impl*>(GetPropW(hwnd, win32::kDuctWindowImplProp));
    if (impl == nullptr || impl->originalWndProc_ == nullptr) {
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    if (message == WM_NCHITTEST) {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (!ScreenToClient(hwnd, &point)) {
            return HTCLIENT;
        }
        const UINT dpi = impl->chromeCapabilities_.dpi == 0 ? win32::DpiForWindowOrDefault(hwnd)
                                                            : impl->chromeCapabilities_.dpi;
        const LRESULT hitTest =
            impl->HitTestFromProvider(win32::ScalePhysicalToLogical(point.x, dpi),
                                      win32::ScalePhysicalToLogical(point.y, dpi));
        if (impl->customChromePseudoMaximized_ && IsResizeHitTest(hitTest)) {
            return HTCLIENT;
        }
        return hitTest;
    }

    switch (message) {
    case WM_NCCALCSIZE:
        if (wParam != FALSE) {
            if (IsZoomed(hwnd)) {
                auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
                HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
                MONITORINFO monitorInfo{.cbSize = sizeof(MONITORINFO)};
                if (GetMonitorInfoW(monitor, &monitorInfo)) {
                    params->rgrc[0] = monitorInfo.rcWork;
                }
            }
            return WVR_REDRAW;
        }
        break;
    case WM_NCACTIVATE:
        return TRUE;
    case WM_NCPAINT:
        return 0;
    case WM_SYSCOMMAND: {
        const WPARAM command = wParam & 0xFFF0U;
        if (command == SC_MAXIMIZE ||
            (command == SC_RESTORE && impl->IsWin32CustomChromeMaximized())) {
            (void)impl->MaximizeOrRestoreWin32CustomChrome();
            return 0;
        }
        break;
    }
    case WM_SIZE:
    case WM_WINDOWPOSCHANGED:
        if (impl->customChromePseudoMaximized_) {
            RECT windowRect{};
            RECT workArea{};
            if (!GetWindowRect(hwnd, &windowRect) || !WorkAreaForWindow(hwnd, workArea) ||
                !EqualRect(&windowRect, &workArea)) {
                impl->customChromePseudoMaximized_ = false;
            }
        }
        ApplyRoundedWindowRegion(hwnd);
        break;
    case WM_GETMINMAXINFO: {
        auto* minMax = reinterpret_cast<MINMAXINFO*>(lParam);
        const UINT dpi = win32::DpiForWindowOrDefault(hwnd);
        minMax->ptMinTrackSize.x = win32::ScaleLogicalToPhysical(win32::kMinTrackWidth, dpi);
        minMax->ptMinTrackSize.y = win32::ScaleLogicalToPhysical(win32::kMinTrackHeight, dpi);
        ApplyMaximizedWorkArea(hwnd, *minMax);
        break;
    }
    case WM_NCRBUTTONUP:
        if (wParam == HTCAPTION) {
            HMENU systemMenu = GetSystemMenu(hwnd, FALSE);
            if (systemMenu != nullptr) {
                const int command =
                    TrackPopupMenu(systemMenu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                   GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), 0, hwnd, nullptr);
                if (command != 0) {
                    PostMessageW(hwnd, WM_SYSCOMMAND, static_cast<WPARAM>(command), 0);
                }
            }
            return 0;
        }
        break;
    case WM_NCLBUTTONDBLCLK:
        if (wParam == HTCAPTION) {
            (void)impl->MaximizeOrRestoreWin32CustomChrome();
            return 0;
        }
        break;
    case WM_NCLBUTTONUP:
        if (wParam == HTMINBUTTON) {
            ShowWindow(hwnd, SW_MINIMIZE);
            return 0;
        }
        if (wParam == HTMAXBUTTON) {
            (void)impl->MaximizeOrRestoreWin32CustomChrome();
            return 0;
        }
        if (wParam == HTCLOSE) {
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return 0;
        }
        break;
    case WM_DPICHANGED:
        impl->RefreshChromeMetrics();
        if (lParam != 0) {
            const auto* suggested = reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        (void)impl->ApplyDwmCustomFrame();
        ApplyRoundedWindowRegion(hwnd);
        break;
    default:
        break;
    }

    return CallWindowProcW(impl->originalWndProc_, hwnd, message, wParam, lParam);
}

auto Window::Impl::EnableWin32CustomChrome() -> Result<void> {
    auto hwndResult = win32::ResolveWindowHwnd(window_);
    if (hwndResult.IsErr()) {
        return Result<void>::Err(hwndResult.GetError(), std::string(hwndResult.GetMessage()));
    }
    hwnd_ = hwndResult.Unwrap();
    chromeCapabilities_.nativeHandleAvailable = true;

    if (!win32::RequiredOverlappedStylePresent(hwnd_)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CustomEditorChrome requires standard overlapped window style bits");
    }

    if (!customChromeSubclassed_) {
        SetLastError(ERROR_SUCCESS);
        auto previousProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(
            hwnd_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Window::Impl::ChromeWndProc)));
        if (previousProc == nullptr && GetLastError() != ERROR_SUCCESS) {
            return Result<void>::Err(ErrorCode::Unknown,
                                     win32::Win32ErrorMessage("SetWindowLongPtrW"));
        }
        originalWndProc_ = previousProc;
        if (!SetPropW(hwnd_, win32::kDuctWindowImplProp, this)) {
            SetWindowLongPtrW(hwnd_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(originalWndProc_));
            originalWndProc_ = nullptr;
            return Result<void>::Err(ErrorCode::Unknown, win32::Win32ErrorMessage("SetPropW"));
        }
        customChromeSubclassed_ = true;
    }

    if (!originalWindowBorderedCaptured_) {
        originalWindowBordered_ = (SDL_GetWindowFlags(window_) & SDL_WINDOW_BORDERLESS) == 0;
        originalWindowBorderedCaptured_ = true;
    }
    SetLastError(ERROR_SUCCESS);
    const LONG_PTR currentStyle = GetWindowLongPtrW(hwnd_, GWL_STYLE);
    if (currentStyle == 0 && GetLastError() != ERROR_SUCCESS) {
        DisableWin32CustomChrome();
        return Result<void>::Err(ErrorCode::Unknown, win32::Win32ErrorMessage("GetWindowLongPtrW"));
    }
    if (!originalWindowStyleCaptured_) {
        originalWindowStyle_ = currentStyle;
        originalWindowStyleCaptured_ = true;
    }

    if (!SDL_SetWindowBordered(window_, false)) {
        DisableWin32CustomChrome();
        return Result<void>::Err(ErrorCode::Unknown,
                                 std::string("SDL_SetWindowBordered(false) failed: ") +
                                     SDL_GetError());
    }

    SetLastError(ERROR_SUCCESS);
    const LONG_PTR borderlessStyle = GetWindowLongPtrW(hwnd_, GWL_STYLE);
    if (borderlessStyle == 0 && GetLastError() != ERROR_SUCCESS) {
        DisableWin32CustomChrome();
        return Result<void>::Err(ErrorCode::Unknown, win32::Win32ErrorMessage("GetWindowLongPtrW"));
    }

    constexpr LONG_PTR kCustomWindowStyle =
        WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    const LONG_PTR customStyle =
        (borderlessStyle | kCustomWindowStyle) & ~static_cast<LONG_PTR>(WS_CAPTION);
    if (customStyle != borderlessStyle) {
        SetLastError(ERROR_SUCCESS);
        const LONG_PTR previousStyle = SetWindowLongPtrW(hwnd_, GWL_STYLE, customStyle);
        if (previousStyle == 0 && GetLastError() != ERROR_SUCCESS) {
            DisableWin32CustomChrome();
            return Result<void>::Err(ErrorCode::Unknown,
                                     win32::Win32ErrorMessage("SetWindowLongPtrW(GWL_STYLE)"));
        }
    }

    auto frame = ApplyDwmCustomFrame();
    if (frame.IsErr()) {
        const ErrorCode error = frame.GetError();
        const std::string message{frame.GetMessage()};
        DisableWin32CustomChrome();
        return Result<void>::Err(error, message);
    }

    chromeMode_ = WindowChromeMode::CustomEditorChrome;
    chromeCapabilities_.nativeDecorated = false;
    chromeCapabilities_.customEditorChrome = true;
    chromeCapabilities_.stylePreserved = false;
    chromeCapabilities_.snapLayoutHitTest = true;
    chromeCapabilities_.systemMenu = true;
    chromeCapabilities_.diagnostic = "Win32/DWM custom editor chrome active";

    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    ApplyRoundedWindowRegion(hwnd_);
    return Result<void>::Ok();
}

void Window::Impl::DisableWin32CustomChrome() noexcept {
    if (hwnd_ != nullptr) {
        SetWindowRgn(hwnd_, nullptr, TRUE);
        if (customChromeSubclassed_) {
            RemovePropW(hwnd_, win32::kDuctWindowImplProp);
            if (originalWndProc_ != nullptr) {
                SetWindowLongPtrW(hwnd_, GWLP_WNDPROC,
                                  reinterpret_cast<LONG_PTR>(originalWndProc_));
            }
        }
        if (originalWindowBorderedCaptured_) {
            SDL_SetWindowBordered(window_, originalWindowBordered_);
        }
        if (originalWindowStyleCaptured_) {
            SetWindowLongPtrW(hwnd_, GWL_STYLE, originalWindowStyle_);
        }
        MARGINS margins{0, 0, 0, 0};
        (void)DwmExtendFrameIntoClientArea(hwnd_, &margins);
        SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    customChromeSubclassed_ = false;
    customChromePseudoMaximized_ = false;
    originalWndProc_ = nullptr;
    originalWindowStyle_ = 0;
    originalWindowStyleCaptured_ = false;
    originalWindowBordered_ = true;
    originalWindowBorderedCaptured_ = false;
    hwnd_ = nullptr;
}

} // namespace duct::platform

#endif
