#pragma once

#if defined(_WIN32)

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <dwmapi.h>
#include <windows.h>

#include "engine/core/error/result.h"
#include "engine/platform/window_chrome.h"

#include <optional>
#include <source_location>
#include <string_view>

struct SDL_Window;

namespace duct::platform::win32 {

inline constexpr wchar_t kDuctWindowImplProp[] = L"Duct.WindowImpl";
inline constexpr int kDefaultCustomChromeTitleBarHeight = 32;
inline constexpr int kDefaultCustomChromeResizeBorder = 6;

enum class Win32CaptionButtonCommand : std::uint8_t {
    None = 0,
    Minimize,
    MaximizeOrRestore,
    Close,
};

enum class Win32MaximizeMessageAction : std::uint8_t {
    Forward = 0,
    Hover,
    Press,
    Release,
    Leave,
};

struct Win32MaximizeMessageDecision {
    Win32MaximizeMessageAction action = Win32MaximizeMessageAction::Forward;

    [[nodiscard]] auto operator==(const Win32MaximizeMessageDecision&) const -> bool = default;
};

[[nodiscard]] auto MakeWin32Error(std::string_view operation, DWORD nativeCode,
                                  std::source_location location = std::source_location::current())
    -> Error;
[[nodiscard]] auto MakeHResultError(std::string_view operation, HRESULT nativeCode,
                                    std::source_location location = std::source_location::current())
    -> Error;
[[nodiscard]] auto DpiForWindowOrDefault(HWND hwnd) noexcept -> UINT;
[[nodiscard]] auto ScaleLogicalToPhysical(int value, UINT dpi) noexcept -> int;
[[nodiscard]] auto ScalePhysicalToLogical(int value, UINT dpi) noexcept -> int;
[[nodiscard]] auto MapClientPointToProviderCoordinates(POINT clientPoint, SIZE clientExtent,
                                                       SIZE providerExtent) noexcept
    -> std::optional<POINT>;
[[nodiscard]] auto ResolveFallbackHitTest(SIZE providerExtent, int xProvider, int yProvider,
                                          int resizeBorder, int titleBarHeight) noexcept -> LRESULT;
[[nodiscard]] auto RequiredOverlappedStylePresent(HWND hwnd) noexcept -> bool;
[[nodiscard]] auto ResolveWindowHwnd(SDL_Window* window) -> Result<HWND>;

void ApplyMaximizedWorkArea(const RECT& monitorRect, const RECT& workRect,
                            MINMAXINFO& minMax) noexcept;
void RefreshChromeMetrics(HWND hwnd, WindowChromeCapabilities& capabilities) noexcept;

[[nodiscard]] auto ResolveCaptionButtonCommand(WPARAM hitTest) noexcept
    -> Win32CaptionButtonCommand;

[[nodiscard]] auto
ResolveClientDrawnMaximizeMessage(const std::optional<WindowHitTestProvider>& provider,
                                  UINT message, WPARAM hitTest) noexcept
    -> Win32MaximizeMessageDecision;

[[nodiscard]] auto ApplyDwmCustomFrame(HWND hwnd,
                                       const std::optional<WindowHitTestProvider>& provider,
                                       WindowChromeCapabilities& capabilities) -> Result<void>;

[[nodiscard]] auto FallbackHitTest(const std::optional<WindowHitTestProvider>& provider,
                                   SIZE providerExtent, int xProvider, int yProvider) noexcept
    -> LRESULT;

[[nodiscard]] auto HitTestFromProvider(const std::optional<WindowHitTestProvider>& provider,
                                       SIZE providerExtent, int xProvider, int yProvider) noexcept
    -> LRESULT;

} // namespace duct::platform::win32

#endif
