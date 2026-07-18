#pragma once

#include "engine/platform/window.h"

#include <SDL3/SDL.h>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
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

namespace duct::platform::sdl3 {

inline constexpr std::size_t kCursorShapeCount =
    static_cast<std::size_t>(CursorShape::NotAllowed) + 1;
static_assert(kCursorShapeCount == 12, "Update platform cursor tables when CursorShape changes");

} // namespace duct::platform::sdl3

namespace duct::platform {

struct Window::Impl {
    SDL_Window* window_ = nullptr;
    std::array<SDL_Cursor*, sdl3::kCursorShapeCount> cursors_{};
    std::optional<CursorShape> currentCursorShape_;
    std::optional<bool> cursorVisible_;
    WindowChromeMode chromeMode_ = WindowChromeMode::NativeDecorated;
    WindowSizeConstraints sizeConstraints_{};
    Uint32 interactiveResizeEventType_ = 0;
    bool interactiveResizeActive_ = false;
    std::optional<WindowHitTestProvider> hitTestProvider_;
    WindowChromeCapabilities chromeCapabilities_{};

#if defined(_WIN32)
    HWND hwnd_ = nullptr;
    WNDPROC originalWndProc_ = nullptr;
    LONG_PTR originalWindowStyle_ = 0;
    bool customChromeSubclassed_ = false;
    bool originalWindowStyleCaptured_ = false;
    bool originalWindowBordered_ = true;
    bool originalWindowBorderedCaptured_ = false;
    bool clientDrawnMaximizeButtonDown_ = false;
    HWND interactiveResizeOverlayHwnd_ = nullptr;
#endif

    explicit Impl(SDL_Window* w, Uint32 interactiveResizeEventType);
    ~Impl();

    Impl(const Impl&) = delete;
    auto operator=(const Impl&) -> Impl& = delete;

#if defined(_WIN32)
    [[nodiscard]] auto EnableWin32CustomChrome() -> Result<void>;
    void DisableWin32CustomChrome() noexcept;
    void RefreshChromeMetrics() noexcept;
    [[nodiscard]] auto ApplyDwmCustomFrame() -> Result<void>;
    [[nodiscard]] auto MaximizeOrRestoreWin32CustomChrome() -> Result<void>;
    [[nodiscard]] auto IsWin32CustomChromeMaximized() const noexcept -> bool;
    [[nodiscard]] auto GetWin32CustomChromePlacement() const -> Result<WindowPlacement>;
    [[nodiscard]] auto SetWin32CustomChromePlacement(const WindowPlacement& placement)
        -> Result<void>;
    void NormalizeWin32CustomChromePlacement() noexcept;
    void PushInteractiveResizeEvent(bool begin) noexcept;
    [[nodiscard]] auto BeginWin32InteractiveResizeOverlay() noexcept -> bool;
    void ResizeWin32InteractiveResizeOverlay() noexcept;
    void RetireWin32InteractiveResizeOverlay() noexcept;
    void DestroyWin32InteractiveResizeOverlay() noexcept;
    void PaintWin32InteractiveResizeOverlay(HWND overlayHwnd) noexcept;
    [[nodiscard]] static auto RegisterInteractiveResizeOverlayClass() noexcept -> bool;
    [[nodiscard]] auto HitTestFromProvider(SIZE providerExtent, int xProvider,
                                           int yProvider) const noexcept -> LRESULT;
    static LRESULT CALLBACK InteractiveResizeOverlayWndProc(HWND hwnd, UINT message, WPARAM wParam,
                                                            LPARAM lParam);
    static LRESULT CALLBACK ChromeWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
#else
    [[nodiscard]] auto EnableSdlCustomChrome() -> Result<void>;
    [[nodiscard]] auto DisableSdlCustomChrome() -> Result<void>;
    [[nodiscard]] auto PushNonInteractiveResizeTransition() -> Result<void>;
    [[nodiscard]] static auto SDLCALL SdlHitTest(SDL_Window* window, const SDL_Point* point,
                                                 void* callbackData) noexcept -> SDL_HitTestResult;
#endif
};

} // namespace duct::platform
