#pragma once

#include "engine/platform/sdl3/platform_lifetime_sdl3_internal.h"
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
#include <memory>
#include <optional>
#include <string_view>

namespace duct::platform::detail {

class SdlWindowRegistry;

/// Injectable SDL boundary for the irreversible Window retirement transition.
struct SdlWindowRetirementOperations {
    decltype(&SDL_GetWindowFlags) getWindowFlags = &SDL_GetWindowFlags;
    decltype(&SDL_HideWindow) hideWindow = &SDL_HideWindow;
    decltype(&SDL_GetError) getError = &SDL_GetError;
};

/// Quarantines the registry identity before requesting native hide. Once quarantine succeeds, the
/// outer Result is always Ok and any hide failure is carried by the report.
[[nodiscard]] auto BeginSdlWindowRetirement(SdlWindowRegistry& registry, WindowId id,
                                            SDL_Window* window, std::uint64_t timestampNs,
                                            SdlWindowRetirementOperations operations = {})
    -> Result<WindowRetirementBeginReport>;

/// Returns whether no native pointer owner still retains the window identity. A native window
/// must not be destroyed while either controller can still call SDL with its borrowed pointer.
[[nodiscard]] auto PointerOwnersReleased(const SdlPlatformLifetimeState& lifetime,
                                         WindowId id) noexcept -> bool;

} // namespace duct::platform::detail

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
    WindowPointerInputMode pointerInputMode_ = WindowPointerInputMode::Normal;
    WindowSizeConstraints sizeConstraints_{};
    bool sizeConstraintsApplied_ = false;
    Uint32 interactiveResizeEventType_ = 0;
    bool interactiveResizeActive_ = false;
    std::optional<WindowHitTestProvider> hitTestProvider_;
    WindowChromeCapabilities chromeCapabilities_{};
    WindowId id_{};
    std::shared_ptr<detail::SdlPlatformLifetimeState> platformLifetime_;

#if defined(_WIN32)
    HWND hwnd_ = nullptr;
    LONG_PTR originalWindowStyle_ = 0;
    bool win32Subclassed_ = false;
    bool originalWindowStyleCaptured_ = false;
    bool originalWindowBordered_ = true;
    bool originalWindowBorderedCaptured_ = false;
    bool clientDrawnMaximizeButtonDown_ = false;
    HWND interactiveResizeOverlayHwnd_ = nullptr;
#endif

    explicit Impl(SDL_Window* w, Uint32 interactiveResizeEventType, WindowId id,
                  std::shared_ptr<detail::SdlPlatformLifetimeState> platformLifetime);
    ~Impl();

    Impl(const Impl&) = delete;
    auto operator=(const Impl&) -> Impl& = delete;

    /// Validates the Window lease before any SDL video/window operation. This keeps stale,
    /// retiring, cross-thread, and owner-outlived states from reaching SDL.
    [[nodiscard]] auto ValidateLive(std::string_view operation) const -> Result<void>;

#if defined(_WIN32)
    [[nodiscard]] auto EnableWin32CustomChrome() -> Result<void>;
    void DisableWin32CustomChrome() noexcept;
    [[nodiscard]] auto SetWin32PointerInputMode(WindowPointerInputMode mode) -> Result<void>;
    [[nodiscard]] auto EnsureWin32WindowSubclass() -> Result<void>;
    [[nodiscard]] auto ReleaseWin32WindowSubclass() -> Result<void>;
    void AbandonWin32WindowSubclass() noexcept;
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
    static LRESULT CALLBACK WindowSubclassProc(HWND hwnd, UINT message, WPARAM wParam,
                                               LPARAM lParam, UINT_PTR subclassId,
                                               DWORD_PTR referenceData);
#else
    [[nodiscard]] auto EnableSdlCustomChrome() -> Result<void>;
    [[nodiscard]] auto DisableSdlCustomChrome() -> Result<void>;
    [[nodiscard]] auto PushNonInteractiveResizeTransition() -> Result<void>;
    [[nodiscard]] static auto SDLCALL SdlHitTest(SDL_Window* window, const SDL_Point* point,
                                                 void* callbackData) noexcept -> SDL_HitTestResult;
#endif
};

} // namespace duct::platform
