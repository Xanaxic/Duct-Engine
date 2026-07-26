#include "win32_probe_support.h"

#include "engine/core/error/error_code.h"

#include <string>

namespace duct::startup_handoff_probe {

auto MakeWin32ProbeError(const char* operation, DWORD errorCode) -> Error {
    return Error(ErrorCode::PlatformFailure,
                 std::string(operation) + " failed with Win32 error " + std::to_string(errorCode),
                 ErrorSubsystem::Platform,
                 NativeErrorCode{.domain = NativeErrorDomain::Win32,
                                 .value = static_cast<std::int64_t>(errorCode)});
}

auto MakeHresultProbeError(const char* operation, HRESULT result) -> Error {
    return Error(ErrorCode::PlatformFailure,
                 std::string(operation) + " failed with HRESULT " +
                     std::to_string(static_cast<std::int64_t>(result)),
                 ErrorSubsystem::Platform,
                 NativeErrorCode{.domain = NativeErrorDomain::HResult,
                                 .value = static_cast<std::int64_t>(result)});
}

auto IsPerMonitorV2Awareness(DPI_AWARENESS_CONTEXT context) noexcept -> bool {
    return context != nullptr && AreDpiAwarenessContextsEqual(
                                     context, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) != FALSE;
}

auto DpiAwarenessName(DPI_AWARENESS_CONTEXT context) -> std::string {
    if (context == nullptr) {
        return "invalid";
    }
    if (AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
        return "per-monitor-v2";
    }
    if (AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE)) {
        return "per-monitor";
    }
    if (AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_SYSTEM_AWARE)) {
        return "system";
    }
    if (AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_UNAWARE_GDISCALED)) {
        return "unaware-gdi-scaled";
    }
    if (AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_UNAWARE)) {
        return "unaware";
    }
    return "unknown";
}

auto QueryWindowClientExtent(HWND window) -> Result<PixelExtent> {
    if (window == nullptr) {
        return Result<PixelExtent>::Err(ErrorCode::InvalidData,
                                        "window client extent requires a valid HWND",
                                        ErrorSubsystem::Platform);
    }
    RECT client{};
    if (!GetClientRect(window, &client)) {
        return Result<PixelExtent>::Err(MakeWin32ProbeError("GetClientRect", GetLastError()));
    }
    const LONG width = client.right - client.left;
    const LONG height = client.bottom - client.top;
    if (width <= 0 || height <= 0) {
        return Result<PixelExtent>::Err(ErrorCode::InvalidState,
                                        "window client extent is zero or negative",
                                        ErrorSubsystem::Platform);
    }
    return Result<PixelExtent>::Ok(PixelExtent{.width = static_cast<std::uint32_t>(width),
                                               .height = static_cast<std::uint32_t>(height)});
}

} // namespace duct::startup_handoff_probe
