#include "engine/platform/startup_presentation/win32/startup_window_monitor_win32.h"

#include "engine/core/error/error_code.h"
#include "engine/platform/startup_presentation/win32/startup_window_win32_internal.h"

#if defined(DUCT_PLATFORM_WINDOWS)

#include <climits>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace duct::startup_presentation::detail::win32 {
namespace {

[[nodiscard]] auto DescribeMonitor(HMONITOR monitor, std::optional<Error> fallbackDiagnostic)
    -> Result<MonitorSelection> {
    if (monitor == nullptr) {
        return Result<MonitorSelection>::Err(
            Error(ErrorCode::InvalidState, "Startup monitor selection returned a null monitor",
                  ErrorSubsystem::Platform));
    }

    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) {
        return Result<MonitorSelection>::Err(
            MakeWin32Error("GetMonitorInfoW(startup monitor)", GetLastError()));
    }
    if (info.rcWork.right <= info.rcWork.left || info.rcWork.bottom <= info.rcWork.top) {
        return Result<MonitorSelection>::Err(ErrorCode::PlatformFailure,
                                             "Startup monitor reported an empty physical work area",
                                             ErrorSubsystem::Platform);
    }

    const std::int64_t workWidth = static_cast<std::int64_t>(info.rcWork.right) - info.rcWork.left;
    const std::int64_t workHeight = static_cast<std::int64_t>(info.rcWork.bottom) - info.rcWork.top;
    return Result<MonitorSelection>::Ok(MonitorSelection{
        .monitor = monitor,
        .workArea = MonitorWorkArea{.left = info.rcWork.left,
                                    .top = info.rcWork.top,
                                    .right = info.rcWork.right,
                                    .bottom = info.rcWork.bottom},
        .provisionalOrigin =
            POINT{.x = static_cast<LONG>(static_cast<std::int64_t>(info.rcWork.left) +
                                         (workWidth / 2)),
                  .y = static_cast<LONG>(static_cast<std::int64_t>(info.rcWork.top) +
                                         (workHeight / 2))},
        .fallbackDiagnostic = std::move(fallbackDiagnostic),
    });
}

} // namespace

auto SelectInitialMonitor(SplashPlacement placement) -> Result<MonitorSelection> {
    if (placement != SplashPlacement::CursorMonitorWithPrimaryFallback) {
        return Result<MonitorSelection>::Err(ErrorCode::InvalidData,
                                             "Startup monitor placement policy is unsupported",
                                             ErrorSubsystem::Platform);
    }

    POINT cursor{};
    std::optional<Error> fallbackDiagnostic;
    HMONITOR monitor = nullptr;
    if (!GetCursorPos(&cursor)) {
        fallbackDiagnostic = MakeWin32Error("GetCursorPos(startup monitor)", GetLastError());
    } else {
        monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONULL);
        if (monitor == nullptr) {
            fallbackDiagnostic = Error(
                ErrorCode::InvalidState,
                "Cursor position did not resolve to a startup monitor; using the primary monitor",
                ErrorSubsystem::Platform);
        }
    }

    if (monitor == nullptr) {
        monitor = MonitorFromPoint(POINT{.x = 0, .y = 0}, MONITOR_DEFAULTTOPRIMARY);
    }
    return DescribeMonitor(monitor, std::move(fallbackDiagnostic));
}

auto SelectMonitorForSuggestedBounds(const RECT& suggestedBounds) -> Result<MonitorSelection> {
    if (suggestedBounds.right <= suggestedBounds.left ||
        suggestedBounds.bottom <= suggestedBounds.top) {
        return Result<MonitorSelection>::Err(
            ErrorCode::InvalidData, "WM_DPICHANGED supplied empty suggested startup bounds",
            ErrorSubsystem::Platform);
    }
    const HMONITOR monitor = MonitorFromRect(&suggestedBounds, MONITOR_DEFAULTTONEAREST);
    return DescribeMonitor(monitor, std::nullopt);
}

auto SelectMonitorForWindow(HWND window) -> Result<MonitorSelection> {
    if (window == nullptr) {
        return Result<MonitorSelection>::Err(Error(ErrorCode::InvalidState,
                                                   "Startup monitor query requires a valid HWND",
                                                   ErrorSubsystem::Platform));
    }
    RECT windowBounds{};
    if (!GetWindowRect(window, &windowBounds)) {
        return Result<MonitorSelection>::Err(
            MakeWin32Error("GetWindowRect(startup monitor)", GetLastError()));
    }
    if (windowBounds.right <= windowBounds.left || windowBounds.bottom <= windowBounds.top) {
        return Result<MonitorSelection>::Err(ErrorCode::PlatformFailure,
                                             "Startup HWND reported empty physical bounds",
                                             ErrorSubsystem::Platform);
    }
    return DescribeMonitor(MonitorFromRect(&windowBounds, MONITOR_DEFAULTTONEAREST), std::nullopt);
}

auto QueryWindowDpi(HWND window) -> Result<std::uint32_t> {
    if (window == nullptr) {
        return Result<std::uint32_t>::Err(Error(ErrorCode::InvalidState,
                                                "Startup DPI query requires a valid HWND",
                                                ErrorSubsystem::Platform));
    }
    const UINT dpi = GetDpiForWindow(window);
    if (dpi == 0) {
        return Result<std::uint32_t>::Err(ErrorCode::PlatformFailure,
                                          "GetDpiForWindow returned an invalid zero DPI",
                                          ErrorSubsystem::Platform);
    }
    return Result<std::uint32_t>::Ok(dpi);
}

auto ApplyPhysicalLayout(HWND window, const PhysicalLayout& layout, HMONITOR expectedMonitor,
                         std::optional<std::uint32_t> expectedDpi) -> Result<void> {
    if (window == nullptr || expectedMonitor == nullptr) {
        return Result<void>::Err(
            Error(ErrorCode::InvalidState,
                  "Startup physical layout application requires live native handles",
                  ErrorSubsystem::Platform));
    }
    if (layout.clientSize.width == 0 || layout.clientSize.height == 0 ||
        layout.clientSize.width > static_cast<std::uint32_t>(INT_MAX) ||
        layout.clientSize.height > static_cast<std::uint32_t>(INT_MAX) ||
        (expectedDpi.has_value() && *expectedDpi == 0)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Startup physical layout application received invalid native facts",
            ErrorSubsystem::Platform);
    }
    if (!SetWindowPos(window, nullptr, layout.windowLeft, layout.windowTop,
                      static_cast<int>(layout.clientSize.width),
                      static_cast<int>(layout.clientSize.height),
                      SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOZORDER)) {
        return Result<void>::Err(
            MakeWin32Error("SetWindowPos(startup physical layout)", GetLastError()));
    }

    RECT client{};
    if (!GetClientRect(window, &client)) {
        return Result<void>::Err(
            MakeWin32Error("GetClientRect(startup physical layout)", GetLastError()));
    }
    if (client.right - client.left != static_cast<LONG>(layout.clientSize.width) ||
        client.bottom - client.top != static_cast<LONG>(layout.clientSize.height)) {
        return Result<void>::Err(
            Error(ErrorCode::InvalidState,
                  "Startup HWND did not accept the resolved physical client size",
                  ErrorSubsystem::Platform));
    }

    RECT windowBounds{};
    if (!GetWindowRect(window, &windowBounds)) {
        return Result<void>::Err(
            MakeWin32Error("GetWindowRect(startup physical layout)", GetLastError()));
    }
    if (windowBounds.left != layout.windowLeft || windowBounds.top != layout.windowTop ||
        windowBounds.right - windowBounds.left != static_cast<LONG>(layout.clientSize.width) ||
        windowBounds.bottom - windowBounds.top != static_cast<LONG>(layout.clientSize.height)) {
        return Result<void>::Err(
            Error(ErrorCode::InvalidState,
                  "Startup HWND did not accept the resolved physical window bounds",
                  ErrorSubsystem::Platform));
    }
    if (MonitorFromWindow(window, MONITOR_DEFAULTTONULL) != expectedMonitor) {
        return Result<void>::Err(Error(ErrorCode::InvalidState,
                                       "Startup HWND did not remain on the selected monitor",
                                       ErrorSubsystem::Platform));
    }
    if (expectedDpi.has_value()) {
        auto finalDpi = QueryWindowDpi(window);
        if (finalDpi.IsErr()) {
            return Result<void>::Err(std::move(finalDpi).TakeError());
        }
        if (finalDpi.Unwrap() != *expectedDpi) {
            return Result<void>::Err(
                Error(ErrorCode::InvalidState,
                      "Startup HWND DPI differs from the applied physical layout",
                      ErrorSubsystem::Platform));
        }
    }
    return Result<void>::Ok();
}

auto ApplyInitialPhysicalLayout(HWND window, const SplashSpec& spec,
                                const MonitorSelection& monitor,
                                std::optional<std::uint32_t> dpiOverride)
    -> Result<AppliedWindowLayout> {
    Result<std::uint32_t> windowDpi =
        dpiOverride.has_value() ? Result<std::uint32_t>::Ok(*dpiOverride) : QueryWindowDpi(window);
    if (windowDpi.IsErr()) {
        return Result<AppliedWindowLayout>::Err(std::move(windowDpi).TakeError());
    }
    const std::uint32_t resolvedDpi = windowDpi.Unwrap();
    auto physicalLayout = ResolvePhysicalLayout(spec, monitor.workArea, resolvedDpi);
    if (physicalLayout.IsErr()) {
        return Result<AppliedWindowLayout>::Err(std::move(physicalLayout).TakeError());
    }
    const PhysicalLayout layout = physicalLayout.Unwrap();
    auto applied = ApplyPhysicalLayout(
        window, layout, monitor.monitor,
        dpiOverride.has_value() ? std::nullopt : std::optional<std::uint32_t>{resolvedDpi});
    if (applied.IsErr()) {
        return Result<AppliedWindowLayout>::Err(std::move(applied).TakeError());
    }
    return Result<AppliedWindowLayout>::Ok(
        AppliedWindowLayout{.layout = layout, .dpi = resolvedDpi});
}

} // namespace duct::startup_presentation::detail::win32

#endif
