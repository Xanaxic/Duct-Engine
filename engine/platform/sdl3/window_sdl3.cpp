#include "engine/platform/sdl3/window_sdl3_internal.h"

#if defined(_WIN32)
#include "engine/platform/win32/window_chrome_win32.h"
#endif

#include <SDL3/SDL.h>

#include <string>
#include <utility>

namespace duct::platform {

namespace {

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
                                 "Window hit-test fallback metrics must be non-negative",
                                 duct::ErrorSubsystem::Platform);
    }
    for (const auto& region : provider.regions) {
        if (!IsValidHitTestRegion(region.region)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Window hit-test provider has an invalid region",
                                     duct::ErrorSubsystem::Platform);
        }
        if (region.rect.width < 0 || region.rect.height < 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Window hit-test rect dimensions must be non-negative",
                                     duct::ErrorSubsystem::Platform);
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateSizeConstraints(const WindowSizeConstraints& constraints)
    -> Result<void> {
    if (constraints.minimumWidth == 0 || constraints.minimumHeight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Window minimum dimensions must be greater than zero",
                                 duct::ErrorSubsystem::Platform);
    }
    if (constraints.workAreaPolicy == WindowWorkAreaPolicy::KeepAccessible &&
        (constraints.accessibleTitleBarHeight == 0 || constraints.accessibleHorizontalSpan == 0)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Accessible window constraints require non-zero title-bar and horizontal spans",
            duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

} // namespace

Window::Impl::Impl(SDL_Window* w, Uint32 interactiveResizeEventType)
    : window_(w), interactiveResizeEventType_(interactiveResizeEventType) {}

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
        return Result<std::pair<std::uint32_t, std::uint32_t>>::Err(
            ErrorCode::NotInitialized, "Window is not initialized", duct::ErrorSubsystem::Platform);
    }
    int w = 0;
    int h = 0;
    SDL_GetWindowSize(impl_->window_, &w, &h);
    return Result<std::pair<std::uint32_t, std::uint32_t>>::Ok(
        {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h)});
}

auto Window::GetFramebufferSize() const -> Result<std::pair<std::uint32_t, std::uint32_t>> {
    if (!impl_ || !impl_->window_) {
        return Result<std::pair<std::uint32_t, std::uint32_t>>::Err(
            ErrorCode::NotInitialized, "Window is not initialized", duct::ErrorSubsystem::Platform);
    }
    int w = 0;
    int h = 0;
    SDL_GetWindowSizeInPixels(impl_->window_, &w, &h);
    return Result<std::pair<std::uint32_t, std::uint32_t>>::Ok(
        {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h)});
}

bool Window::IsMinimized() const noexcept {
    if (!impl_ || !impl_->window_) {
        return false;
    }
    return (SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_MINIMIZED) != 0;
}

auto Window::GetNativeHandle() const -> Result<void*> {
    if (!impl_ || !impl_->window_) {
        return Result<void*>::Err(ErrorCode::InvalidData, "Window has no native handle",
                                  duct::ErrorSubsystem::Platform);
    }
    return Result<void*>::Ok(static_cast<void*>(impl_->window_));
}

auto Window::SetChromeMode(WindowChromeMode mode) -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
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
        return Result<void>::Err(ErrorCode::InvalidData, "Unsupported window chrome mode",
                                 duct::ErrorSubsystem::Platform);
    }
#if defined(_WIN32)
    return impl_->EnableWin32CustomChrome();
#else
    return Result<void>::Err(
        ErrorCode::InvalidData,
        "CustomEditorChrome is unsupported by this platform backend without native chrome support",
        duct::ErrorSubsystem::Platform);
#endif
}

auto Window::SetHitTestProvider(WindowHitTestProvider provider) -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = ValidateHitTestProvider(provider);
    if (validation.IsErr()) {
        return validation;
    }
    if (impl_->chromeMode_ != WindowChromeMode::CustomEditorChrome) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetHitTestProvider requires CustomEditorChrome mode",
                                 duct::ErrorSubsystem::Platform);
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
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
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
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    if (!SDL_MinimizeWindow(impl_->window_)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_MinimizeWindow failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto Window::MaximizeOrRestore() -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
#if defined(_WIN32)
    if (impl_->chromeMode_ == WindowChromeMode::CustomEditorChrome) {
        return impl_->MaximizeOrRestoreWin32CustomChrome();
    }
#endif
    const bool maximized = (SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_MAXIMIZED) != 0;
    const bool result =
        maximized ? SDL_RestoreWindow(impl_->window_) : SDL_MaximizeWindow(impl_->window_);
    if (!result) {
        return Result<void>::Err(
            ErrorCode::PlatformFailure,
            std::string(maximized ? "SDL_RestoreWindow failed: " : "SDL_MaximizeWindow failed: ") +
                SDL_GetError(),
            duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto Window::RequestClose() -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
#if defined(_WIN32)
    if (impl_->hwnd_ != nullptr || impl_->chromeMode_ == WindowChromeMode::CustomEditorChrome) {
        if (impl_->hwnd_ == nullptr) {
            auto hwndResult = win32::ResolveWindowHwnd(impl_->window_);
            if (hwndResult.IsErr()) {
                return Result<void>::Err(hwndResult.GetError());
            }
            impl_->hwnd_ = hwndResult.Unwrap();
        }
        if (!PostMessageW(impl_->hwnd_, WM_CLOSE, 0, 0)) {
            return Result<void>::Err(ErrorCode::PlatformFailure,
                                     win32::Win32ErrorMessage("PostMessageW"),
                                     duct::ErrorSubsystem::Platform);
        }
        return Result<void>::Ok();
    }
#endif
    const SDL_WindowID windowId = SDL_GetWindowID(impl_->window_);
    if (windowId == 0) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_GetWindowID failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }

    SDL_Event event{};
    event.window.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    event.window.windowID = windowId;
    if (!SDL_PushEvent(&event)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_PushEvent close request failed: ") +
                                     SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto Window::IsMaximized() const -> Result<bool> {
    if (!impl_ || !impl_->window_) {
        return Result<bool>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
#if defined(_WIN32)
    if (impl_->chromeMode_ == WindowChromeMode::CustomEditorChrome) {
        return Result<bool>::Ok(impl_->IsWin32CustomChromeMaximized());
    }
#endif
    return Result<bool>::Ok((SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_MAXIMIZED) != 0);
}

auto Window::GetPlacement() const -> Result<WindowPlacement> {
    if (!impl_ || !impl_->window_) {
        return Result<WindowPlacement>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                            duct::ErrorSubsystem::Platform);
    }
    int x = 0;
    int y = 0;
    if (!SDL_GetWindowPosition(impl_->window_, &x, &y)) {
        return Result<WindowPlacement>::Err(ErrorCode::PlatformFailure,
                                            std::string("SDL_GetWindowPosition failed: ") +
                                                SDL_GetError(),
                                            duct::ErrorSubsystem::Platform);
    }
    int width = 0;
    int height = 0;
    if (!SDL_GetWindowSize(impl_->window_, &width, &height)) {
        return Result<WindowPlacement>::Err(
            ErrorCode::PlatformFailure, std::string("SDL_GetWindowSize failed: ") + SDL_GetError(),
            duct::ErrorSubsystem::Platform);
    }
    bool maximized = (SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_MAXIMIZED) != 0;
#if defined(_WIN32)
    if (impl_->chromeMode_ == WindowChromeMode::CustomEditorChrome) {
        maximized = impl_->IsWin32CustomChromeMaximized();
    }
#endif
    return Result<WindowPlacement>::Ok(WindowPlacement{
        .x = x,
        .y = y,
        .width = static_cast<std::uint32_t>(width),
        .height = static_cast<std::uint32_t>(height),
        .maximized = maximized,
    });
}

auto Window::SetPlacement(const WindowPlacement& placement) -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    if (placement.width == 0 || placement.height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Window placement width and height must be non-zero",
                                 duct::ErrorSubsystem::Platform);
    }

    if ((SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_MAXIMIZED) != 0) {
        if (!SDL_RestoreWindow(impl_->window_)) {
            return Result<void>::Err(ErrorCode::PlatformFailure,
                                     std::string("SDL_RestoreWindow failed: ") + SDL_GetError(),
                                     duct::ErrorSubsystem::Platform);
        }
    }
    if (!SDL_SetWindowPosition(impl_->window_, placement.x, placement.y)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_SetWindowPosition failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    if (!SDL_SetWindowSize(impl_->window_, static_cast<int>(placement.width),
                           static_cast<int>(placement.height))) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_SetWindowSize failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
#if defined(_WIN32)
    if (placement.maximized && impl_->chromeMode_ == WindowChromeMode::CustomEditorChrome) {
        return impl_->MaximizeOrRestoreWin32CustomChrome();
    }
#endif
    if (placement.maximized && !SDL_MaximizeWindow(impl_->window_)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_MaximizeWindow failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
#if defined(_WIN32)
    if (!placement.maximized && impl_->chromeMode_ == WindowChromeMode::CustomEditorChrome) {
        impl_->NormalizeWin32CustomChromePlacement();
    }
#endif
    return Result<void>::Ok();
}

auto Window::SetSizeConstraints(const WindowSizeConstraints& constraints) -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = ValidateSizeConstraints(constraints);
    if (validation.IsErr()) {
        return validation;
    }
    if (!SDL_SetWindowMinimumSize(impl_->window_, static_cast<int>(constraints.minimumWidth),
                                  static_cast<int>(constraints.minimumHeight))) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_SetWindowMinimumSize failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    impl_->sizeConstraints_ = constraints;
#if defined(_WIN32)
    if (impl_->hwnd_ != nullptr) {
        SetWindowPos(impl_->hwnd_, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
#endif
    return Result<void>::Ok();
}

auto Window::GetChromeCapabilities() const -> Result<WindowChromeCapabilities> {
    if (!impl_ || !impl_->window_) {
        return Result<WindowChromeCapabilities>::Err(
            ErrorCode::NotInitialized, "Window is not initialized", duct::ErrorSubsystem::Platform);
    }
    WindowChromeCapabilities capabilities = impl_->chromeCapabilities_;
    capabilities.nativeHandleAvailable = true;
#if defined(_WIN32)
    if (impl_->hwnd_ != nullptr) {
        capabilities.nativeHandleAvailable = true;
        capabilities.stylePreserved =
            capabilities.stylePreserved || win32::RequiredOverlappedStylePresent(impl_->hwnd_);
    }
#endif
    if (capabilities.diagnostic.empty()) {
        capabilities.diagnostic = "Native decorated SDL3 window";
    }
    return Result<WindowChromeCapabilities>::Ok(std::move(capabilities));
}

auto Window::SetTextInputEnabled(bool enabled) -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }

    if (enabled) {
        if (!SDL_StartTextInput(impl_->window_)) {
            return Result<void>::Err(ErrorCode::PlatformFailure,
                                     std::string("SDL_StartTextInput failed: ") + SDL_GetError(),
                                     duct::ErrorSubsystem::Platform);
        }
    } else {
        if (!SDL_StopTextInput(impl_->window_)) {
            return Result<void>::Err(ErrorCode::PlatformFailure,
                                     std::string("SDL_StopTextInput failed: ") + SDL_GetError(),
                                     duct::ErrorSubsystem::Platform);
        }
    }
    return Result<void>::Ok();
}

bool Window::IsTextInputEnabled() const noexcept {
    if (!impl_ || !impl_->window_) {
        return false;
    }
    return SDL_TextInputActive(impl_->window_);
}

auto Window::SetTextInputArea(const TextInputRect& rect, std::int32_t cursorPos) -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }

    SDL_Rect sdlRect{rect.x, rect.y, rect.width, rect.height};
    if (!SDL_SetTextInputArea(impl_->window_, &sdlRect, cursorPos)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_SetTextInputArea failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto Window::GetDisplayScale() const -> Result<float> {
    if (!impl_ || !impl_->window_) {
        return Result<float>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                  duct::ErrorSubsystem::Platform);
    }

    const float scale = SDL_GetWindowDisplayScale(impl_->window_);
    if (scale == 0.0f) {
        return Result<float>::Err(ErrorCode::PlatformFailure,
                                  std::string("SDL_GetWindowDisplayScale failed: ") +
                                      SDL_GetError(),
                                  duct::ErrorSubsystem::Platform);
    }
    return Result<float>::Ok(scale);
}

} // namespace duct::platform
