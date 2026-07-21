#include "engine/platform/sdl3/window_sdl3_internal.h"

#if defined(_WIN32)

#include "engine/core/log/log.h"
#include "engine/platform/sdl3/resize_event_policy_sdl3_internal.h"
#include "engine/platform/win32/window_chrome_win32.h"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <mutex>
#include <string>

namespace duct::platform {

namespace {

constexpr log::Category kLogCategory{"Platform"};
constexpr int kRoundedChromeCornerRadius = 16;
constexpr wchar_t kInteractiveResizeOverlayClass[] = L"Duct.InteractiveResizeOverlay";
constexpr UINT_PTR kInteractiveResizeOverlayRetireTimer = 0x44554354;
constexpr UINT kInteractiveResizeOverlayRetireDelayMs = 80;
[[nodiscard]] auto RectWidth(const RECT& rect) noexcept -> int {
    return rect.right - rect.left;
}

[[nodiscard]] auto RectHeight(const RECT& rect) noexcept -> int {
    return rect.bottom - rect.top;
}

[[nodiscard]] auto GetMonitorInfoForWindow(HWND hwnd, MONITORINFO& monitorInfo) noexcept -> bool {
    HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    monitorInfo = {};
    monitorInfo.cbSize = sizeof(MONITORINFO);
    return GetMonitorInfoW(monitor, &monitorInfo) != FALSE;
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

    win32::ApplyMaximizedWorkArea(monitorInfo.rcMonitor, monitorInfo.rcWork, minMax);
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

auto Window::Impl::RegisterInteractiveResizeOverlayClass() noexcept -> bool {
    static std::once_flag registrationFlag;
    static bool registered = false;
    std::call_once(registrationFlag, [] {
        WNDCLASSEXW windowClass{};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.lpfnWndProc = &Window::Impl::InteractiveResizeOverlayWndProc;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        windowClass.lpszClassName = kInteractiveResizeOverlayClass;
        registered =
            RegisterClassExW(&windowClass) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    });
    return registered;
}

void Window::Impl::RefreshChromeMetrics() noexcept {
    win32::RefreshChromeMetrics(hwnd_, chromeCapabilities_);
}

auto Window::Impl::ApplyDwmCustomFrame() -> Result<void> {
    return win32::ApplyDwmCustomFrame(hwnd_, hitTestProvider_, chromeCapabilities_);
}

auto Window::Impl::MaximizeOrRestoreWin32CustomChrome() -> Result<void> {
    if (hwnd_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "Custom chrome has no HWND",
                                 duct::ErrorSubsystem::Platform);
    }

    const bool maximized = IsZoomed(hwnd_) != FALSE;
    const bool changed = maximized ? SDL_RestoreWindow(window_) : SDL_MaximizeWindow(window_);
    if (!changed) {
        return Result<void>::Err(
            ErrorCode::PlatformFailure,
            std::string(maximized ? "SDL_RestoreWindow failed: " : "SDL_MaximizeWindow failed: ") +
                SDL_GetError(),
            duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto Window::Impl::IsWin32CustomChromeMaximized() const noexcept -> bool {
    return hwnd_ != nullptr && IsZoomed(hwnd_) != FALSE;
}

auto Window::Impl::GetWin32CustomChromePlacement() const -> Result<WindowPlacement> {
    if (hwnd_ == nullptr) {
        return Result<WindowPlacement>::Err(ErrorCode::InvalidData, "Custom chrome has no HWND",
                                            duct::ErrorSubsystem::Platform);
    }
    WINDOWPLACEMENT nativePlacement{};
    nativePlacement.length = sizeof(nativePlacement);
    if (!GetWindowPlacement(hwnd_, &nativePlacement)) {
        const DWORD nativeCode = GetLastError();
        return Result<WindowPlacement>::Err(
            win32::MakeWin32Error("GetWindowPlacement", nativeCode));
    }
    const RECT& restored = nativePlacement.rcNormalPosition;
    return Result<WindowPlacement>::Ok(WindowPlacement{
        .x = restored.left,
        .y = restored.top,
        .width = static_cast<std::uint32_t>(std::max(RectWidth(restored), 0)),
        .height = static_cast<std::uint32_t>(std::max(RectHeight(restored), 0)),
        .maximized = IsZoomed(hwnd_) != FALSE,
    });
}

auto Window::Impl::SetWin32CustomChromePlacement(const WindowPlacement& placement) -> Result<void> {
    if (hwnd_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "Custom chrome has no HWND",
                                 duct::ErrorSubsystem::Platform);
    }
    WINDOWPLACEMENT nativePlacement{};
    nativePlacement.length = sizeof(nativePlacement);
    if (!GetWindowPlacement(hwnd_, &nativePlacement)) {
        const DWORD nativeCode = GetLastError();
        return Result<void>::Err(win32::MakeWin32Error("GetWindowPlacement", nativeCode));
    }
    nativePlacement.flags = 0;
    nativePlacement.showCmd = placement.maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
    nativePlacement.rcNormalPosition = RECT{
        .left = placement.x,
        .top = placement.y,
        .right = placement.x + static_cast<LONG>(placement.width),
        .bottom = placement.y + static_cast<LONG>(placement.height),
    };
    if (!SetWindowPlacement(hwnd_, &nativePlacement)) {
        const DWORD nativeCode = GetLastError();
        return Result<void>::Err(win32::MakeWin32Error("SetWindowPlacement", nativeCode));
    }
    return Result<void>::Ok();
}

void Window::Impl::NormalizeWin32CustomChromePlacement() noexcept {
    if (hwnd_ == nullptr ||
        sizeConstraints_.workAreaPolicy != WindowWorkAreaPolicy::KeepAccessible ||
        IsWin32CustomChromeMaximized()) {
        return;
    }

    RECT windowRect{};
    MONITORINFO monitorInfo{};
    if (!GetWindowRect(hwnd_, &windowRect) || !GetMonitorInfoForWindow(hwnd_, monitorInfo)) {
        return;
    }

    const RECT& work = monitorInfo.rcWork;
    const int width = RectWidth(windowRect);
    const int height = RectHeight(windowRect);
    const int workWidth = RectWidth(work);
    const int workHeight = RectHeight(work);
    const UINT dpi = win32::DpiForWindowOrDefault(hwnd_);
    const int accessibleTitle =
        std::min(win32::ScaleLogicalToPhysical(
                     static_cast<int>(sizeConstraints_.accessibleTitleBarHeight), dpi),
                 std::max(height, 1));
    const int accessibleHorizontal =
        std::min(win32::ScaleLogicalToPhysical(
                     static_cast<int>(sizeConstraints_.accessibleHorizontalSpan), dpi),
                 std::max(width, 1));

    int x = windowRect.left;
    int y = windowRect.top;
    const int workLeft = static_cast<int>(work.left);
    const int workTop = static_cast<int>(work.top);
    const int workRight = static_cast<int>(work.right);
    const int workBottom = static_cast<int>(work.bottom);
    x = width <= workWidth ? std::clamp(x, workLeft, workRight - width)
                           : std::clamp(x, workLeft - width + accessibleHorizontal,
                                        workRight - accessibleHorizontal);
    y = height <= workHeight ? std::clamp(y, workTop, workBottom - height)
                             : std::clamp(y, workTop, workBottom - accessibleTitle);

    if (x != windowRect.left || y != windowRect.top) {
        (void)SetWindowPos(hwnd_, nullptr, x, y, width, height,
                           SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }
}

void Window::Impl::PushInteractiveResizeEvent(bool begin) noexcept {
    if (interactiveResizeEventType_ < SDL_EVENT_USER || window_ == nullptr) {
        return;
    }
    if (begin == interactiveResizeActive_) {
        return;
    }
    interactiveResizeActive_ = begin;
    const SDL_WindowID windowId = SDL_GetWindowID(window_);
    if (windowId == 0) {
        return;
    }
    SDL_Event event{};
    event.user.type = interactiveResizeEventType_;
    event.user.windowID = windowId;
    event.user.code = static_cast<Sint32>(begin ? detail::SdlResizeUserEventCode::InteractiveBegin
                                                : detail::SdlResizeUserEventCode::InteractiveEnd);
    if (!SDL_PushEvent(&event)) {
        interactiveResizeActive_ = !begin;
    }
}

auto Window::Impl::BeginWin32InteractiveResizeOverlay() noexcept -> bool {
    if (hwnd_ == nullptr || !RegisterInteractiveResizeOverlayClass()) {
        return false;
    }

    KillTimer(hwnd_, kInteractiveResizeOverlayRetireTimer);
    DestroyWin32InteractiveResizeOverlay();

    RECT client{};
    if (!GetClientRect(hwnd_, &client)) {
        return false;
    }
    const int width = RectWidth(client);
    const int height = RectHeight(client);
    if (width <= 0 || height <= 0) {
        return false;
    }

    interactiveResizeOverlayHwnd_ =
        CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, kInteractiveResizeOverlayClass, L"",
                        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0, width, height, hwnd_,
                        nullptr, GetModuleHandleW(nullptr), this);
    if (interactiveResizeOverlayHwnd_ == nullptr) {
        DestroyWin32InteractiveResizeOverlay();
        return false;
    }

    SetWindowPos(interactiveResizeOverlayHwnd_, HWND_TOP, 0, 0, width, height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    RedrawWindow(interactiveResizeOverlayHwnd_, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    return true;
}

void Window::Impl::ResizeWin32InteractiveResizeOverlay() noexcept {
    if (interactiveResizeOverlayHwnd_ == nullptr || hwnd_ == nullptr) {
        return;
    }
    RECT client{};
    if (!GetClientRect(hwnd_, &client)) {
        return;
    }
    const int width = RectWidth(client);
    const int height = RectHeight(client);
    if (width <= 0 || height <= 0) {
        return;
    }
    SetWindowPos(interactiveResizeOverlayHwnd_, HWND_TOP, 0, 0, width, height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    RedrawWindow(interactiveResizeOverlayHwnd_, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
}

void Window::Impl::RetireWin32InteractiveResizeOverlay() noexcept {
    if (hwnd_ == nullptr || interactiveResizeOverlayHwnd_ == nullptr) {
        DestroyWin32InteractiveResizeOverlay();
        return;
    }
    if (SetTimer(hwnd_, kInteractiveResizeOverlayRetireTimer,
                 kInteractiveResizeOverlayRetireDelayMs, nullptr) == 0) {
        DestroyWin32InteractiveResizeOverlay();
    }
}

void Window::Impl::DestroyWin32InteractiveResizeOverlay() noexcept {
    if (interactiveResizeOverlayHwnd_ != nullptr) {
        DestroyWindow(interactiveResizeOverlayHwnd_);
        interactiveResizeOverlayHwnd_ = nullptr;
    }
}

void Window::Impl::PaintWin32InteractiveResizeOverlay(HWND overlayHwnd) noexcept {
    PAINTSTRUCT paint{};
    HDC targetDc = BeginPaint(overlayHwnd, &paint);
    if (targetDc == nullptr) {
        return;
    }

    RECT client{};
    GetClientRect(overlayHwnd, &client);
    HBRUSH background =
        CreateSolidBrush(RGB(kInteractiveResizeBackground.r, kInteractiveResizeBackground.g,
                             kInteractiveResizeBackground.b));
    if (background != nullptr) {
        FillRect(targetDc, &client, background);
        DeleteObject(background);
    }

    const UINT dpi = win32::DpiForWindowOrDefault(hwnd_);
    const int fontHeight =
        -win32::ScaleLogicalToPhysical(static_cast<int>(kInteractiveResizeLabelLogicalSize), dpi);
    HFONT labelFont = CreateFontW(fontHeight, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    HGDIOBJ previousFont = labelFont == nullptr ? nullptr : SelectObject(targetDc, labelFont);
    SetBkMode(targetDc, TRANSPARENT);
    SetTextColor(targetDc, RGB(kInteractiveResizeLabelColor.r, kInteractiveResizeLabelColor.g,
                               kInteractiveResizeLabelColor.b));
    DrawTextW(targetDc, kInteractiveResizeLabelWide, -1, &client,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    if (previousFont != nullptr) {
        SelectObject(targetDc, previousFont);
    }
    if (labelFont != nullptr) {
        DeleteObject(labelFont);
    }
    EndPaint(overlayHwnd, &paint);
}

LRESULT CALLBACK Window::Impl::InteractiveResizeOverlayWndProc(HWND hwnd, UINT message,
                                                               WPARAM wParam, LPARAM lParam) {
    auto* impl = reinterpret_cast<Window::Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        impl = static_cast<Window::Impl*>(create->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(impl));
    }
    if (message == WM_NCHITTEST) {
        return HTTRANSPARENT;
    }
    if (message == WM_ERASEBKGND) {
        return 1;
    }
    if (message == WM_PAINT && impl != nullptr) {
        impl->PaintWin32InteractiveResizeOverlay(hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

auto Window::Impl::HitTestFromProvider(SIZE providerExtent, int xProvider,
                                       int yProvider) const noexcept -> LRESULT {
    return win32::HitTestFromProvider(hitTestProvider_, providerExtent, xProvider, yProvider);
}

LRESULT CALLBACK Window::Impl::WindowWndProc(HWND hwnd, UINT message, WPARAM wParam,
                                             LPARAM lParam) {
    auto* impl = static_cast<Window::Impl*>(GetPropW(hwnd, win32::kDuctWindowImplProp));
    if (impl == nullptr || impl->originalWndProc_ == nullptr) {
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    if (message == WM_NCHITTEST && impl->pointerInputMode_ == WindowPointerInputMode::Passthrough) {
        return HTTRANSPARENT;
    }
    if (impl->chromeMode_ != WindowChromeMode::CustomEditorChrome) {
        return CallWindowProcW(impl->originalWndProc_, hwnd, message, wParam, lParam);
    }

    if (message == WM_NCHITTEST) {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (!ScreenToClient(hwnd, &point)) {
            return HTCLIENT;
        }
        RECT client{};
        int providerWidth = 0;
        int providerHeight = 0;
        if (!GetClientRect(hwnd, &client) ||
            !SDL_GetWindowSize(impl->window_, &providerWidth, &providerHeight)) {
            return HTCLIENT;
        }
        const auto providerPoint = win32::MapClientPointToProviderCoordinates(
            point, SIZE{.cx = client.right - client.left, .cy = client.bottom - client.top},
            SIZE{.cx = providerWidth, .cy = providerHeight});
        if (!providerPoint.has_value()) {
            return HTCLIENT;
        }
        const LRESULT hitTest = impl->HitTestFromProvider(
            SIZE{.cx = providerWidth, .cy = providerHeight}, providerPoint->x, providerPoint->y);
        if (IsZoomed(hwnd) && IsResizeHitTest(hitTest)) {
            return HTCLIENT;
        }
        return hitTest;
    }

    if (impl->clientDrawnMaximizeButtonDown_ && message == WM_NCLBUTTONUP &&
        wParam != HTMAXBUTTON) {
        impl->clientDrawnMaximizeButtonDown_ = false;
        return 0;
    }

    const win32::Win32MaximizeMessageDecision maximizeMessage =
        win32::ResolveClientDrawnMaximizeMessage(impl->hitTestProvider_, message, wParam);
    switch (maximizeMessage.action) {
    case win32::Win32MaximizeMessageAction::Hover: {
        TRACKMOUSEEVENT tracking{};
        tracking.cbSize = sizeof(tracking);
        tracking.dwFlags = TME_LEAVE | TME_NONCLIENT;
        tracking.hwndTrack = hwnd;
        tracking.dwHoverTime = HOVER_DEFAULT;
        (void)TrackMouseEvent(&tracking);
        return 0;
    }
    case win32::Win32MaximizeMessageAction::Press:
        impl->clientDrawnMaximizeButtonDown_ = true;
        return 0;
    case win32::Win32MaximizeMessageAction::Release: {
        const bool wasPressed = impl->clientDrawnMaximizeButtonDown_;
        impl->clientDrawnMaximizeButtonDown_ = false;
        if (!wasPressed) {
            return 0;
        }
        break;
    }
    case win32::Win32MaximizeMessageAction::Leave:
        impl->clientDrawnMaximizeButtonDown_ = false;
        return 0;
    case win32::Win32MaximizeMessageAction::Forward:
        break;
    }

    switch (message) {
    case WM_SIZING:
        if (!impl->interactiveResizeActive_) {
            (void)impl->BeginWin32InteractiveResizeOverlay();
            impl->PushInteractiveResizeEvent(true);
        }
        break;
    case WM_EXITSIZEMOVE:
        impl->NormalizeWin32CustomChromePlacement();
        if (impl->interactiveResizeActive_) {
            impl->PushInteractiveResizeEvent(false);
            impl->RetireWin32InteractiveResizeOverlay();
        }
        break;
    case WM_NCCALCSIZE:
        if (wParam != FALSE) {
            auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
            WINDOWPLACEMENT placement{};
            placement.length = sizeof(placement);
            if (GetWindowPlacement(hwnd, &placement) && placement.showCmd == SW_SHOWMAXIMIZED) {
                MONITORINFO monitorInfo{};
                if (GetMonitorInfoForWindow(hwnd, monitorInfo)) {
                    params->rgrc[0] = monitorInfo.rcWork;
                    return 0;
                }
            }
        }
        return CallWindowProcW(impl->originalWndProc_, hwnd, message, wParam, lParam);
    case WM_NCACTIVATE:
        return TRUE;
    case WM_NCPAINT:
        return 0;
    case WM_SIZE: {
        const LRESULT result =
            CallWindowProcW(impl->originalWndProc_, hwnd, message, wParam, lParam);
        ApplyRoundedWindowRegion(hwnd);
        impl->ResizeWin32InteractiveResizeOverlay();
        return result;
    }
    case WM_WINDOWPOSCHANGED:
        impl->ResizeWin32InteractiveResizeOverlay();
        break;
    case WM_TIMER:
        if (wParam == kInteractiveResizeOverlayRetireTimer) {
            KillTimer(hwnd, kInteractiveResizeOverlayRetireTimer);
            impl->DestroyWin32InteractiveResizeOverlay();
            return 0;
        }
        break;
    case WM_GETMINMAXINFO: {
        (void)CallWindowProcW(impl->originalWndProc_, hwnd, message, wParam, lParam);
        auto* minMax = reinterpret_cast<MINMAXINFO*>(lParam);
        const UINT dpi = win32::DpiForWindowOrDefault(hwnd);
        minMax->ptMinTrackSize.x = win32::ScaleLogicalToPhysical(
            static_cast<int>(impl->sizeConstraints_.minimumWidth), dpi);
        minMax->ptMinTrackSize.y = win32::ScaleLogicalToPhysical(
            static_cast<int>(impl->sizeConstraints_.minimumHeight), dpi);
        ApplyMaximizedWorkArea(hwnd, *minMax);
        return 0;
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
    case WM_NCLBUTTONUP:
        switch (win32::ResolveCaptionButtonCommand(wParam)) {
        case win32::Win32CaptionButtonCommand::Minimize:
            ShowWindow(hwnd, SW_MINIMIZE);
            return 0;
        case win32::Win32CaptionButtonCommand::MaximizeOrRestore:
            return CallWindowProcW(impl->originalWndProc_, hwnd, WM_SYSCOMMAND,
                                   IsZoomed(hwnd) ? SC_RESTORE : SC_MAXIMIZE, lParam);
        case win32::Win32CaptionButtonCommand::Close:
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return 0;
        case win32::Win32CaptionButtonCommand::None:
            break;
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

auto Window::Impl::EnsureWin32WindowSubclass() -> Result<void> {
    if (win32Subclassed_) {
        if (hwnd_ == nullptr || originalWndProc_ == nullptr ||
            GetPropW(hwnd_, win32::kDuctWindowImplProp) != this) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Win32 window subclass state is inconsistent",
                                     ErrorSubsystem::Platform);
        }
        SetLastError(ERROR_SUCCESS);
        const LONG_PTR currentProc = GetWindowLongPtrW(hwnd_, GWLP_WNDPROC);
        const DWORD currentProcError = GetLastError();
        if (currentProc == 0 && currentProcError != ERROR_SUCCESS) {
            return Result<void>::Err(
                win32::MakeWin32Error("GetWindowLongPtrW(GWLP_WNDPROC)", currentProcError));
        }
        if (currentProc != reinterpret_cast<LONG_PTR>(&Window::Impl::WindowWndProc)) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Another Win32 subclass replaced the Duct window procedure",
                                     ErrorSubsystem::Platform);
        }
        return Result<void>::Ok();
    }
    if (hwnd_ == nullptr) {
        auto hwndResult = win32::ResolveWindowHwnd(window_);
        if (hwndResult.IsErr()) {
            return Result<void>::Err(std::move(hwndResult).TakeError());
        }
        hwnd_ = hwndResult.Unwrap();
    }

    if (GetPropW(hwnd_, win32::kDuctWindowImplProp) != nullptr) {
        hwnd_ = nullptr;
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "Win32 window already has a Duct subclass owner",
                                 ErrorSubsystem::Platform);
    }

    SetLastError(ERROR_SUCCESS);
    const LONG_PTR currentProc = GetWindowLongPtrW(hwnd_, GWLP_WNDPROC);
    const DWORD currentProcError = GetLastError();
    if (currentProc == 0 && currentProcError != ERROR_SUCCESS) {
        hwnd_ = nullptr;
        return Result<void>::Err(
            win32::MakeWin32Error("GetWindowLongPtrW(GWLP_WNDPROC)", currentProcError));
    }
    if (currentProc == 0) {
        hwnd_ = nullptr;
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Win32 window has no callable window procedure",
                                 ErrorSubsystem::Platform);
    }
    originalWndProc_ = reinterpret_cast<WNDPROC>(currentProc);

    // Publish the complete callback state before installing the procedure so any synchronous
    // message can always forward to SDL's original WndProc.
    if (!SetPropW(hwnd_, win32::kDuctWindowImplProp, this)) {
        const DWORD nativeCode = GetLastError();
        originalWndProc_ = nullptr;
        hwnd_ = nullptr;
        return Result<void>::Err(win32::MakeWin32Error("SetPropW", nativeCode));
    }

    SetLastError(ERROR_SUCCESS);
    const LONG_PTR previousProc = SetWindowLongPtrW(
        hwnd_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Window::Impl::WindowWndProc));
    const DWORD subclassError = GetLastError();
    if (previousProc == 0 && subclassError != ERROR_SUCCESS) {
        Error error = win32::MakeWin32Error("SetWindowLongPtrW", subclassError);
        SetLastError(ERROR_SUCCESS);
        if (RemovePropW(hwnd_, win32::kDuctWindowImplProp) == nullptr &&
            GetLastError() != ERROR_SUCCESS) {
            error = std::move(error).WithRelated(
                win32::MakeWin32Error("RemovePropW(rollback)", GetLastError()));
        }
        originalWndProc_ = nullptr;
        hwnd_ = nullptr;
        return Result<void>::Err(std::move(error));
    }
    originalWndProc_ = reinterpret_cast<WNDPROC>(previousProc);
    win32Subclassed_ = true;
    return Result<void>::Ok();
}

auto Window::Impl::ReleaseWin32WindowSubclass() -> Result<void> {
    if (!win32Subclassed_) {
        hwnd_ = nullptr;
        originalWndProc_ = nullptr;
        return Result<void>::Ok();
    }
    if (hwnd_ == nullptr || originalWndProc_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Win32 window subclass state is incomplete",
                                 ErrorSubsystem::Platform);
    }
    if (GetPropW(hwnd_, win32::kDuctWindowImplProp) != this) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Win32 window subclass property ownership changed",
                                 ErrorSubsystem::Platform);
    }
    SetLastError(ERROR_SUCCESS);
    const LONG_PTR currentProc = GetWindowLongPtrW(hwnd_, GWLP_WNDPROC);
    const DWORD currentProcError = GetLastError();
    if (currentProc == 0 && currentProcError != ERROR_SUCCESS) {
        return Result<void>::Err(
            win32::MakeWin32Error("GetWindowLongPtrW(GWLP_WNDPROC)", currentProcError));
    }
    if (currentProc != reinterpret_cast<LONG_PTR>(&Window::Impl::WindowWndProc)) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Another Win32 subclass replaced the Duct window procedure",
                                 ErrorSubsystem::Platform);
    }
    SetLastError(ERROR_SUCCESS);
    const LONG_PTR previousProc =
        SetWindowLongPtrW(hwnd_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(originalWndProc_));
    const DWORD restoreError = GetLastError();
    if (previousProc == 0 && restoreError != ERROR_SUCCESS) {
        return Result<void>::Err(win32::MakeWin32Error("SetWindowLongPtrW(restore)", restoreError));
    }

    SetLastError(ERROR_SUCCESS);
    const HANDLE removedOwner = RemovePropW(hwnd_, win32::kDuctWindowImplProp);
    const DWORD removeError = GetLastError();
    win32Subclassed_ = false;
    originalWndProc_ = nullptr;
    hwnd_ = nullptr;
    if (removedOwner == nullptr) {
        if (removeError != ERROR_SUCCESS) {
            return Result<void>::Err(win32::MakeWin32Error("RemovePropW", removeError));
        }
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Win32 window subclass property disappeared during release",
                                 ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

void Window::Impl::AbandonWin32WindowSubclass() noexcept {
    if (hwnd_ != nullptr) {
        if (win32Subclassed_ && originalWndProc_ != nullptr &&
            GetWindowLongPtrW(hwnd_, GWLP_WNDPROC) ==
                reinterpret_cast<LONG_PTR>(&Window::Impl::WindowWndProc)) {
            (void)SetWindowLongPtrW(hwnd_, GWLP_WNDPROC,
                                    reinterpret_cast<LONG_PTR>(originalWndProc_));
        }
        // Keep the callback state published until our WndProc is no longer installed. A
        // synchronous teardown message must still be able to forward to SDL's original proc.
        (void)RemovePropW(hwnd_, win32::kDuctWindowImplProp);
    }
    win32Subclassed_ = false;
    originalWndProc_ = nullptr;
    hwnd_ = nullptr;
}

auto Window::Impl::SetWin32PointerInputMode(WindowPointerInputMode mode) -> Result<void> {
    if (mode == WindowPointerInputMode::Passthrough) {
        auto subclass = EnsureWin32WindowSubclass();
        if (subclass.IsErr()) {
            return subclass;
        }
        pointerInputMode_ = mode;
        return Result<void>::Ok();
    }
    if (mode != WindowPointerInputMode::Normal) {
        return Result<void>::Err(ErrorCode::InvalidData, "Unknown window pointer-input mode",
                                 ErrorSubsystem::Platform);
    }

    if (chromeMode_ == WindowChromeMode::NativeDecorated) {
        auto release = ReleaseWin32WindowSubclass();
        if (release.IsErr()) {
            return release;
        }
    }
    pointerInputMode_ = mode;
    return Result<void>::Ok();
}

auto Window::Impl::EnableWin32CustomChrome() -> Result<void> {
    auto subclass = EnsureWin32WindowSubclass();
    if (subclass.IsErr()) {
        return subclass;
    }
    chromeCapabilities_.nativeHandleAvailable = true;

    if (!win32::RequiredOverlappedStylePresent(hwnd_)) {
        if (pointerInputMode_ == WindowPointerInputMode::Normal) {
            auto release = ReleaseWin32WindowSubclass();
            if (release.IsErr()) {
                DUCT_LOG_ERROR_OBJECT(kLogCategory, release.GetError());
            }
        }
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CustomEditorChrome requires standard overlapped window style bits",
            duct::ErrorSubsystem::Platform);
    }

    if (!originalWindowBorderedCaptured_) {
        originalWindowBordered_ = (SDL_GetWindowFlags(window_) & SDL_WINDOW_BORDERLESS) == 0;
        originalWindowBorderedCaptured_ = true;
    }
    SetLastError(ERROR_SUCCESS);
    const LONG_PTR currentStyle = GetWindowLongPtrW(hwnd_, GWL_STYLE);
    const DWORD currentStyleError = GetLastError();
    if (currentStyle == 0 && currentStyleError != ERROR_SUCCESS) {
        DisableWin32CustomChrome();
        return Result<void>::Err(win32::MakeWin32Error("GetWindowLongPtrW", currentStyleError));
    }
    if (!originalWindowStyleCaptured_) {
        originalWindowStyle_ = currentStyle;
        originalWindowStyleCaptured_ = true;
    }

    if (!SDL_SetWindowBordered(window_, false)) {
        DisableWin32CustomChrome();
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_SetWindowBordered(false) failed: ") +
                                     SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }

    SetLastError(ERROR_SUCCESS);
    const LONG_PTR borderlessStyle = GetWindowLongPtrW(hwnd_, GWL_STYLE);
    const DWORD borderlessStyleError = GetLastError();
    if (borderlessStyle == 0 && borderlessStyleError != ERROR_SUCCESS) {
        DisableWin32CustomChrome();
        return Result<void>::Err(win32::MakeWin32Error("GetWindowLongPtrW", borderlessStyleError));
    }

    constexpr LONG_PTR kCustomWindowStyle =
        WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    const LONG_PTR customStyle =
        (borderlessStyle | kCustomWindowStyle) & ~static_cast<LONG_PTR>(WS_CAPTION);
    if (customStyle != borderlessStyle) {
        SetLastError(ERROR_SUCCESS);
        const LONG_PTR previousStyle = SetWindowLongPtrW(hwnd_, GWL_STYLE, customStyle);
        const DWORD previousStyleError = GetLastError();
        if (previousStyle == 0 && previousStyleError != ERROR_SUCCESS) {
            DisableWin32CustomChrome();
            return Result<void>::Err(
                win32::MakeWin32Error("SetWindowLongPtrW(GWL_STYLE)", previousStyleError));
        }
    }

    auto frame = ApplyDwmCustomFrame();
    if (frame.IsErr()) {
        Error error = std::move(frame).TakeError();
        DisableWin32CustomChrome();
        return Result<void>::Err(std::move(error));
    }

    chromeMode_ = WindowChromeMode::CustomEditorChrome;
    chromeCapabilities_.nativeDecorated = false;
    chromeCapabilities_.borderless = false;
    chromeCapabilities_.customEditorChrome = true;
    chromeCapabilities_.stylePreserved = false;
    chromeCapabilities_.snapLayoutHitTest = true;
    chromeCapabilities_.systemMenu = true;
    chromeCapabilities_.clientChromeHitTest = true;
    chromeCapabilities_.maximizeButtonActionOwner = WindowMaximizeButtonActionOwner::Platform;
    chromeCapabilities_.interactiveResizePresentationOwner =
        WindowInteractiveResizePresentationOwner::Platform;
    chromeCapabilities_.diagnostic = "Win32/DWM custom editor chrome active";

    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    ApplyRoundedWindowRegion(hwnd_);
    return Result<void>::Ok();
}

void Window::Impl::DisableWin32CustomChrome() noexcept {
    interactiveResizeActive_ = false;
    if (hwnd_ != nullptr) {
        KillTimer(hwnd_, kInteractiveResizeOverlayRetireTimer);
        DestroyWin32InteractiveResizeOverlay();
        SetWindowRgn(hwnd_, nullptr, TRUE);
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
    clientDrawnMaximizeButtonDown_ = false;
    originalWindowStyle_ = 0;
    originalWindowStyleCaptured_ = false;
    originalWindowBordered_ = true;
    originalWindowBorderedCaptured_ = false;
    if (pointerInputMode_ == WindowPointerInputMode::Normal) {
        auto release = ReleaseWin32WindowSubclass();
        if (release.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(kLogCategory, release.GetError());
        }
    }
}

} // namespace duct::platform

#endif
