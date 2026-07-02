#include "platform.h"

#include "engine/core/log/log.h"

#include "event.h"
#include "sdl3/sdl3_event_converter.h"
#include "timer.h"
#include "vulkan_surface.h"
#include "window.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <dwmapi.h>
#include <windows.h>
#include <windowsx.h>
#ifdef CreateWindow
#undef CreateWindow
#endif
#ifdef GetMessage
#undef GetMessage
#endif
#ifdef IsMaximized
#undef IsMaximized
#endif
#ifdef IsMinimized
#undef IsMinimized
#endif
#endif

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace duct::platform {

namespace {

constexpr std::size_t kCursorShapeCount = static_cast<std::size_t>(CursorShape::NotAllowed) + 1;
static_assert(kCursorShapeCount == 12, "Update platform cursor tables when CursorShape changes");

constexpr std::array<SDL_SystemCursor, kCursorShapeCount> kSdlSystemCursors = {
    SDL_SYSTEM_CURSOR_DEFAULT,     // Arrow
    SDL_SYSTEM_CURSOR_TEXT,        // TextInput
    SDL_SYSTEM_CURSOR_CROSSHAIR,   // Crosshair
    SDL_SYSTEM_CURSOR_MOVE,        // ResizeAll
    SDL_SYSTEM_CURSOR_NS_RESIZE,   // ResizeNS
    SDL_SYSTEM_CURSOR_EW_RESIZE,   // ResizeEW
    SDL_SYSTEM_CURSOR_NESW_RESIZE, // ResizeNESW
    SDL_SYSTEM_CURSOR_NWSE_RESIZE, // ResizeNWSE
    SDL_SYSTEM_CURSOR_POINTER,     // Hand
    SDL_SYSTEM_CURSOR_WAIT,        // Wait
    SDL_SYSTEM_CURSOR_PROGRESS,    // Progress
    SDL_SYSTEM_CURSOR_NOT_ALLOWED, // NotAllowed
};
static_assert(kSdlSystemCursors.size() == kCursorShapeCount);

[[nodiscard]] auto CursorShapeIndex(CursorShape shape) -> Result<std::size_t> {
    const std::size_t index = static_cast<std::size_t>(shape);
    if (index < kCursorShapeCount) {
        return Result<std::size_t>::Ok(index);
    }
    return Result<std::size_t>::Err(ErrorCode::InvalidData, "Invalid cursor shape");
}

[[nodiscard]] auto ToSdlSystemCursor(CursorShape shape) -> Result<SDL_SystemCursor> {
    auto indexResult = CursorShapeIndex(shape);
    if (indexResult.IsErr()) {
        return Result<SDL_SystemCursor>::Err(indexResult.GetError(),
                                             std::string(indexResult.GetMessage()));
    }
    return Result<SDL_SystemCursor>::Ok(kSdlSystemCursors[indexResult.Unwrap()]);
}

[[nodiscard]] auto IsValidHitTestRegion(WindowHitTestRegion region) noexcept -> bool {
    switch (region) {
    case WindowHitTestRegion::Client:
    case WindowHitTestRegion::Caption:
    case WindowHitTestRegion::ResizeLeft:
    case WindowHitTestRegion::ResizeRight:
    case WindowHitTestRegion::ResizeTop:
    case WindowHitTestRegion::ResizeBottom:
    case WindowHitTestRegion::ResizeTopLeft:
    case WindowHitTestRegion::ResizeTopRight:
    case WindowHitTestRegion::ResizeBottomLeft:
    case WindowHitTestRegion::ResizeBottomRight:
    case WindowHitTestRegion::MinimizeButton:
    case WindowHitTestRegion::MaximizeButton:
    case WindowHitTestRegion::CloseButton:
        return true;
    }
    return false;
}

[[nodiscard]] auto ValidateHitTestProvider(const WindowHitTestProvider& provider) -> Result<void> {
    if (provider.fallbackTitleBarHeight < 0 || provider.fallbackResizeBorder < 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Window hit-test fallback metrics must be non-negative");
    }
    for (const auto& region : provider.regions) {
        if (!IsValidHitTestRegion(region.region)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Window hit-test provider has an invalid region");
        }
        if (region.rect.width < 0 || region.rect.height < 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Window hit-test rect dimensions must be non-negative");
        }
    }
    return Result<void>::Ok();
}

} // namespace

// ── Platform::Impl ──────────────────────────────────────────────

struct Platform::Impl {
    bool shouldQuit_ = false;
    bool sdlInitialized_ = false;
    EventQueue eventQueue_{EventQueue::kDefaultCapacity};
    std::vector<Event> frameEvents_;
};

// ── Platform ────────────────────────────────────────────────────

auto Platform::Create(const PlatformInitDesc& desc) -> Result<Platform> {
    SDL_SetAppMetadata(desc.appName, "0.1.0", "com.duct.engine");

    std::uint32_t flags = SDL_INIT_VIDEO | SDL_INIT_EVENTS;
    if (desc.enableGamepad) {
        flags |= SDL_INIT_GAMEPAD;
    }

    if (!SDL_Init(flags)) {
        return Result<Platform>::Err(ErrorCode::Unknown,
                                     std::string("SDL_Init failed: ") + SDL_GetError());
    }

    auto impl = std::make_unique<Impl>();
    impl->sdlInitialized_ = true;
    return Result<Platform>::Ok(Platform(std::move(impl)));
}

Platform::Platform(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

Platform::Platform(Platform&& other) noexcept : impl_(std::move(other.impl_)) {}

auto Platform::operator=(Platform&& other) noexcept -> Platform& {
    if (this != &other) {
        impl_ = std::move(other.impl_);
    }
    return *this;
}

Platform::~Platform() {
    if (impl_ && impl_->sdlInitialized_) {
        SDL_Quit();
    }
}

auto Platform::CreateWindow(const WindowDesc& desc) -> Result<Window> {
    if (!impl_ || !impl_->sdlInitialized_) {
        return Result<Window>::Err(ErrorCode::Unknown, "Platform not initialized");
    }

    if (desc.width == 0 || desc.height == 0) {
        return Result<Window>::Err(ErrorCode::InvalidData,
                                   "Window width and height must be greater than zero");
    }

    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, desc.title);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER,
                          static_cast<Sint64>(desc.width));
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER,
                          static_cast<Sint64>(desc.height));

    if (desc.resizable) {
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true);
    }
    if (desc.highDpi) {
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN, true);
    }

    // Current runtime surface path is Vulkan; future backends must add explicit surface plumbing.
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN, true);

    SDL_Window* sdlWindow = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);

    if (!sdlWindow) {
        return Result<Window>::Err(ErrorCode::Unknown,
                                   std::string("SDL_CreateWindowWithProperties failed: ") +
                                       SDL_GetError());
    }

    Window window{std::make_unique<Window::Impl>(sdlWindow)};
    if (desc.chromeMode != WindowChromeMode::NativeDecorated) {
        auto chromeMode = window.SetChromeMode(desc.chromeMode);
        if (chromeMode.IsErr()) {
            return Result<Window>::Err(chromeMode.GetError(),
                                       "CreateWindow chrome mode failed: " +
                                           std::string(chromeMode.GetMessage()));
        }
    }
    return Result<Window>::Ok(std::move(window));
}

auto Platform::PollEvents() -> Result<void> {
    if (!impl_)
        return Result<void>::Ok();

    impl_->eventQueue_.Clear();

    // Batch of converted events from one SDL event — reused each iteration.
    std::vector<Event> converted;
    converted.reserve(4);

    std::string firstError;
    bool hadError = false;
    bool queueFull = false;

    SDL_Event sdlEvent;
    while (!queueFull && SDL_PollEvent(&sdlEvent)) {
        converted.clear();
        auto convertResult = sdl3::ConvertEvent(sdlEvent, converted);

        if (convertResult.IsErr()) {
            // Record the first converter error; continue processing other events
            // so that quit/close detection is not missed.
            if (!hadError) {
                hadError = true;
                firstError = std::string(convertResult.GetMessage());
            }
            DUCT_LOG_WARN(log::Category{"Platform"}, "SDL event converter error: %s",
                          std::string(convertResult.GetMessage()).c_str());
            continue;
        }

        for (const Event& event : converted) {
            // Quit/close detection must always happen regardless of push result.
            if (event.type == EventType::Quit || event.type == EventType::WindowClose) {
                impl_->shouldQuit_ = true;
            }

            auto pushResult = impl_->eventQueue_.Push(event);
            if (pushResult.IsErr()) {
                // Queue overflow is an explicit error — stop pushing this frame.
                if (!hadError) {
                    hadError = true;
                    firstError = std::string(pushResult.GetMessage());
                }
                DUCT_LOG_WARN(log::Category{"Platform"}, "Event queue overflow: %s",
                              std::string(pushResult.GetMessage()).c_str());
                queueFull = true;
                break;
            }
        }
    }

    impl_->frameEvents_ = impl_->eventQueue_.Drain();

    if (hadError) {
        return Result<void>::Err(ErrorCode::Unknown, std::move(firstError));
    }
    return Result<void>::Ok();
}

bool Platform::ShouldQuit() const noexcept {
    return impl_ ? impl_->shouldQuit_ : true;
}

const std::vector<Event>& Platform::GetEvents() const noexcept {
    static const std::vector<Event> kEmpty;
    return impl_ ? impl_->frameEvents_ : kEmpty;
}

// ── Window::Impl ────────────────────────────────────────────────

struct Window::Impl {
    SDL_Window* window_ = nullptr;
    std::array<SDL_Cursor*, kCursorShapeCount> cursors_{};
    std::optional<CursorShape> currentCursorShape_;
    std::optional<bool> cursorVisible_;
    WindowChromeMode chromeMode_ = WindowChromeMode::NativeDecorated;
    std::optional<WindowHitTestProvider> hitTestProvider_;
    WindowChromeCapabilities chromeCapabilities_{};

#if defined(_WIN32)
    HWND hwnd_ = nullptr;
    WNDPROC originalWndProc_ = nullptr;
    bool customChromeSubclassed_ = false;
#endif

    explicit Impl(SDL_Window* w);
    ~Impl();

    Impl(const Impl&) = delete;
    auto operator=(const Impl&) -> Impl& = delete;

#if defined(_WIN32)
    [[nodiscard]] auto EnableWin32CustomChrome() -> Result<void>;
    void DisableWin32CustomChrome() noexcept;
    void RefreshChromeMetrics() noexcept;
    [[nodiscard]] auto ApplyDwmCustomFrame() -> Result<void>;
    [[nodiscard]] auto FallbackHitTest(int xLogical, int yLogical) const noexcept -> LRESULT;
    [[nodiscard]] auto HitTestFromProvider(int xLogical, int yLogical) const noexcept -> LRESULT;
    static LRESULT CALLBACK ChromeWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
#endif
};

#if defined(_WIN32)
namespace {

constexpr wchar_t kDuctWindowImplProp[] = L"Duct.WindowImpl";
constexpr int kDefaultCustomChromeTitleBarHeight = 32;
constexpr int kDefaultCustomChromeResizeBorder = 6;
constexpr int kMinTrackWidth = 320;
constexpr int kMinTrackHeight = 200;

[[nodiscard]] auto Win32ErrorMessage(std::string_view operation) -> std::string {
    const DWORD error = GetLastError();
    return std::string(operation) + " failed with Win32 error " + std::to_string(error);
}

[[nodiscard]] auto DpiForWindowOrDefault(HWND hwnd) noexcept -> UINT {
    const UINT dpi = GetDpiForWindow(hwnd);
    return dpi == 0 ? 96U : dpi;
}

[[nodiscard]] auto ScaleLogicalToPhysical(int value, UINT dpi) noexcept -> int {
    return MulDiv(value, static_cast<int>(dpi), 96);
}

[[nodiscard]] auto ScalePhysicalToLogical(int value, UINT dpi) noexcept -> int {
    return MulDiv(value, 96, static_cast<int>(dpi));
}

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

[[nodiscard]] auto RequiredOverlappedStylePresent(HWND hwnd) noexcept -> bool {
    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    constexpr LONG_PTR kRequiredStyle =
        WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    return (style & kRequiredStyle) == kRequiredStyle;
}

[[nodiscard]] auto ResolveWindowHwnd(SDL_Window* window) -> Result<HWND> {
    SDL_PropertiesID properties = SDL_GetWindowProperties(window);
    if (properties == 0) {
        return Result<HWND>::Err(ErrorCode::Unknown,
                                 std::string("SDL_GetWindowProperties failed: ") + SDL_GetError());
    }
    auto* hwnd = static_cast<HWND>(
        SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (hwnd == nullptr) {
        return Result<HWND>::Err(ErrorCode::InvalidData, "SDL window has no Win32 HWND property");
    }
    return Result<HWND>::Ok(hwnd);
}

} // namespace

void Window::Impl::RefreshChromeMetrics() noexcept {
    if (hwnd_ == nullptr) {
        return;
    }

    chromeCapabilities_.dpi = DpiForWindowOrDefault(hwnd_);
    UINT borderThickness = 0;
    const HRESULT borderResult = DwmGetWindowAttribute(hwnd_, DWMWA_VISIBLE_FRAME_BORDER_THICKNESS,
                                                       &borderThickness, sizeof(borderThickness));
    if (SUCCEEDED(borderResult)) {
        chromeCapabilities_.visibleFrameBorderThickness = true;
        chromeCapabilities_.visibleFrameBorderThicknessPx = borderThickness;
    } else {
        const int frame = GetSystemMetricsForDpi(SM_CYSIZEFRAME, chromeCapabilities_.dpi);
        const int padded = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, chromeCapabilities_.dpi);
        chromeCapabilities_.visibleFrameBorderThicknessPx =
            static_cast<std::uint32_t>(frame + padded);
        chromeCapabilities_.visibleFrameBorderThickness = false;
    }
}

[[nodiscard]] auto Window::Impl::ApplyDwmCustomFrame() -> Result<void> {
    if (hwnd_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "Custom chrome has no HWND");
    }

    RefreshChromeMetrics();

    const DWMNCRENDERINGPOLICY nonClientRendering = DWMNCRP_ENABLED;
    (void)DwmSetWindowAttribute(hwnd_, DWMWA_NCRENDERING_POLICY, &nonClientRendering,
                                sizeof(nonClientRendering));

    bool cornerPreferenceApplied = false;
#if defined(DWMWA_WINDOW_CORNER_PREFERENCE) && defined(DWMWCP_ROUND)
    const DWM_WINDOW_CORNER_PREFERENCE cornerPreference = DWMWCP_ROUND;
    cornerPreferenceApplied = SUCCEEDED(DwmSetWindowAttribute(
        hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &cornerPreference, sizeof(cornerPreference)));
#endif

    const auto& provider = hitTestProvider_;
    const int titlebarHeight = provider.has_value() ? provider->fallbackTitleBarHeight
                                                    : kDefaultCustomChromeTitleBarHeight;
    const int topMargin = ScaleLogicalToPhysical(titlebarHeight, chromeCapabilities_.dpi) +
                          static_cast<int>(chromeCapabilities_.visibleFrameBorderThicknessPx);
    const int sideMargin = static_cast<int>(chromeCapabilities_.visibleFrameBorderThicknessPx);

    MARGINS margins{
        .cxLeftWidth = sideMargin,
        .cxRightWidth = sideMargin,
        .cyTopHeight = topMargin,
        .cyBottomHeight = sideMargin,
    };
    const HRESULT extendResult = DwmExtendFrameIntoClientArea(hwnd_, &margins);
    if (FAILED(extendResult)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DwmExtendFrameIntoClientArea failed for custom chrome");
    }

    chromeCapabilities_.dwmFrameExtension = true;
    chromeCapabilities_.dwmCornerPreference = cornerPreferenceApplied;
    chromeCapabilities_.dpiAwareMetrics = true;
    return Result<void>::Ok();
}

[[nodiscard]] auto Window::Impl::FallbackHitTest(int xLogical, int yLogical) const noexcept
    -> LRESULT {
    RECT client{};
    if (!GetClientRect(hwnd_, &client)) {
        return HTCLIENT;
    }

    const UINT dpi =
        chromeCapabilities_.dpi == 0 ? DpiForWindowOrDefault(hwnd_) : chromeCapabilities_.dpi;
    const int widthLogical = ScalePhysicalToLogical(client.right - client.left, dpi);
    const int heightLogical = ScalePhysicalToLogical(client.bottom - client.top, dpi);
    const auto& provider = hitTestProvider_;
    const int resizeBorder =
        provider.has_value() ? provider->fallbackResizeBorder : kDefaultCustomChromeResizeBorder;
    const int titlebarHeight = provider.has_value() ? provider->fallbackTitleBarHeight
                                                    : kDefaultCustomChromeTitleBarHeight;

    const bool left = xLogical < resizeBorder;
    const bool right = xLogical >= widthLogical - resizeBorder;
    const bool top = yLogical < resizeBorder;
    const bool bottom = yLogical >= heightLogical - resizeBorder;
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
    if (yLogical < titlebarHeight) {
        return HTCAPTION;
    }
    return HTCLIENT;
}

[[nodiscard]] auto Window::Impl::HitTestFromProvider(int xLogical, int yLogical) const noexcept
    -> LRESULT {
    if (hitTestProvider_.has_value()) {
        for (const auto& region : hitTestProvider_->regions) {
            if (RectContains(region.rect, xLogical, yLogical)) {
                return ToWin32HitTest(region.region);
            }
        }
    }
    return FallbackHitTest(xLogical, yLogical);
}

LRESULT CALLBACK Window::Impl::ChromeWndProc(HWND hwnd, UINT message, WPARAM wParam,
                                             LPARAM lParam) {
    auto* impl = static_cast<Window::Impl*>(GetPropW(hwnd, kDuctWindowImplProp));
    if (impl == nullptr || impl->originalWndProc_ == nullptr) {
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    if (message == WM_NCHITTEST) {
        LRESULT dwmHitTest = 0;
        if (DwmDefWindowProc(hwnd, message, wParam, lParam, &dwmHitTest)) {
            return dwmHitTest;
        }

        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (!ScreenToClient(hwnd, &point)) {
            return HTCLIENT;
        }
        const UINT dpi = impl->chromeCapabilities_.dpi == 0 ? DpiForWindowOrDefault(hwnd)
                                                            : impl->chromeCapabilities_.dpi;
        return impl->HitTestFromProvider(ScalePhysicalToLogical(point.x, dpi),
                                         ScalePhysicalToLogical(point.y, dpi));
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
            return 0;
        }
        break;
    case WM_GETMINMAXINFO: {
        auto* minMax = reinterpret_cast<MINMAXINFO*>(lParam);
        const UINT dpi = DpiForWindowOrDefault(hwnd);
        minMax->ptMinTrackSize.x = ScaleLogicalToPhysical(kMinTrackWidth, dpi);
        minMax->ptMinTrackSize.y = ScaleLogicalToPhysical(kMinTrackHeight, dpi);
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
    case WM_NCLBUTTONUP:
        if (wParam == HTMINBUTTON) {
            ShowWindow(hwnd, SW_MINIMIZE);
            return 0;
        }
        if (wParam == HTMAXBUTTON) {
            ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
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
        break;
    default:
        break;
    }

    return CallWindowProcW(impl->originalWndProc_, hwnd, message, wParam, lParam);
}

[[nodiscard]] auto Window::Impl::EnableWin32CustomChrome() -> Result<void> {
    auto hwndResult = ResolveWindowHwnd(window_);
    if (hwndResult.IsErr()) {
        return Result<void>::Err(hwndResult.GetError(), std::string(hwndResult.GetMessage()));
    }
    hwnd_ = hwndResult.Unwrap();
    chromeCapabilities_.nativeHandleAvailable = true;

    if (!RequiredOverlappedStylePresent(hwnd_)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CustomEditorChrome requires standard overlapped window style bits");
    }

    if (!customChromeSubclassed_) {
        SetLastError(ERROR_SUCCESS);
        auto previousProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(
            hwnd_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Window::Impl::ChromeWndProc)));
        if (previousProc == nullptr && GetLastError() != ERROR_SUCCESS) {
            return Result<void>::Err(ErrorCode::Unknown, Win32ErrorMessage("SetWindowLongPtrW"));
        }
        originalWndProc_ = previousProc;
        if (!SetPropW(hwnd_, kDuctWindowImplProp, this)) {
            SetWindowLongPtrW(hwnd_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(originalWndProc_));
            originalWndProc_ = nullptr;
            return Result<void>::Err(ErrorCode::Unknown, Win32ErrorMessage("SetPropW"));
        }
        customChromeSubclassed_ = true;
    }

    auto frame = ApplyDwmCustomFrame();
    if (frame.IsErr()) {
        const ErrorCode error = frame.GetError();
        const std::string message{frame.GetMessage()};
        DisableWin32CustomChrome();
        return Result<void>::Err(error, message);
    }

    chromeMode_ = WindowChromeMode::CustomEditorChrome;
    chromeCapabilities_.nativeDecorated = true;
    chromeCapabilities_.customEditorChrome = true;
    chromeCapabilities_.stylePreserved = true;
    chromeCapabilities_.snapLayoutHitTest = true;
    chromeCapabilities_.systemMenu = true;
    chromeCapabilities_.diagnostic = "Win32/DWM custom editor chrome active";

    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    return Result<void>::Ok();
}

void Window::Impl::DisableWin32CustomChrome() noexcept {
    if (hwnd_ != nullptr && customChromeSubclassed_) {
        RemovePropW(hwnd_, kDuctWindowImplProp);
        if (originalWndProc_ != nullptr) {
            SetWindowLongPtrW(hwnd_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(originalWndProc_));
        }
        MARGINS margins{0, 0, 0, 0};
        (void)DwmExtendFrameIntoClientArea(hwnd_, &margins);
        SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    customChromeSubclassed_ = false;
    originalWndProc_ = nullptr;
    hwnd_ = nullptr;
}
#endif

Window::Impl::Impl(SDL_Window* w) : window_(w) {}

Window::Impl::~Impl() {
#if defined(_WIN32)
    DisableWin32CustomChrome();
#endif
    for (SDL_Cursor* cursor : cursors_) {
        if (cursor != nullptr) {
            SDL_DestroyCursor(cursor);
        }
    }
    if (window_) {
        SDL_DestroyWindow(window_);
    }
}

// ── Window ──────────────────────────────────────────────────────

Window::Window() noexcept = default;

Window::Window(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

Window::Window(Window&& other) noexcept : impl_(std::move(other.impl_)) {}

auto Window::operator=(Window&& other) noexcept -> Window& {
    if (this != &other) {
        impl_ = std::move(other.impl_);
    }
    return *this;
}

Window::~Window() = default;

auto Window::GetLogicalSize() const -> Result<std::pair<std::uint32_t, std::uint32_t>> {
    if (!impl_ || !impl_->window_) {
        return Result<std::pair<std::uint32_t, std::uint32_t>>::Err(ErrorCode::InvalidData,
                                                                    "Window is not initialized");
    }
    int w = 0;
    int h = 0;
    SDL_GetWindowSize(impl_->window_, &w, &h);
    return Result<std::pair<std::uint32_t, std::uint32_t>>::Ok(
        {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h)});
}

auto Window::GetFramebufferSize() const -> Result<std::pair<std::uint32_t, std::uint32_t>> {
    if (!impl_ || !impl_->window_) {
        return Result<std::pair<std::uint32_t, std::uint32_t>>::Err(ErrorCode::InvalidData,
                                                                    "Window is not initialized");
    }
    int w = 0;
    int h = 0;
    SDL_GetWindowSizeInPixels(impl_->window_, &w, &h);
    return Result<std::pair<std::uint32_t, std::uint32_t>>::Ok(
        {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h)});
}

bool Window::IsMinimized() const noexcept {
    if (!impl_ || !impl_->window_)
        return false;
    return (SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_MINIMIZED) != 0;
}

auto Window::GetNativeHandle() const -> Result<void*> {
    if (!impl_ || !impl_->window_) {
        return Result<void*>::Err(ErrorCode::InvalidData, "Window has no native handle");
    }
    return Result<void*>::Ok(static_cast<void*>(impl_->window_));
}

// ── Window chrome / OS window commands ───────────────────────────

auto Window::SetChromeMode(WindowChromeMode mode) -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Window is not initialized");
    }
    if (mode == impl_->chromeMode_) {
        return Result<void>::Ok();
    }
    if (mode == WindowChromeMode::NativeDecorated) {
        impl_->hitTestProvider_.reset();
#if defined(_WIN32)
        impl_->DisableWin32CustomChrome();
#endif
        impl_->chromeMode_ = WindowChromeMode::NativeDecorated;
        impl_->chromeCapabilities_ = WindowChromeCapabilities{
            .nativeDecorated = true,
            .nativeHandleAvailable = true,
            .diagnostic = "Native decorated SDL3 window",
        };
        return Result<void>::Ok();
    }
    if (mode != WindowChromeMode::CustomEditorChrome) {
        return Result<void>::Err(ErrorCode::InvalidData, "Unsupported window chrome mode");
    }
#if defined(_WIN32)
    return impl_->EnableWin32CustomChrome();
#else
    return Result<void>::Err(
        ErrorCode::InvalidData,
        "CustomEditorChrome is unsupported by this platform backend without native chrome support");
#endif
}

auto Window::SetHitTestProvider(WindowHitTestProvider provider) -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Window is not initialized");
    }
    auto validation = ValidateHitTestProvider(provider);
    if (validation.IsErr()) {
        return validation;
    }
    if (impl_->chromeMode_ != WindowChromeMode::CustomEditorChrome) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetHitTestProvider requires CustomEditorChrome mode");
    }
    impl_->hitTestProvider_ = std::move(provider);
#if defined(_WIN32)
    auto frame = impl_->ApplyDwmCustomFrame();
    if (frame.IsErr()) {
        return frame;
    }
#endif
    return Result<void>::Ok();
}

auto Window::ClearHitTestProvider() -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Window is not initialized");
    }
    impl_->hitTestProvider_.reset();
#if defined(_WIN32)
    if (impl_->chromeMode_ == WindowChromeMode::CustomEditorChrome) {
        auto frame = impl_->ApplyDwmCustomFrame();
        if (frame.IsErr()) {
            return frame;
        }
    }
#endif
    return Result<void>::Ok();
}

auto Window::Minimize() -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Window is not initialized");
    }
    if (!SDL_MinimizeWindow(impl_->window_)) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 std::string("SDL_MinimizeWindow failed: ") + SDL_GetError());
    }
    return Result<void>::Ok();
}

auto Window::MaximizeOrRestore() -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Window is not initialized");
    }
    const bool maximized = (SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_MAXIMIZED) != 0;
    const bool result =
        maximized ? SDL_RestoreWindow(impl_->window_) : SDL_MaximizeWindow(impl_->window_);
    if (!result) {
        return Result<void>::Err(
            ErrorCode::Unknown,
            std::string(maximized ? "SDL_RestoreWindow failed: " : "SDL_MaximizeWindow failed: ") +
                SDL_GetError());
    }
    return Result<void>::Ok();
}

auto Window::RequestClose() -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Window is not initialized");
    }
#if defined(_WIN32)
    if (impl_->hwnd_ != nullptr || impl_->chromeMode_ == WindowChromeMode::CustomEditorChrome) {
        if (impl_->hwnd_ == nullptr) {
            auto hwndResult = ResolveWindowHwnd(impl_->window_);
            if (hwndResult.IsErr()) {
                return Result<void>::Err(hwndResult.GetError(),
                                         std::string(hwndResult.GetMessage()));
            }
            impl_->hwnd_ = hwndResult.Unwrap();
        }
        if (!PostMessageW(impl_->hwnd_, WM_CLOSE, 0, 0)) {
            return Result<void>::Err(ErrorCode::Unknown, Win32ErrorMessage("PostMessageW"));
        }
        return Result<void>::Ok();
    }
#endif
    const SDL_WindowID windowId = SDL_GetWindowID(impl_->window_);
    if (windowId == 0) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 std::string("SDL_GetWindowID failed: ") + SDL_GetError());
    }

    SDL_Event event{};
    event.window.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    event.window.windowID = windowId;
    if (!SDL_PushEvent(&event)) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 std::string("SDL_PushEvent close request failed: ") +
                                     SDL_GetError());
    }
    return Result<void>::Ok();
}

auto Window::IsMaximized() const -> Result<bool> {
    if (!impl_ || !impl_->window_) {
        return Result<bool>::Err(ErrorCode::InvalidData, "Window is not initialized");
    }
    return Result<bool>::Ok((SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_MAXIMIZED) != 0);
}

auto Window::GetPlacement() const -> Result<WindowPlacement> {
    if (!impl_ || !impl_->window_) {
        return Result<WindowPlacement>::Err(ErrorCode::InvalidData, "Window is not initialized");
    }
    int x = 0;
    int y = 0;
    if (!SDL_GetWindowPosition(impl_->window_, &x, &y)) {
        return Result<WindowPlacement>::Err(
            ErrorCode::Unknown, std::string("SDL_GetWindowPosition failed: ") + SDL_GetError());
    }
    int width = 0;
    int height = 0;
    if (!SDL_GetWindowSize(impl_->window_, &width, &height)) {
        return Result<WindowPlacement>::Err(
            ErrorCode::Unknown, std::string("SDL_GetWindowSize failed: ") + SDL_GetError());
    }
    return Result<WindowPlacement>::Ok(WindowPlacement{
        .x = x,
        .y = y,
        .width = static_cast<std::uint32_t>(width),
        .height = static_cast<std::uint32_t>(height),
        .maximized = (SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_MAXIMIZED) != 0,
    });
}

auto Window::SetPlacement(const WindowPlacement& placement) -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Window is not initialized");
    }
    if (placement.width == 0 || placement.height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Window placement width and height must be non-zero");
    }

    if ((SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_MAXIMIZED) != 0) {
        if (!SDL_RestoreWindow(impl_->window_)) {
            return Result<void>::Err(ErrorCode::Unknown,
                                     std::string("SDL_RestoreWindow failed: ") + SDL_GetError());
        }
    }
    if (!SDL_SetWindowPosition(impl_->window_, placement.x, placement.y)) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 std::string("SDL_SetWindowPosition failed: ") + SDL_GetError());
    }
    if (!SDL_SetWindowSize(impl_->window_, static_cast<int>(placement.width),
                           static_cast<int>(placement.height))) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 std::string("SDL_SetWindowSize failed: ") + SDL_GetError());
    }
    if (placement.maximized && !SDL_MaximizeWindow(impl_->window_)) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 std::string("SDL_MaximizeWindow failed: ") + SDL_GetError());
    }
    return Result<void>::Ok();
}

auto Window::GetChromeCapabilities() const -> Result<WindowChromeCapabilities> {
    if (!impl_ || !impl_->window_) {
        return Result<WindowChromeCapabilities>::Err(ErrorCode::InvalidData,
                                                     "Window is not initialized");
    }
    WindowChromeCapabilities capabilities = impl_->chromeCapabilities_;
    capabilities.nativeHandleAvailable = true;
#if defined(_WIN32)
    if (impl_->hwnd_ != nullptr) {
        capabilities.nativeHandleAvailable = true;
        capabilities.stylePreserved =
            capabilities.stylePreserved || RequiredOverlappedStylePresent(impl_->hwnd_);
    }
#endif
    if (capabilities.diagnostic.empty()) {
        capabilities.diagnostic = "Native decorated SDL3 window";
    }
    return Result<WindowChromeCapabilities>::Ok(std::move(capabilities));
}

// ── Window text-input lifecycle ──────────────────────────────────

auto Window::SetTextInputEnabled(bool enabled) -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Window is not initialized");
    }

    if (enabled) {
        if (!SDL_StartTextInput(impl_->window_)) {
            return Result<void>::Err(ErrorCode::Unknown,
                                     std::string("SDL_StartTextInput failed: ") + SDL_GetError());
        }
    } else {
        if (!SDL_StopTextInput(impl_->window_)) {
            return Result<void>::Err(ErrorCode::Unknown,
                                     std::string("SDL_StopTextInput failed: ") + SDL_GetError());
        }
    }
    return Result<void>::Ok();
}

bool Window::IsTextInputEnabled() const noexcept {
    if (!impl_ || !impl_->window_)
        return false;
    return SDL_TextInputActive(impl_->window_);
}

auto Window::SetTextInputArea(const TextInputRect& rect, std::int32_t cursorPos) -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Window is not initialized");
    }

    SDL_Rect sdlRect{rect.x, rect.y, rect.width, rect.height};
    if (!SDL_SetTextInputArea(impl_->window_, &sdlRect, cursorPos)) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 std::string("SDL_SetTextInputArea failed: ") + SDL_GetError());
    }
    return Result<void>::Ok();
}

// ── Window OS cursor ─────────────────────────────────────────────

auto Window::SetCursorShape(CursorShape shape) -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Window is not initialized");
    }

    auto indexResult = CursorShapeIndex(shape);
    if (indexResult.IsErr()) {
        return Result<void>::Err(indexResult.GetError(), std::string(indexResult.GetMessage()));
    }
    const std::size_t index = indexResult.Unwrap();

    if (impl_->currentCursorShape_ == shape) {
        return Result<void>::Ok();
    }

    SDL_Cursor* cursor = impl_->cursors_[index];
    if (cursor == nullptr) {
        auto sdlCursorResult = ToSdlSystemCursor(shape);
        if (sdlCursorResult.IsErr()) {
            return Result<void>::Err(sdlCursorResult.GetError(),
                                     std::string(sdlCursorResult.GetMessage()));
        }
        cursor = SDL_CreateSystemCursor(sdlCursorResult.Unwrap());
        if (cursor == nullptr) {
            return Result<void>::Err(ErrorCode::Unknown,
                                     std::string("SDL_CreateSystemCursor failed: ") +
                                         SDL_GetError());
        }
        impl_->cursors_[index] = cursor;
    }

    if (!SDL_SetCursor(cursor)) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 std::string("SDL_SetCursor failed: ") + SDL_GetError());
    }
    impl_->currentCursorShape_ = shape;
    return Result<void>::Ok();
}

auto Window::SetCursorVisible(bool visible) -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Window is not initialized");
    }

    if (impl_->cursorVisible_ == visible) {
        return Result<void>::Ok();
    }

    const bool result = visible ? SDL_ShowCursor() : SDL_HideCursor();
    if (!result) {
        return Result<void>::Err(
            ErrorCode::Unknown,
            std::string(visible ? "SDL_ShowCursor failed: " : "SDL_HideCursor failed: ") +
                SDL_GetError());
    }
    impl_->cursorVisible_ = visible;
    return Result<void>::Ok();
}

// ── Window display scale ─────────────────────────────────────────

auto Window::GetDisplayScale() const -> Result<float> {
    if (!impl_ || !impl_->window_) {
        return Result<float>::Err(ErrorCode::InvalidData, "Window is not initialized");
    }

    const float scale = SDL_GetWindowDisplayScale(impl_->window_);
    if (scale == 0.0f) {
        return Result<float>::Err(
            ErrorCode::Unknown, std::string("SDL_GetWindowDisplayScale failed: ") + SDL_GetError());
    }
    return Result<float>::Ok(scale);
}

// ── Vulkan Surface Bridge ────────────────────────────────────────

auto CreateVulkanSurface(VkInstance instance, const Window& window) -> Result<VkSurfaceKHR> {
    auto nativeHandle = window.GetNativeHandle();
    if (nativeHandle.IsErr()) {
        return Result<VkSurfaceKHR>::Err(nativeHandle.GetError(),
                                         std::string(nativeHandle.GetMessage()));
    }
    auto* sdlWindow = static_cast<SDL_Window*>(nativeHandle.Unwrap());

    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (!SDL_Vulkan_CreateSurface(sdlWindow, instance, nullptr, &surface)) {
        return Result<VkSurfaceKHR>::Err(
            ErrorCode::Unknown, std::string("SDL_Vulkan_CreateSurface failed: ") + SDL_GetError());
    }

    return Result<VkSurfaceKHR>::Ok(surface);
}

auto GetRequiredVulkanInstanceExtensions(const Window& /*window*/) -> std::vector<const char*> {
    std::uint32_t count = 0;
    const char* const* extensions = SDL_Vulkan_GetInstanceExtensions(&count);

    std::vector<const char*> result;
    result.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        result.push_back(extensions[i]);
    }
    return result;
}

// ── Free functions ──────────────────────────────────────────────

const char* BackendName() noexcept {
    return "SDL3";
}

} // namespace duct::platform
