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

struct MonitorSelection final {
    HMONITOR monitor = nullptr;
    MonitorWorkArea workArea{};
    POINT provisionalOrigin{};
    std::optional<Error> fallbackDiagnostic;
};

struct AppliedWindowLayout final {
    PhysicalLayout layout{};
    std::uint32_t dpi = 0;
};

[[nodiscard]] auto SelectInitialMonitor(SplashPlacement placement)
    -> Result<MonitorSelection>;
[[nodiscard]] auto SelectMonitorForSuggestedBounds(const RECT& suggestedBounds)
    -> Result<MonitorSelection>;
[[nodiscard]] auto SelectMonitorForWindow(HWND window) -> Result<MonitorSelection>;
[[nodiscard]] auto QueryWindowDpi(HWND window) -> Result<std::uint32_t>;
[[nodiscard]] auto ApplyPhysicalLayout(HWND window, const PhysicalLayout& layout,
                                            HMONITOR expectedMonitor,
                                            std::optional<std::uint32_t> expectedDpi)
    -> Result<void>;
[[nodiscard]] auto ApplyInitialPhysicalLayout(HWND window, const SplashSpec& spec,
                                                   const MonitorSelection& monitor,
                                                   std::optional<std::uint32_t> dpiOverride)
    -> Result<AppliedWindowLayout>;

} // namespace duct::startup_presentation::detail::win32

#endif
