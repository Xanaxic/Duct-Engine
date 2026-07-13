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

[[nodiscard]] auto MakeWin32Error(std::string_view operation, DWORD nativeCode,
                                  std::source_location location = std::source_location::current())
    -> Error;
[[nodiscard]] auto MakeHResultError(std::string_view operation, HRESULT nativeCode,
                                    std::source_location location = std::source_location::current())
    -> Error;
[[nodiscard]] auto DpiForWindowOrDefault(HWND hwnd) noexcept -> UINT;
[[nodiscard]] auto ScaleLogicalToPhysical(int value, UINT dpi) noexcept -> int;
[[nodiscard]] auto ScalePhysicalToLogical(int value, UINT dpi) noexcept -> int;
[[nodiscard]] auto RequiredOverlappedStylePresent(HWND hwnd) noexcept -> bool;
[[nodiscard]] auto ResolveWindowHwnd(SDL_Window* window) -> Result<HWND>;

void RefreshChromeMetrics(HWND hwnd, WindowChromeCapabilities& capabilities) noexcept;

[[nodiscard]] auto ApplyDwmCustomFrame(HWND hwnd,
                                       const std::optional<WindowHitTestProvider>& provider,
                                       WindowChromeCapabilities& capabilities) -> Result<void>;

[[nodiscard]] auto FallbackHitTest(HWND hwnd, const WindowChromeCapabilities& capabilities,
                                   const std::optional<WindowHitTestProvider>& provider,
                                   int xLogical, int yLogical) noexcept -> LRESULT;

[[nodiscard]] auto HitTestFromProvider(HWND hwnd, const WindowChromeCapabilities& capabilities,
                                       const std::optional<WindowHitTestProvider>& provider,
                                       int xLogical, int yLogical) noexcept -> LRESULT;

} // namespace duct::platform::win32

#endif
