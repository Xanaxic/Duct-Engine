#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/startup_presentation/startup_window.h"
#include "engine/platform/startup_presentation/startup_window_layout.h"

#if defined(DUCT_PLATFORM_WINDOWS)

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <cstdint>
#include <optional>

namespace duct::startup_presentation::detail::win32 {

struct StartupMonitorSelection final {
    HMONITOR monitor = nullptr;
    StartupMonitorWorkArea workArea{};
    POINT provisionalOrigin{};
    std::optional<Error> fallbackDiagnostic;
};

struct StartupAppliedWindowLayout final {
    StartupPhysicalLayout layout{};
    std::uint32_t dpi = 0;
};

[[nodiscard]] auto SelectInitialStartupMonitor(StartupWindowPlacement placement)
    -> Result<StartupMonitorSelection>;
[[nodiscard]] auto SelectStartupMonitorForSuggestedBounds(const RECT& suggestedBounds)
    -> Result<StartupMonitorSelection>;
[[nodiscard]] auto SelectStartupMonitorForWindow(HWND window) -> Result<StartupMonitorSelection>;
[[nodiscard]] auto QueryStartupWindowDpi(HWND window) -> Result<std::uint32_t>;
[[nodiscard]] auto ApplyStartupWindowLayout(HWND window, const StartupPhysicalLayout& layout,
                                            HMONITOR expectedMonitor,
                                            std::optional<std::uint32_t> expectedDpi)
    -> Result<void>;
[[nodiscard]] auto ApplyInitialStartupWindowLayout(HWND window, const StartupSplashSpec& spec,
                                                   const StartupMonitorSelection& monitor,
                                                   std::optional<std::uint32_t> dpiOverride)
    -> Result<StartupAppliedWindowLayout>;

} // namespace duct::startup_presentation::detail::win32

#endif
