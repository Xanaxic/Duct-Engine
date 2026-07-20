#include "captured_window_frame.h"
#include "d3d12_handoff_probe.h"
#include "probe_evidence.h"
#include "probe_options.h"
#include "sdl_workspace_window.h"
#include "vulkan_handoff_probe.h"
#include "win32_probe_support.h"
#include "win32_splash_window.h"

#include "engine/core/error/error.h"
#include "engine/core/io/path_codec.h"

#include <Windows.h>
#include <dwmapi.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace duct::startup_handoff_probe {

namespace {

constexpr std::array<float, 4> kPreparedClearColor = {224.0F / 255.0F, 64.0F / 255.0F,
                                                      16.0F / 255.0F, 1.0F};
constexpr CaptureColor kPreparedCaptureColor{.red = 224, .green = 64, .blue = 16};
constexpr std::array<float, 4> kVisibleClearColor = {16.0F / 255.0F, 128.0F / 255.0F,
                                                     224.0F / 255.0F, 1.0F};
constexpr CaptureColor kVisibleCaptureColor{.red = 16, .green = 128, .blue = 224};
constexpr std::uint64_t kRequiredCaptureMatchPermille = 350;

struct WindowSession final {
    WindowSession(Win32SplashWindow splashValue, SdlRuntime sdlValue,
                  SdlWorkspaceWindow workspaceValue, HWND workspaceHandleValue)
        : splash(std::move(splashValue)), sdl(std::move(sdlValue)),
          workspace(std::move(workspaceValue)), workspaceHandle(workspaceHandleValue) {}

    Win32SplashWindow splash;
    SdlRuntime sdl;
    SdlWorkspaceWindow workspace;
    HWND workspaceHandle = nullptr;
};

[[nodiscard]] auto ExtentText(PixelExtent extent) -> std::string {
    return std::to_string(extent.width) + "x" + std::to_string(extent.height);
}

[[nodiscard]] auto JoinEvidenceList(const std::vector<std::string>& values) -> std::string {
    std::string joined;
    for (std::size_t index = 0; index < values.size(); ++index) {
        if (index != 0) {
            joined += ';';
        }
        joined += values[index];
    }
    return joined;
}

[[nodiscard]] auto RectText(const RECT& rectangle) -> std::string {
    return std::to_string(rectangle.left) + "," + std::to_string(rectangle.top) + "," +
           std::to_string(rectangle.right) + "," + std::to_string(rectangle.bottom);
}

[[nodiscard]] auto HandleText(HWND handle) -> std::string {
    return std::to_string(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(handle)));
}

struct DwmCloakSnapshot final {
    HRESULT queryResult = E_FAIL;
    DWORD flags = 0;

    [[nodiscard]] bool IsCloaked() const noexcept { return flags != 0; }
};

struct DwmCloakOperation final {
    HRESULT setResult = E_FAIL;
    HRESULT flushResult = E_FAIL;
    DwmCloakSnapshot snapshot;
};

[[nodiscard]] auto QueryDwmCloak(HWND window) -> Result<DwmCloakSnapshot> {
    DWORD flags = 0;
    const HRESULT result = DwmGetWindowAttribute(window, DWMWA_CLOAKED, &flags, sizeof(flags));
    if (FAILED(result)) {
        return Result<DwmCloakSnapshot>::Err(
            MakeHresultProbeError("DwmGetWindowAttribute(DWMWA_CLOAKED)", result));
    }
    return Result<DwmCloakSnapshot>::Ok(DwmCloakSnapshot{.queryResult = result, .flags = flags});
}

[[nodiscard]] auto SetDwmCloak(HWND window, bool cloaked) -> Result<DwmCloakOperation> {
    const BOOL value = cloaked ? TRUE : FALSE;
    const HRESULT setResult = DwmSetWindowAttribute(window, DWMWA_CLOAK, &value, sizeof(value));
    if (FAILED(setResult)) {
        return Result<DwmCloakOperation>::Err(
            MakeHresultProbeError("DwmSetWindowAttribute(DWMWA_CLOAK)", setResult));
    }
    const HRESULT flushResult = DwmFlush();
    if (FAILED(flushResult)) {
        return Result<DwmCloakOperation>::Err(
            MakeHresultProbeError("DwmFlush(cloak)", flushResult));
    }
    auto snapshot = QueryDwmCloak(window);
    if (snapshot.IsErr()) {
        return Result<DwmCloakOperation>::Err(std::move(snapshot).TakeError());
    }
    return Result<DwmCloakOperation>::Ok(DwmCloakOperation{
        .setResult = setResult, .flushResult = flushResult, .snapshot = snapshot.Unwrap()});
}

[[nodiscard]] auto RecordFailure(ProbeEvidence& evidence, const Error& error) -> int {
    const std::string formatted = FormatError(error);
    std::fprintf(stderr, "startup_handoff_probe failed: %s\n", formatted.c_str());
    auto eventResult = evidence.Record("probe.failed", {{"error", formatted}});
    if (eventResult.IsErr()) {
        std::fprintf(stderr, "failed to record probe failure: %s\n",
                     std::string(eventResult.GetError().Message()).c_str());
    }
    auto summaryResult = evidence.WriteSummary(false, formatted);
    if (summaryResult.IsErr()) {
        std::fprintf(stderr, "failed to write probe summary: %s\n",
                     std::string(summaryResult.GetError().Message()).c_str());
    }
    return 1;
}

[[nodiscard]] auto RecordProcessFingerprint(ProbeEvidence& evidence) -> Result<void> {
    const DPI_AWARENESS_CONTEXT processContext = GetThreadDpiAwarenessContext();
    auto processEvent = evidence.Record(
        "process.environment",
        {{"dpiAwareness", DpiAwarenessName(processContext)},
         {"perMonitorV2", ToEvidenceString(IsPerMonitorV2Awareness(processContext))},
         {"msvcVersion", std::to_string(_MSC_VER)},
         {"msvcFullVersion", std::to_string(_MSC_FULL_VER)},
         {"cplusplusMacro", std::to_string(__cplusplus)},
         {"msvcLanguage", std::to_string(_MSVC_LANG)},
         {"windowsSdkVersion", DUCT_PROBE_WINDOWS_SDK_VERSION},
         {"windowsMonitorCount", std::to_string(GetSystemMetrics(SM_CMONITORS))}});
    if (processEvent.IsErr()) {
        return processEvent;
    }
    if (!IsPerMonitorV2Awareness(processContext)) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "probe process is not Per-Monitor V2 before the first HWND; manifest is ineffective",
            ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto RecordDisplayFingerprint(ProbeEvidence& evidence, HWND window) -> Result<void> {
    const HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXW monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!GetMonitorInfoW(monitor, &monitorInfo)) {
        return Result<void>::Err(
            MakeWin32ProbeError("GetMonitorInfoW(fingerprint)", GetLastError()));
    }

    DEVMODEW displayMode{};
    displayMode.dmSize = sizeof(displayMode);
    const bool modeAvailable =
        EnumDisplaySettingsW(monitorInfo.szDevice, ENUM_CURRENT_SETTINGS, &displayMode) != FALSE;
    return evidence.Record(
        "display.environment",
        {{"monitorRect", RectText(monitorInfo.rcMonitor)},
         {"workRect", RectText(monitorInfo.rcWork)},
         {"primary", ToEvidenceString((monitorInfo.dwFlags & MONITORINFOF_PRIMARY) != 0)},
         {"dpi", std::to_string(GetDpiForWindow(window))},
         {"refreshHz", modeAvailable ? std::to_string(displayMode.dmDisplayFrequency) : "unknown"},
         {"bitsPerPixel", modeAvailable ? std::to_string(displayMode.dmBitsPerPel) : "unknown"},
         {"modeExtent", modeAvailable ? std::to_string(displayMode.dmPelsWidth) + "x" +
                                            std::to_string(displayMode.dmPelsHeight)
                                      : "unknown"}});
}

[[nodiscard]] auto VerifySplashInteraction(ProbeEvidence& evidence, HWND splashHandle)
    -> Result<void> {
    RECT originalRect{};
    if (!GetWindowRect(splashHandle, &originalRect)) {
        return Result<void>::Err(
            MakeWin32ProbeError("GetWindowRect(splash interaction)", GetLastError()));
    }
    POINT clientCenter{.x = (originalRect.right - originalRect.left) / 2,
                       .y = (originalRect.bottom - originalRect.top) / 2};
    if (!ClientToScreen(splashHandle, &clientCenter)) {
        return Result<void>::Err(
            MakeWin32ProbeError("ClientToScreen(splash interaction)", GetLastError()));
    }
    const LPARAM hitTestPoint = MAKELPARAM(static_cast<std::uint16_t>(clientCenter.x),
                                           static_cast<std::uint16_t>(clientCenter.y));
    DWORD_PTR hitTestResult = 0;
    const auto responseStart = std::chrono::steady_clock::now();
    if (SendMessageTimeoutW(splashHandle, WM_NCHITTEST, 0, hitTestPoint,
                            SMTO_ABORTIFHUNG | SMTO_BLOCK, 1000, &hitTestResult) == 0) {
        return Result<void>::Err(
            MakeWin32ProbeError("SendMessageTimeoutW(splash hit-test)", GetLastError()));
    }
    const auto responseMilliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - responseStart);

    constexpr int kMoveDelta = 12;
    if (!SetWindowPos(splashHandle, nullptr, originalRect.left + kMoveDelta,
                      originalRect.top + kMoveDelta, 0, 0,
                      SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
        return Result<void>::Err(
            MakeWin32ProbeError("SetWindowPos(splash move test)", GetLastError()));
    }
    RECT movedRect{};
    if (!GetWindowRect(splashHandle, &movedRect)) {
        return Result<void>::Err(
            MakeWin32ProbeError("GetWindowRect(splash moved)", GetLastError()));
    }
    const bool moved = movedRect.left != originalRect.left || movedRect.top != originalRect.top;
    if (!SetWindowPos(splashHandle, nullptr, originalRect.left, originalRect.top, 0, 0,
                      SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
        return Result<void>::Err(
            MakeWin32ProbeError("SetWindowPos(splash restore)", GetLastError()));
    }
    const bool noActivateEffective = GetForegroundWindow() != splashHandle;
    auto eventResult = evidence.Record(
        "splash.interaction", {{"hitTest", std::to_string(hitTestResult)},
                               {"hitTestIsCaption", ToEvidenceString(hitTestResult == HTCAPTION)},
                               {"messageResponseMs", std::to_string(responseMilliseconds.count())},
                               {"moveAccepted", ToEvidenceString(moved)},
                               {"noActivateEffective", ToEvidenceString(noActivateEffective)}});
    if (eventResult.IsErr()) {
        return eventResult;
    }
    if (hitTestResult != HTCAPTION || !moved || !noActivateEffective) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "native Splash did not satisfy draggable-window contract",
                                 ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CreateWindowSession(const ProbeOptions& options, ProbeEvidence& evidence,
                                       std::wstring_view initialStatus) -> Result<WindowSession> {
    auto processResult = RecordProcessFingerprint(evidence);
    if (processResult.IsErr()) {
        return Result<WindowSession>::Err(std::move(processResult).TakeError());
    }

    auto splashResult = Win32SplashWindow::Create(options.backgroundPath, initialStatus);
    if (splashResult.IsErr()) {
        return Result<WindowSession>::Err(std::move(splashResult).TakeError());
    }
    auto splash = std::move(splashResult).Unwrap();
    const HWND splashHandle = splash.NativeHandle();
    if (splashHandle == nullptr || !IsWindow(splashHandle)) {
        return Result<WindowSession>::Err(ErrorCode::InvalidState,
                                          "native Splash did not retain a valid HWND",
                                          ErrorSubsystem::Platform);
    }
    auto splashExtent = QueryWindowClientExtent(splashHandle);
    if (splashExtent.IsErr()) {
        return Result<WindowSession>::Err(std::move(splashExtent).TakeError());
    }
    auto splashEvent = evidence.Record(
        "splash.visible",
        {{"dpi", std::to_string(GetDpiForWindow(splashHandle))},
         {"awareness", DpiAwarenessName(GetWindowDpiAwarenessContext(splashHandle))},
         {"clientExtent", ExtentText(splashExtent.Unwrap())},
         {"topmost",
          ToEvidenceString((GetWindowLongPtrW(splashHandle, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0)},
         {"noActivate", ToEvidenceString((GetWindowLongPtrW(splashHandle, GWL_EXSTYLE) &
                                          WS_EX_NOACTIVATE) != 0)}});
    if (splashEvent.IsErr()) {
        return Result<WindowSession>::Err(std::move(splashEvent).TakeError());
    }
    auto interactionResult = VerifySplashInteraction(evidence, splashHandle);
    if (interactionResult.IsErr()) {
        return Result<WindowSession>::Err(std::move(interactionResult).TakeError());
    }
    if (!IsPerMonitorV2Awareness(GetWindowDpiAwarenessContext(splashHandle))) {
        return Result<WindowSession>::Err(ErrorCode::InvalidState,
                                          "native Splash HWND is not Per-Monitor V2",
                                          ErrorSubsystem::Platform);
    }

    auto sdlResult = SdlRuntime::Create();
    if (sdlResult.IsErr()) {
        return Result<WindowSession>::Err(std::move(sdlResult).TakeError());
    }
    auto sdl = std::move(sdlResult).Unwrap();
    auto workspaceResult = SdlWorkspaceWindow::Create(options.mode);
    if (workspaceResult.IsErr()) {
        return Result<WindowSession>::Err(std::move(workspaceResult).TakeError());
    }
    auto workspace = std::move(workspaceResult).Unwrap();
    auto workspaceHandleResult = workspace.NativeHandle();
    if (workspaceHandleResult.IsErr()) {
        return Result<WindowSession>::Err(std::move(workspaceHandleResult).TakeError());
    }
    auto logicalExtent = workspace.LogicalExtent();
    if (logicalExtent.IsErr()) {
        return Result<WindowSession>::Err(std::move(logicalExtent).TakeError());
    }
    auto pixelExtent = workspace.PixelExtentValue();
    if (pixelExtent.IsErr()) {
        return Result<WindowSession>::Err(std::move(pixelExtent).TakeError());
    }

    const HWND workspaceHandle = workspaceHandleResult.Unwrap();
    auto workspaceEvent = evidence.Record(
        "workspace.created_hidden",
        {{"hidden", ToEvidenceString(workspace.IsHidden())},
         {"logicalExtent", ExtentText(logicalExtent.Unwrap())},
         {"pixelExtent", ExtentText(pixelExtent.Unwrap())},
         {"dpi", std::to_string(GetDpiForWindow(workspaceHandle))},
         {"awareness", DpiAwarenessName(GetWindowDpiAwarenessContext(workspaceHandle))},
         {"nativeIdentity", HandleText(workspaceHandle)}});
    if (workspaceEvent.IsErr()) {
        return Result<WindowSession>::Err(std::move(workspaceEvent).TakeError());
    }
    if (!workspace.IsHidden()) {
        return Result<WindowSession>::Err(ErrorCode::InvalidState,
                                          "workspace became visible before a prepared Present",
                                          ErrorSubsystem::Platform);
    }
    if (!IsPerMonitorV2Awareness(GetWindowDpiAwarenessContext(workspaceHandle))) {
        return Result<WindowSession>::Err(ErrorCode::InvalidState,
                                          "SDL Workspace HWND is not Per-Monitor V2",
                                          ErrorSubsystem::Platform);
    }
    auto displayResult = RecordDisplayFingerprint(evidence, workspaceHandle);
    if (displayResult.IsErr()) {
        return Result<WindowSession>::Err(std::move(displayResult).TakeError());
    }
    return Result<WindowSession>::Ok(
        WindowSession{std::move(splash), std::move(sdl), std::move(workspace), workspaceHandle});
}

[[nodiscard]] auto RunWindowFoundation(const ProbeOptions& options, ProbeEvidence& evidence)
    -> Result<void> {
    auto sessionResult = CreateWindowSession(options, evidence, L"Validating window foundation");
    if (sessionResult.IsErr()) {
        return Result<void>::Err(std::move(sessionResult).TakeError());
    }
    auto session = std::move(sessionResult).Unwrap();
    auto updateResult =
        session.splash.UpdateStatus(L"Window-only foundation ready; Workspace remains hidden");
    if (updateResult.IsErr()) {
        return updateResult;
    }
    auto observeResult = session.sdl.ObserveFor(options.observationDuration);
    if (observeResult.IsErr()) {
        return observeResult;
    }
    auto observedEvent = evidence.Record(
        "foundation.observation_complete",
        {{"durationMs", std::to_string(options.observationDuration.count())},
         {"workspaceStillHidden", ToEvidenceString(session.workspace.IsHidden())},
         {"splashClosedByUser", ToEvidenceString(session.splash.WasClosedByUser())}});
    if (observedEvent.IsErr()) {
        return observedEvent;
    }
    if (!session.workspace.IsHidden()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "workspace visibility changed during window-only observation",
                                 ErrorSubsystem::Platform);
    }
    auto closeResult = session.splash.Close();
    if (closeResult.IsErr()) {
        return closeResult;
    }
    return evidence.Record("foundation.complete");
}

[[nodiscard]] auto RecordVulkanPresent(ProbeEvidence& evidence, std::string_view eventName,
                                       const VulkanPresentObservation& observation)
    -> Result<void> {
    return evidence.Record(
        eventName,
        {{"acquireResult", VulkanResultName(observation.acquireResult)},
         {"acquireResultRaw", std::to_string(static_cast<std::int32_t>(observation.acquireResult))},
         {"queuePresentResult", VulkanResultName(observation.queuePresentResult)},
         {"queuePresentResultRaw",
          std::to_string(static_cast<std::int32_t>(observation.queuePresentResult))},
         {"swapchainPresentResult", VulkanResultName(observation.swapchainPresentResult)},
         {"swapchainPresentResultRaw",
          std::to_string(static_cast<std::int32_t>(observation.swapchainPresentResult))},
         {"queueIdleResult", VulkanResultName(observation.queueIdleResult)},
         {"classifiedOutcome", VulkanPresentDispositionName(observation.disposition)},
         {"imageIndex", std::to_string(observation.imageIndex)},
         {"presentedExtent", ExtentText(observation.presentedExtent)},
         {"surfaceIdentity", std::to_string(observation.surfaceIdentity)},
         {"swapchainIdentity", std::to_string(observation.swapchainIdentity)},
         {"surfaceGeneration", std::to_string(observation.surfaceGeneration)}});
}

[[nodiscard]] auto RequirePresented(const VulkanPresentObservation& observation,
                                    std::string_view phase) -> Result<void> {
    if (observation.disposition == VulkanPresentDisposition::NotPresentedOutOfDate) {
        return Result<void>::Err(
            Error(ErrorCode::SwapchainOutOfDate,
                  std::string(phase) + " did not present because the swapchain is out of date",
                  ErrorSubsystem::Rendering,
                  NativeErrorCode{.domain = NativeErrorDomain::Vulkan,
                                  .value = VK_ERROR_OUT_OF_DATE_KHR}));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto HresultHex(HRESULT result) -> std::string {
    std::ostringstream stream;
    stream << "0x" << std::hex << std::uppercase << static_cast<std::uint32_t>(result);
    return stream.str();
}

[[nodiscard]] auto D3D12DriverVersionText(const D3D12EnvironmentSnapshot& environment)
    -> std::string {
    return std::to_string(HIWORD(environment.driverVersionHigh)) + "." +
           std::to_string(LOWORD(environment.driverVersionHigh)) + "." +
           std::to_string(HIWORD(environment.driverVersionLow)) + "." +
           std::to_string(LOWORD(environment.driverVersionLow));
}

[[nodiscard]] auto RecordD3D12Present(ProbeEvidence& evidence, std::string_view eventName,
                                      const D3D12PresentObservation& observation) -> Result<void> {
    return evidence.Record(
        eventName,
        {{"presentHresult", std::to_string(static_cast<std::int32_t>(observation.presentResult))},
         {"presentHresultHex", HresultHex(observation.presentResult)},
         {"classifiedOutcome", D3D12PresentDispositionName(observation.disposition)},
         {"backBufferIndexBefore", std::to_string(observation.backBufferIndexBefore)},
         {"backBufferIndexAfter", std::to_string(observation.backBufferIndexAfter)},
         {"fenceValue", std::to_string(observation.fenceValue)},
         {"targetExtent", ExtentText(observation.targetExtent)},
         {"windowIdentity", std::to_string(observation.windowIdentity)},
         {"swapchainIdentity", std::to_string(observation.swapchainIdentity)},
         {"surfaceGeneration", std::to_string(observation.surfaceGeneration)}});
}

[[nodiscard]] auto RequireD3D12Presented(const D3D12PresentObservation& observation,
                                         std::string_view phase) -> Result<void> {
    if (observation.disposition == D3D12PresentDisposition::Presented) {
        return Result<void>::Ok();
    }
    return Result<void>::Err(
        Error(ErrorCode::BackendFailure,
              std::string(phase) + " did not produce an exact D3D12 S_OK Present; outcome=" +
                  D3D12PresentDispositionName(observation.disposition) +
                  ", HRESULT=" + HresultHex(observation.presentResult),
              ErrorSubsystem::Rendering,
              NativeErrorCode{.domain = NativeErrorDomain::HResult,
                              .value = static_cast<std::int64_t>(observation.presentResult)}));
}

struct ComposedFrameAssessment final {
    bool expectedColorMatched = false;
    bool workspaceObservable = false;
};

struct WindowVisibilitySamples final {
    std::uint32_t workspace = 0;
    std::uint32_t allowedOverlay = 0;
    std::uint32_t other = 0;
    std::string topLevelHandles;
};

[[nodiscard]] auto SampleWindowVisibility(HWND workspaceHandle, HWND allowedOverlay)
    -> Result<WindowVisibilitySamples> {
    RECT client{};
    if (!GetClientRect(workspaceHandle, &client)) {
        return Result<WindowVisibilitySamples>::Err(
            MakeWin32ProbeError("GetClientRect(visibility samples)", GetLastError()));
    }
    constexpr LONG kInset = 16;
    const LONG right = std::max(client.left, client.right - kInset - 1);
    const LONG bottom = std::max(client.top, client.bottom - kInset - 1);
    std::array<POINT, 4> points = {
        POINT{.x = client.left + kInset, .y = client.top + kInset},
        POINT{.x = right, .y = client.top + kInset},
        POINT{.x = client.left + kInset, .y = bottom},
        POINT{.x = right, .y = bottom},
    };

    WindowVisibilitySamples samples;
    for (std::size_t index = 0; index < points.size(); ++index) {
        if (!ClientToScreen(workspaceHandle, &points[index])) {
            return Result<WindowVisibilitySamples>::Err(
                MakeWin32ProbeError("ClientToScreen(visibility sample)", GetLastError()));
        }
        const HWND sampled = WindowFromPoint(points[index]);
        const HWND topLevel = sampled == nullptr ? nullptr : GetAncestor(sampled, GA_ROOT);
        if (index != 0) {
            samples.topLevelHandles += ',';
        }
        samples.topLevelHandles += HandleText(topLevel);
        if (topLevel == workspaceHandle) {
            ++samples.workspace;
        } else if (allowedOverlay != nullptr && topLevel == allowedOverlay) {
            ++samples.allowedOverlay;
        } else {
            ++samples.other;
        }
    }
    return Result<WindowVisibilitySamples>::Ok(std::move(samples));
}

[[nodiscard]] auto CaptureAndRecord(ProbeEvidence& evidence, HWND workspaceHandle,
                                    HWND allowedOverlay, std::string_view eventName,
                                    std::string_view fileName, CaptureColor expectedColor)
    -> Result<ComposedFrameAssessment> {
    constexpr std::uint32_t kRequiredWorkspaceSamples = 3;
    auto initialVisibilityResult = SampleWindowVisibility(workspaceHandle, allowedOverlay);
    if (initialVisibilityResult.IsErr()) {
        return Result<ComposedFrameAssessment>::Err(std::move(initialVisibilityResult).TakeError());
    }
    const WindowVisibilitySamples initialVisibility = initialVisibilityResult.Unwrap();
    WindowVisibilitySamples visibility = initialVisibility;
    const bool initialWorkspaceObservable =
        initialVisibility.workspace >= kRequiredWorkspaceSamples;
    const bool workspaceWasTopmost =
        (GetWindowLongPtrW(workspaceHandle, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    const HWND foregroundBeforeCapture = GetForegroundWindow();
    bool visibilityOverrideApplied = false;
    HRESULT overrideFlushResult = S_OK;
    if (!initialWorkspaceObservable) {
        visibilityOverrideApplied = true;
        if (!SetWindowPos(workspaceHandle, HWND_TOPMOST, 0, 0, 0, 0,
                          SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
            return Result<ComposedFrameAssessment>::Err(
                MakeWin32ProbeError("SetWindowPos(capture visibility override)", GetLastError()));
        }
        if (allowedOverlay != nullptr && IsWindow(allowedOverlay) &&
            !SetWindowPos(allowedOverlay, HWND_TOPMOST, 0, 0, 0, 0,
                          SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
            (void)SetWindowPos(workspaceHandle, workspaceWasTopmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                               0, 0, 0, 0,
                               SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            return Result<ComposedFrameAssessment>::Err(
                MakeWin32ProbeError("SetWindowPos(capture overlay order)", GetLastError()));
        }
        overrideFlushResult = DwmFlush();
        if (FAILED(overrideFlushResult)) {
            (void)SetWindowPos(workspaceHandle, workspaceWasTopmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                               0, 0, 0, 0,
                               SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            return Result<ComposedFrameAssessment>::Err(MakeHresultProbeError(
                "DwmFlush(capture visibility override)", overrideFlushResult));
        }
        auto captureVisibilityResult = SampleWindowVisibility(workspaceHandle, allowedOverlay);
        if (captureVisibilityResult.IsErr()) {
            (void)SetWindowPos(workspaceHandle, workspaceWasTopmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                               0, 0, 0, 0,
                               SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            return Result<ComposedFrameAssessment>::Err(
                std::move(captureVisibilityResult).TakeError());
        }
        visibility = captureVisibilityResult.Unwrap();
    }
    const bool workspaceObservable = visibility.workspace >= kRequiredWorkspaceSamples;
    const std::filesystem::path outputPath = evidence.RunDirectory() / std::string{fileName};
    auto captureResult = CaptureWindowClientBmp(workspaceHandle, outputPath, expectedColor, 16);
    bool visibilityRestoreSucceeded = true;
    if (visibilityOverrideApplied) {
        visibilityRestoreSucceeded =
            SetWindowPos(workspaceHandle, workspaceWasTopmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0,
                         0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER) != FALSE;
        if (allowedOverlay != nullptr && IsWindow(allowedOverlay)) {
            visibilityRestoreSucceeded = SetWindowPos(allowedOverlay, HWND_TOPMOST, 0, 0, 0, 0,
                                                      SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE |
                                                          SWP_NOOWNERZORDER) != FALSE &&
                                         visibilityRestoreSucceeded;
        }
    }
    const bool foregroundPreserved = foregroundBeforeCapture == GetForegroundWindow();
    if (captureResult.IsErr()) {
        return Result<ComposedFrameAssessment>::Err(std::move(captureResult).TakeError());
    }
    if (!visibilityRestoreSucceeded) {
        return Result<ComposedFrameAssessment>::Err(
            ErrorCode::PlatformFailure, "failed to restore capture-only Workspace Z-order",
            ErrorSubsystem::Platform);
    }
    const CapturedWindowFrame capture = captureResult.Unwrap();
    const std::uint64_t matchPermille =
        capture.totalPixelCount == 0
            ? 0
            : (capture.matchingPixelCount * 1000ULL) / capture.totalPixelCount;
    auto eventResult = evidence.Record(
        eventName, {{"artifact", std::string{fileName}},
                    {"captureTool", "win32-gdi-bitblt-v1"},
                    {"extent", ExtentText(capture.extent)},
                    {"matchingPixels", std::to_string(capture.matchingPixelCount)},
                    {"totalPixels", std::to_string(capture.totalPixelCount)},
                    {"matchPermille", std::to_string(matchPermille)},
                    {"requiredMatchPermille", std::to_string(kRequiredCaptureMatchPermille)},
                    {"initialWorkspaceObservable", ToEvidenceString(initialWorkspaceObservable)},
                    {"visibilityOverrideApplied", ToEvidenceString(visibilityOverrideApplied)},
                    {"captureOverrideDwmFlushHresult", std::to_string(overrideFlushResult)},
                    {"workspaceObservable", ToEvidenceString(workspaceObservable)},
                    {"workspaceVisibilitySamples", std::to_string(visibility.workspace)},
                    {"allowedOverlaySamples", std::to_string(visibility.allowedOverlay)},
                    {"otherWindowSamples", std::to_string(visibility.other)},
                    {"sampledTopLevelHandles", visibility.topLevelHandles},
                    {"zOrderRestoreSucceeded", ToEvidenceString(visibilityRestoreSucceeded)},
                    {"foregroundPreserved", ToEvidenceString(foregroundPreserved)}});
    if (eventResult.IsErr()) {
        return Result<ComposedFrameAssessment>::Err(std::move(eventResult).TakeError());
    }
    if (!workspaceObservable || !foregroundPreserved) {
        return Result<ComposedFrameAssessment>::Err(
            ErrorCode::InvalidState,
            "capture visibility override did not expose Workspace without changing foreground",
            ErrorSubsystem::Platform);
    }
    return Result<ComposedFrameAssessment>::Ok(ComposedFrameAssessment{
        .expectedColorMatched = matchPermille >= kRequiredCaptureMatchPermille,
        .workspaceObservable = workspaceObservable,
    });
}

[[nodiscard]] auto WriteVulkanValidationEvidence(ProbeEvidence& evidence,
                                                 const VulkanHandoffProbe& vulkan) -> Result<void> {
    const std::vector<VulkanValidationMessage> messages = vulkan.CopyValidationMessages();
    std::ostringstream rawLog;
    for (std::size_t index = 0; index < messages.size(); ++index) {
        const VulkanValidationMessage& message = messages[index];
        rawLog << '[' << index << "] severity=" << VulkanValidationSeverityName(message.severity)
               << " type=" << message.type << " id=" << message.idNumber
               << " name=" << message.idName << '\n'
               << message.message << "\n\n";
        auto messageEvent =
            evidence.Record("vulkan.validation_message",
                            {{"index", std::to_string(index)},
                             {"severity", VulkanValidationSeverityName(message.severity)},
                             {"type", std::to_string(message.type)},
                             {"idNumber", std::to_string(message.idNumber)},
                             {"idName", message.idName},
                             {"message", message.message}});
        if (messageEvent.IsErr()) {
            return messageEvent;
        }
    }
    if (messages.empty()) {
        rawLog << "No Vulkan validation messages were emitted.\n";
    }
    auto artifactResult = evidence.WriteTextArtifact("vulkan-validation.log", rawLog.str());
    if (artifactResult.IsErr()) {
        return artifactResult;
    }
    const std::uint32_t errorCount = vulkan.ValidationErrorCount();
    const std::uint32_t warningCount = vulkan.ValidationWarningCount();
    auto summaryEvent =
        evidence.Record("vulkan.validation_summary",
                        {{"enabled", ToEvidenceString(vulkan.Environment().validationEnabled)},
                         {"messageCount", std::to_string(messages.size())},
                         {"warningCount", std::to_string(warningCount)},
                         {"errorCount", std::to_string(errorCount)},
                         {"artifact", "vulkan-validation.log"}});
    if (summaryEvent.IsErr()) {
        return summaryEvent;
    }
    if (warningCount != 0 || errorCount != 0) {
        return Result<void>::Err(ErrorCode::BackendFailure,
                                 "Vulkan validation reported one or more warnings/errors",
                                 ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto WriteD3D12DebugEvidence(ProbeEvidence& evidence, const D3D12HandoffProbe& d3d12)
    -> Result<void> {
    auto messagesResult = d3d12.CopyDebugMessages();
    if (messagesResult.IsErr()) {
        return Result<void>::Err(std::move(messagesResult).TakeError());
    }
    const std::vector<D3D12DebugMessage> messages = std::move(messagesResult).Unwrap();
    std::uint32_t corruptionCount = 0;
    std::uint32_t errorCount = 0;
    std::uint32_t warningCount = 0;
    std::ostringstream rawLog;
    for (std::size_t index = 0; index < messages.size(); ++index) {
        const D3D12DebugMessage& message = messages[index];
        if (message.severity == D3D12_MESSAGE_SEVERITY_CORRUPTION) {
            ++corruptionCount;
        } else if (message.severity == D3D12_MESSAGE_SEVERITY_ERROR) {
            ++errorCount;
        } else if (message.severity == D3D12_MESSAGE_SEVERITY_WARNING) {
            ++warningCount;
        }
        rawLog << '[' << index << "] source=" << message.source
               << " severity=" << D3D12MessageSeverityName(message.severity)
               << " category=" << message.category << " id=" << message.id << '\n'
               << message.description << "\n\n";
        auto messageEvent = evidence.Record(
            "d3d12.debug_message", {{"index", std::to_string(index)},
                                    {"source", message.source},
                                    {"severity", D3D12MessageSeverityName(message.severity)},
                                    {"category", std::to_string(message.category)},
                                    {"id", std::to_string(message.id)},
                                    {"message", message.description}});
        if (messageEvent.IsErr()) {
            return messageEvent;
        }
    }
    if (messages.empty()) {
        rawLog << "No D3D12 or DXGI debug messages were emitted.\n";
    }
    auto artifactResult = evidence.WriteTextArtifact("d3d12-debug.log", rawLog.str());
    if (artifactResult.IsErr()) {
        return artifactResult;
    }
    auto summaryEvent =
        evidence.Record("d3d12.debug_summary",
                        {{"enabled", ToEvidenceString(d3d12.Environment().debugLayerEnabled)},
                         {"messageCount", std::to_string(messages.size())},
                         {"corruptionCount", std::to_string(corruptionCount)},
                         {"errorCount", std::to_string(errorCount)},
                         {"warningCount", std::to_string(warningCount)},
                         {"artifact", "d3d12-debug.log"}});
    if (summaryEvent.IsErr()) {
        return summaryEvent;
    }
    if (corruptionCount != 0 || errorCount != 0 || warningCount != 0) {
        return Result<void>::Err(ErrorCode::BackendFailure,
                                 "D3D12/DXGI debug layers reported warnings or errors",
                                 ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto RunVulkanHandoff(const ProbeOptions& options, ProbeEvidence& evidence)
    -> Result<void> {
    auto sessionResult =
        CreateWindowSession(options, evidence, L"Creating Vulkan hidden presentation surface");
    if (sessionResult.IsErr()) {
        return Result<void>::Err(std::move(sessionResult).TakeError());
    }
    auto session = std::move(sessionResult).Unwrap();

    auto drawableExtent = session.workspace.PixelExtentValue();
    if (drawableExtent.IsErr()) {
        return Result<void>::Err(std::move(drawableExtent).TakeError());
    }
    if (options.revealMechanism == DeferredRevealMechanism::LayeredAlpha) {
        const LONG_PTR originalStyle = GetWindowLongPtrW(session.workspaceHandle, GWL_EXSTYLE);
        SetLastError(ERROR_SUCCESS);
        const LONG_PTR previousStyle =
            SetWindowLongPtrW(session.workspaceHandle, GWL_EXSTYLE, originalStyle | WS_EX_LAYERED);
        if (previousStyle == 0 && GetLastError() != ERROR_SUCCESS) {
            return Result<void>::Err(
                MakeWin32ProbeError("SetWindowLongPtrW(WS_EX_LAYERED)", GetLastError()));
        }
        constexpr BYTE kDeferredAlpha = 1;
        if (!SetLayeredWindowAttributes(session.workspaceHandle, 0, kDeferredAlpha, LWA_ALPHA)) {
            return Result<void>::Err(
                MakeWin32ProbeError("SetLayeredWindowAttributes(deferred)", GetLastError()));
        }
    }
    auto vulkanResult = VulkanHandoffProbe::Create(session.workspace.Get(), drawableExtent.Unwrap(),
                                                   options.enableValidation);
    if (vulkanResult.IsErr()) {
        return Result<void>::Err(std::move(vulkanResult).TakeError());
    }
    auto vulkan = std::move(vulkanResult).Unwrap();
    RECT finalWorkspaceRect{};
    if (!GetWindowRect(session.workspaceHandle, &finalWorkspaceRect)) {
        return Result<void>::Err(
            MakeWin32ProbeError("GetWindowRect(final Workspace geometry)", GetLastError()));
    }
    const UINT workspaceDpiAtCreate = GetDpiForWindow(session.workspaceHandle);
    const VulkanEnvironmentSnapshot& environment = vulkan.Environment();
    auto createEvent = evidence.Record(
        "vulkan.backend_created",
        {{"deviceName", environment.deviceName},
         {"deviceType", VulkanDeviceTypeName(environment.deviceType)},
         {"driverName", environment.driverName},
         {"driverInfo", environment.driverInfo},
         {"vendorId", std::to_string(environment.vendorId)},
         {"deviceId", std::to_string(environment.deviceId)},
         {"driverVersionRaw", std::to_string(environment.driverVersion)},
         {"driverIdRaw", std::to_string(environment.driverId)},
         {"requestedApiVersion", VulkanVersionText(environment.requestedApiVersion)},
         {"deviceApiVersion", VulkanVersionText(environment.deviceApiVersion)},
         {"loaderApiVersion", VulkanVersionText(environment.loaderApiVersion)},
         {"headerApiVersion", VulkanVersionText(environment.headerApiVersion)},
         {"enabledInstanceExtensionCount",
          std::to_string(environment.enabledInstanceExtensions.size())},
         {"enabledInstanceExtensions", JoinEvidenceList(environment.enabledInstanceExtensions)},
         {"enabledDeviceExtensionCount",
          std::to_string(environment.enabledDeviceExtensions.size())},
         {"enabledDeviceExtensions", JoinEvidenceList(environment.enabledDeviceExtensions)},
         {"enabledLayerCount", std::to_string(environment.enabledLayers.size())},
         {"enabledLayers", JoinEvidenceList(environment.enabledLayers)},
         {"enabledCoreFeatureCount", std::to_string(environment.enabledCoreFeatureCount)},
         {"graphicsQueueFamily", std::to_string(environment.graphicsQueueFamily)},
         {"presentQueueFamily", std::to_string(environment.presentQueueFamily)},
         {"imageCount", std::to_string(environment.imageCount)},
         {"surfaceFormatRaw", std::to_string(static_cast<std::int32_t>(environment.surfaceFormat))},
         {"colorSpaceRaw", std::to_string(static_cast<std::int32_t>(environment.colorSpace))},
         {"presentMode", VulkanPresentModeName(environment.presentMode)},
         {"presentModeRaw", std::to_string(static_cast<std::int32_t>(environment.presentMode))},
         {"validationEnabled", ToEvidenceString(environment.validationEnabled)},
         {"swapchainExtent", ExtentText(vulkan.Extent())},
         {"surfaceIdentity", std::to_string(vulkan.SurfaceIdentity())},
         {"swapchainIdentity", std::to_string(vulkan.SwapchainIdentity())},
         {"surfaceGeneration", std::to_string(vulkan.SurfaceGeneration())}});
    if (createEvent.IsErr()) {
        return createEvent;
    }

    const std::uint64_t surfaceAtCreate = vulkan.SurfaceIdentity();
    const std::uint64_t swapchainAtCreate = vulkan.SwapchainIdentity();
    const std::uint64_t generationAtCreate = vulkan.SurfaceGeneration();
    if (options.revealMechanism == DeferredRevealMechanism::DwmCloak) {
        auto cloakStatusResult =
            session.splash.UpdateStatus(L"Preparing compositor-cloaked Workspace");
        if (cloakStatusResult.IsErr()) {
            return cloakStatusResult;
        }
        auto cloakResult = SetDwmCloak(session.workspaceHandle, true);
        if (cloakResult.IsErr()) {
            return Result<void>::Err(std::move(cloakResult).TakeError());
        }
        const HWND foregroundBeforeDeferredShow = GetForegroundWindow();
        auto showResult = session.workspace.ShowNoActivate();
        if (showResult.IsErr()) {
            return showResult;
        }
        auto deferredPump = session.sdl.ObserveFor(std::chrono::milliseconds{120});
        if (deferredPump.IsErr()) {
            return deferredPump;
        }
        auto cloakedSnapshot = QueryDwmCloak(session.workspaceHandle);
        if (cloakedSnapshot.IsErr()) {
            return Result<void>::Err(std::move(cloakedSnapshot).TakeError());
        }
        const HWND foregroundAfterDeferredShow = GetForegroundWindow();
        const bool identityStable = surfaceAtCreate == vulkan.SurfaceIdentity() &&
                                    swapchainAtCreate == vulkan.SwapchainIdentity() &&
                                    generationAtCreate == vulkan.SurfaceGeneration();
        auto deferredEvent = evidence.Record(
            "workspace.compositor_deferred",
            {{"mechanism", DeferredRevealMechanismName(options.revealMechanism)},
             {"dwmSetHresult", std::to_string(cloakResult.Unwrap().setResult)},
             {"dwmFlushHresult", std::to_string(cloakResult.Unwrap().flushResult)},
             {"dwmInitialQueryHresult", std::to_string(cloakResult.Unwrap().snapshot.queryResult)},
             {"dwmInitialCloakFlags", std::to_string(cloakResult.Unwrap().snapshot.flags)},
             {"dwmVisibleQueryHresult", std::to_string(cloakedSnapshot.Unwrap().queryResult)},
             {"dwmVisibleCloakFlags", std::to_string(cloakedSnapshot.Unwrap().flags)},
             {"nativeVisible", ToEvidenceString(IsWindowVisible(session.workspaceHandle) != FALSE)},
             {"sdlHidden", ToEvidenceString(session.workspace.IsHidden())},
             {"surfaceIdentityStable", ToEvidenceString(identityStable)},
             {"foregroundBeforeShow", HandleText(foregroundBeforeDeferredShow)},
             {"foregroundAfterShow", HandleText(foregroundAfterDeferredShow)},
             {"noActivatePreserved",
              ToEvidenceString(foregroundBeforeDeferredShow == foregroundAfterDeferredShow)}});
        if (deferredEvent.IsErr()) {
            return deferredEvent;
        }
        if (!IsWindowVisible(session.workspaceHandle) || session.workspace.IsHidden() ||
            !cloakedSnapshot.Unwrap().IsCloaked() || !identityStable ||
            foregroundBeforeDeferredShow != foregroundAfterDeferredShow) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "DWM-cloaked deferred Workspace did not preserve visibility, identity, or focus "
                "invariants",
                ErrorSubsystem::Platform);
        }
    } else if (options.revealMechanism == DeferredRevealMechanism::OffscreenVisible) {
        const int virtualTop = GetSystemMetrics(SM_YVIRTUALSCREEN);
        const int windowHeight = finalWorkspaceRect.bottom - finalWorkspaceRect.top;
        constexpr int kOffscreenMargin = 64;
        const int offscreenY = virtualTop - windowHeight - kOffscreenMargin;
        if (!SetWindowPos(session.workspaceHandle, nullptr, finalWorkspaceRect.left, offscreenY, 0,
                          0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
            return Result<void>::Err(
                MakeWin32ProbeError("SetWindowPos(offscreen deferred Workspace)", GetLastError()));
        }
        RECT offscreenRect{};
        if (!GetWindowRect(session.workspaceHandle, &offscreenRect)) {
            return Result<void>::Err(
                MakeWin32ProbeError("GetWindowRect(offscreen Workspace)", GetLastError()));
        }
        const HWND foregroundBeforeDeferredShow = GetForegroundWindow();
        auto showResult = session.workspace.ShowNoActivate();
        if (showResult.IsErr()) {
            return showResult;
        }
        auto deferredPump = session.sdl.ObserveFor(std::chrono::milliseconds{120});
        if (deferredPump.IsErr()) {
            return deferredPump;
        }
        const HWND foregroundAfterDeferredShow = GetForegroundWindow();
        const bool entirelyOutsideVirtualDesktop = offscreenRect.bottom <= virtualTop;
        const bool identityStable = surfaceAtCreate == vulkan.SurfaceIdentity() &&
                                    swapchainAtCreate == vulkan.SwapchainIdentity() &&
                                    generationAtCreate == vulkan.SurfaceGeneration();
        const bool dpiStable = GetDpiForWindow(session.workspaceHandle) == workspaceDpiAtCreate;
        auto deferredEvent = evidence.Record(
            "workspace.offscreen_deferred",
            {{"mechanism", DeferredRevealMechanismName(options.revealMechanism)},
             {"finalWindowRect", RectText(finalWorkspaceRect)},
             {"offscreenWindowRect", RectText(offscreenRect)},
             {"virtualDesktopTop", std::to_string(virtualTop)},
             {"entirelyOutsideVirtualDesktop", ToEvidenceString(entirelyOutsideVirtualDesktop)},
             {"nativeVisible", ToEvidenceString(IsWindowVisible(session.workspaceHandle) != FALSE)},
             {"sdlHidden", ToEvidenceString(session.workspace.IsHidden())},
             {"surfaceIdentityStable", ToEvidenceString(identityStable)},
             {"dpiStable", ToEvidenceString(dpiStable)},
             {"foregroundBeforeShow", HandleText(foregroundBeforeDeferredShow)},
             {"foregroundAfterShow", HandleText(foregroundAfterDeferredShow)},
             {"noActivatePreserved",
              ToEvidenceString(foregroundBeforeDeferredShow == foregroundAfterDeferredShow)}});
        if (deferredEvent.IsErr()) {
            return deferredEvent;
        }
        if (!entirelyOutsideVirtualDesktop || !IsWindowVisible(session.workspaceHandle) ||
            session.workspace.IsHidden() || !identityStable || !dpiStable ||
            foregroundBeforeDeferredShow != foregroundAfterDeferredShow) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "offscreen-visible deferred Workspace did not preserve geometry, identity, DPI, "
                "or focus invariants",
                ErrorSubsystem::Platform);
        }
    } else if (options.revealMechanism == DeferredRevealMechanism::LayeredAlpha) {
        const HWND foregroundBeforeDeferredShow = GetForegroundWindow();
        auto showResult = session.workspace.ShowNoActivate();
        if (showResult.IsErr()) {
            return showResult;
        }
        auto deferredPump = session.sdl.ObserveFor(std::chrono::milliseconds{120});
        if (deferredPump.IsErr()) {
            return deferredPump;
        }
        COLORREF colorKey = 0;
        BYTE alpha = 0;
        DWORD layeredFlags = 0;
        if (!GetLayeredWindowAttributes(session.workspaceHandle, &colorKey, &alpha,
                                        &layeredFlags)) {
            return Result<void>::Err(
                MakeWin32ProbeError("GetLayeredWindowAttributes(deferred)", GetLastError()));
        }
        const HWND foregroundAfterDeferredShow = GetForegroundWindow();
        const bool identityStable = surfaceAtCreate == vulkan.SurfaceIdentity() &&
                                    swapchainAtCreate == vulkan.SwapchainIdentity() &&
                                    generationAtCreate == vulkan.SurfaceGeneration();
        const bool dpiStable = GetDpiForWindow(session.workspaceHandle) == workspaceDpiAtCreate;
        constexpr BYTE kExpectedDeferredAlpha = 1;
        const bool alphaDeferred =
            (layeredFlags & LWA_ALPHA) != 0 && alpha == kExpectedDeferredAlpha;
        auto deferredEvent = evidence.Record(
            "workspace.layered_alpha_deferred",
            {{"mechanism", DeferredRevealMechanismName(options.revealMechanism)},
             {"alpha", std::to_string(alpha)},
             {"layeredFlags", std::to_string(layeredFlags)},
             {"alphaDeferred", ToEvidenceString(alphaDeferred)},
             {"nativeVisible", ToEvidenceString(IsWindowVisible(session.workspaceHandle) != FALSE)},
             {"sdlHidden", ToEvidenceString(session.workspace.IsHidden())},
             {"surfaceIdentityStable", ToEvidenceString(identityStable)},
             {"dpiStable", ToEvidenceString(dpiStable)},
             {"foregroundBeforeShow", HandleText(foregroundBeforeDeferredShow)},
             {"foregroundAfterShow", HandleText(foregroundAfterDeferredShow)},
             {"noActivatePreserved",
              ToEvidenceString(foregroundBeforeDeferredShow == foregroundAfterDeferredShow)}});
        if (deferredEvent.IsErr()) {
            return deferredEvent;
        }
        if (!alphaDeferred || !IsWindowVisible(session.workspaceHandle) ||
            session.workspace.IsHidden() || !identityStable || !dpiStable ||
            foregroundBeforeDeferredShow != foregroundAfterDeferredShow) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "layered-alpha deferred Workspace did not preserve alpha, identity, DPI, or "
                "focus invariants",
                ErrorSubsystem::Platform);
        }
    }

    const wchar_t* preparedStatus = L"Presenting prepared Vulkan frame offscreen";
    if (options.revealMechanism == DeferredRevealMechanism::SdlHidden) {
        preparedStatus = L"Presenting prepared Vulkan frame while SDL-hidden";
    } else if (options.revealMechanism == DeferredRevealMechanism::DwmCloak) {
        preparedStatus = L"Presenting prepared Vulkan frame while DWM-cloaked";
    } else if (options.revealMechanism == DeferredRevealMechanism::LayeredAlpha) {
        preparedStatus = L"Presenting prepared Vulkan frame at deferred alpha";
    }
    auto statusResult = session.splash.UpdateStatus(preparedStatus);
    if (statusResult.IsErr()) {
        return statusResult;
    }
    auto preparedPresent = vulkan.PresentClearFrame(kPreparedClearColor);
    if (preparedPresent.IsErr()) {
        return Result<void>::Err(std::move(preparedPresent).TakeError());
    }
    const char* preparedEventName = "vulkan.offscreen_present";
    if (options.revealMechanism == DeferredRevealMechanism::SdlHidden) {
        preparedEventName = "vulkan.hidden_present";
    } else if (options.revealMechanism == DeferredRevealMechanism::DwmCloak) {
        preparedEventName = "vulkan.cloaked_present";
    } else if (options.revealMechanism == DeferredRevealMechanism::LayeredAlpha) {
        preparedEventName = "vulkan.layered_alpha_present";
    }
    auto preparedEvent = RecordVulkanPresent(evidence, preparedEventName, preparedPresent.Unwrap());
    if (preparedEvent.IsErr()) {
        return preparedEvent;
    }
    auto preparedRequired = RequirePresented(preparedPresent.Unwrap(), "hidden Vulkan frame");
    if (preparedRequired.IsErr()) {
        return preparedRequired;
    }
    if (options.revealMechanism == DeferredRevealMechanism::SdlHidden) {
        if (!session.workspace.IsHidden() || IsWindowVisible(session.workspaceHandle)) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Workspace became visible before the hidden Vulkan Present",
                                     ErrorSubsystem::Platform);
        }
    } else if (options.revealMechanism == DeferredRevealMechanism::DwmCloak) {
        auto cloakedSnapshot = QueryDwmCloak(session.workspaceHandle);
        if (cloakedSnapshot.IsErr()) {
            return Result<void>::Err(std::move(cloakedSnapshot).TakeError());
        }
        if (session.workspace.IsHidden() || !IsWindowVisible(session.workspaceHandle) ||
            !cloakedSnapshot.Unwrap().IsCloaked()) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Workspace was not compositor-cloaked during the prepared Vulkan Present",
                ErrorSubsystem::Platform);
        }
    } else if (options.revealMechanism == DeferredRevealMechanism::OffscreenVisible) {
        RECT offscreenRect{};
        if (!GetWindowRect(session.workspaceHandle, &offscreenRect)) {
            return Result<void>::Err(
                MakeWin32ProbeError("GetWindowRect(prepared offscreen Workspace)", GetLastError()));
        }
        const int virtualTop = GetSystemMetrics(SM_YVIRTUALSCREEN);
        if (session.workspace.IsHidden() || !IsWindowVisible(session.workspaceHandle) ||
            offscreenRect.bottom > virtualTop) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Workspace was not entirely offscreen during the prepared Vulkan Present",
                ErrorSubsystem::Platform);
        }
    } else if (options.revealMechanism == DeferredRevealMechanism::LayeredAlpha) {
        COLORREF colorKey = 0;
        BYTE alpha = 0;
        DWORD layeredFlags = 0;
        if (!GetLayeredWindowAttributes(session.workspaceHandle, &colorKey, &alpha,
                                        &layeredFlags)) {
            return Result<void>::Err(
                MakeWin32ProbeError("GetLayeredWindowAttributes(prepared)", GetLastError()));
        }
        if (session.workspace.IsHidden() || !IsWindowVisible(session.workspaceHandle) ||
            (layeredFlags & LWA_ALPHA) == 0 || alpha != 1) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Workspace was not alpha-deferred during the prepared Vulkan Present",
                ErrorSubsystem::Platform);
        }
    }

    auto preRevealClient = QueryWindowClientExtent(session.workspaceHandle);
    if (preRevealClient.IsErr()) {
        return Result<void>::Err(std::move(preRevealClient).TakeError());
    }
    auto preRevealDrawable = session.workspace.PixelExtentValue();
    if (preRevealDrawable.IsErr()) {
        return Result<void>::Err(std::move(preRevealDrawable).TakeError());
    }
    const HWND foregroundBeforeShow = GetForegroundWindow();
    const std::uint64_t surfaceBeforeShow = vulkan.SurfaceIdentity();
    const std::uint64_t swapchainBeforeShow = vulkan.SwapchainIdentity();
    const std::uint64_t generationBeforeShow = vulkan.SurfaceGeneration();

    statusResult = session.splash.UpdateStatus(L"Revealing prepared Vulkan Workspace");
    if (statusResult.IsErr()) {
        return statusResult;
    }
    if (options.revealMechanism == DeferredRevealMechanism::SdlHidden) {
        auto showResult = session.workspace.ShowNoActivate();
        if (showResult.IsErr()) {
            return showResult;
        }
    } else if (options.revealMechanism == DeferredRevealMechanism::DwmCloak) {
        auto uncloakResult = SetDwmCloak(session.workspaceHandle, false);
        if (uncloakResult.IsErr()) {
            return Result<void>::Err(std::move(uncloakResult).TakeError());
        }
        auto uncloakEvent = evidence.Record(
            "workspace.compositor_revealed",
            {{"mechanism", DeferredRevealMechanismName(options.revealMechanism)},
             {"dwmSetHresult", std::to_string(uncloakResult.Unwrap().setResult)},
             {"dwmFlushHresult", std::to_string(uncloakResult.Unwrap().flushResult)},
             {"dwmQueryHresult", std::to_string(uncloakResult.Unwrap().snapshot.queryResult)},
             {"dwmCloakFlags", std::to_string(uncloakResult.Unwrap().snapshot.flags)}});
        if (uncloakEvent.IsErr()) {
            return uncloakEvent;
        }
        if (uncloakResult.Unwrap().snapshot.IsCloaked()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "DWM reported Workspace still cloaked after reveal",
                                     ErrorSubsystem::Platform);
        }
    } else if (options.revealMechanism == DeferredRevealMechanism::OffscreenVisible) {
        if (!SetWindowPos(session.workspaceHandle, nullptr, finalWorkspaceRect.left,
                          finalWorkspaceRect.top, 0, 0,
                          SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
            return Result<void>::Err(
                MakeWin32ProbeError("SetWindowPos(reveal offscreen Workspace)", GetLastError()));
        }
        RECT revealedRect{};
        if (!GetWindowRect(session.workspaceHandle, &revealedRect)) {
            return Result<void>::Err(
                MakeWin32ProbeError("GetWindowRect(revealed Workspace)", GetLastError()));
        }
        const bool positionRestored = revealedRect.left == finalWorkspaceRect.left &&
                                      revealedRect.top == finalWorkspaceRect.top &&
                                      revealedRect.right == finalWorkspaceRect.right &&
                                      revealedRect.bottom == finalWorkspaceRect.bottom;
        auto positionEvent =
            evidence.Record("workspace.offscreen_revealed",
                            {{"mechanism", DeferredRevealMechanismName(options.revealMechanism)},
                             {"requestedWindowRect", RectText(finalWorkspaceRect)},
                             {"revealedWindowRect", RectText(revealedRect)},
                             {"positionRestored", ToEvidenceString(positionRestored)}});
        if (positionEvent.IsErr()) {
            return positionEvent;
        }
        if (!positionRestored) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "offscreen Workspace reveal did not restore final geometry",
                                     ErrorSubsystem::Platform);
        }
    } else {
        constexpr BYTE kVisibleAlpha = 255;
        if (!SetLayeredWindowAttributes(session.workspaceHandle, 0, kVisibleAlpha, LWA_ALPHA)) {
            return Result<void>::Err(
                MakeWin32ProbeError("SetLayeredWindowAttributes(reveal)", GetLastError()));
        }
        COLORREF colorKey = 0;
        BYTE alpha = 0;
        DWORD layeredFlags = 0;
        if (!GetLayeredWindowAttributes(session.workspaceHandle, &colorKey, &alpha,
                                        &layeredFlags)) {
            return Result<void>::Err(
                MakeWin32ProbeError("GetLayeredWindowAttributes(reveal)", GetLastError()));
        }
        const bool alphaVisible = (layeredFlags & LWA_ALPHA) != 0 && alpha == kVisibleAlpha;
        auto alphaEvent =
            evidence.Record("workspace.layered_alpha_revealed",
                            {{"mechanism", DeferredRevealMechanismName(options.revealMechanism)},
                             {"alpha", std::to_string(alpha)},
                             {"layeredFlags", std::to_string(layeredFlags)},
                             {"alphaVisible", ToEvidenceString(alphaVisible)}});
        if (alphaEvent.IsErr()) {
            return alphaEvent;
        }
        if (!alphaVisible) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "layered-alpha Workspace reveal did not restore opaque alpha",
                                     ErrorSubsystem::Platform);
        }
    }
    auto revealPump = session.sdl.ObserveFor(std::chrono::milliseconds{120});
    if (revealPump.IsErr()) {
        return revealPump;
    }
    if (session.workspace.IsHidden() || !IsWindowVisible(session.workspaceHandle)) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "SDL accepted Show but Workspace did not become visible",
                                 ErrorSubsystem::Platform);
    }

    auto postRevealClient = QueryWindowClientExtent(session.workspaceHandle);
    if (postRevealClient.IsErr()) {
        return Result<void>::Err(std::move(postRevealClient).TakeError());
    }
    auto postRevealDrawable = session.workspace.PixelExtentValue();
    if (postRevealDrawable.IsErr()) {
        return Result<void>::Err(std::move(postRevealDrawable).TakeError());
    }
    const bool extentStable =
        preRevealClient.Unwrap().width == postRevealClient.Unwrap().width &&
        preRevealClient.Unwrap().height == postRevealClient.Unwrap().height &&
        preRevealDrawable.Unwrap().width == postRevealDrawable.Unwrap().width &&
        preRevealDrawable.Unwrap().height == postRevealDrawable.Unwrap().height &&
        postRevealDrawable.Unwrap().width == vulkan.Extent().width &&
        postRevealDrawable.Unwrap().height == vulkan.Extent().height;
    const bool identityStable = surfaceBeforeShow == vulkan.SurfaceIdentity() &&
                                swapchainBeforeShow == vulkan.SwapchainIdentity() &&
                                generationBeforeShow == vulkan.SurfaceGeneration();
    const HWND foregroundAfterShow = GetForegroundWindow();
    const bool noActivatePreserved = foregroundBeforeShow == foregroundAfterShow;
    auto revealEvent = evidence.Record(
        "workspace.revealed",
        {{"mechanism", DeferredRevealMechanismName(options.revealMechanism)},
         {"showActivation", "no-activate"},
         {"visible", ToEvidenceString(IsWindowVisible(session.workspaceHandle) != FALSE)},
         {"preClientExtent", ExtentText(preRevealClient.Unwrap())},
         {"postClientExtent", ExtentText(postRevealClient.Unwrap())},
         {"preDrawableExtent", ExtentText(preRevealDrawable.Unwrap())},
         {"postDrawableExtent", ExtentText(postRevealDrawable.Unwrap())},
         {"swapchainExtent", ExtentText(vulkan.Extent())},
         {"extentStable", ToEvidenceString(extentStable)},
         {"surfaceIdentityStable", ToEvidenceString(identityStable)},
         {"foregroundBeforeShow", HandleText(foregroundBeforeShow)},
         {"foregroundAfterShow", HandleText(foregroundAfterShow)},
         {"noActivatePreserved", ToEvidenceString(noActivatePreserved)}});
    if (revealEvent.IsErr()) {
        return revealEvent;
    }
    if (!extentStable || !identityStable) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Vulkan reveal changed client/drawable extent or surface/swapchain identity",
            ErrorSubsystem::Rendering);
    }
    if (!noActivatePreserved) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "no-activate Workspace reveal changed foreground ownership",
                                 ErrorSubsystem::Platform);
    }
    auto preparedCapture = CaptureAndRecord(
        evidence, session.workspaceHandle, session.splash.NativeHandle(),
        "vulkan.reveal_first_composed_frame", "vulkan-reveal-prepared.bmp", kPreparedCaptureColor);
    if (preparedCapture.IsErr()) {
        return Result<void>::Err(std::move(preparedCapture).TakeError());
    }
    const ComposedFrameAssessment preparedFrame = preparedCapture.Unwrap();

    statusResult = session.splash.UpdateStatus(L"Confirming post-show Vulkan Present");
    if (statusResult.IsErr()) {
        return statusResult;
    }
    auto visiblePresent = vulkan.PresentClearFrame(kVisibleClearColor);
    if (visiblePresent.IsErr()) {
        return Result<void>::Err(std::move(visiblePresent).TakeError());
    }
    auto visibleEvent =
        RecordVulkanPresent(evidence, "vulkan.post_show_present", visiblePresent.Unwrap());
    if (visibleEvent.IsErr()) {
        return visibleEvent;
    }
    auto visibleRequired = RequirePresented(visiblePresent.Unwrap(), "post-show Vulkan frame");
    if (visibleRequired.IsErr()) {
        return visibleRequired;
    }
    if (visiblePresent.Unwrap().surfaceIdentity != surfaceBeforeShow ||
        visiblePresent.Unwrap().swapchainIdentity != swapchainBeforeShow ||
        visiblePresent.Unwrap().surfaceGeneration != generationBeforeShow ||
        visiblePresent.Unwrap().presentedExtent.width != postRevealDrawable.Unwrap().width ||
        visiblePresent.Unwrap().presentedExtent.height != postRevealDrawable.Unwrap().height) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "post-show Vulkan Present did not target the stable revealed surface and extent",
            ErrorSubsystem::Rendering);
    }
    auto visibleCapture = CaptureAndRecord(
        evidence, session.workspaceHandle, session.splash.NativeHandle(),
        "vulkan.post_show_composed_frame", "vulkan-post-show-present.bmp", kVisibleCaptureColor);
    if (visibleCapture.IsErr()) {
        return Result<void>::Err(std::move(visibleCapture).TakeError());
    }
    const ComposedFrameAssessment visibleFrame = visibleCapture.Unwrap();
    if (visibleFrame.workspaceObservable && !visibleFrame.expectedColorMatched) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "post-show Vulkan control frame did not contain enough expected clear-color pixels",
            ErrorSubsystem::Rendering);
    }

    auto validationResult = WriteVulkanValidationEvidence(evidence, vulkan);
    if (validationResult.IsErr()) {
        return validationResult;
    }
    auto closeResult = session.splash.Close();
    if (closeResult.IsErr()) {
        return closeResult;
    }
    auto activateResult = session.workspace.Activate();
    if (activateResult.IsErr()) {
        return activateResult;
    }
    auto activationPump = session.sdl.ObserveFor(options.observationDuration);
    if (activationPump.IsErr()) {
        return activationPump;
    }
    const HWND foregroundAfterActivate = GetForegroundWindow();
    const bool workspaceOwnsForeground = foregroundAfterActivate == session.workspaceHandle;
    auto focusEvent =
        evidence.Record("workspace.focus_handoff",
                        {{"requested", "true"},
                         {"workspaceIdentity", HandleText(session.workspaceHandle)},
                         {"foregroundAfterActivate", HandleText(foregroundAfterActivate)},
                         {"workspaceOwnsForeground", ToEvidenceString(workspaceOwnsForeground)},
                         {"failurePolicy", "warning-after-visible"}});
    if (focusEvent.IsErr()) {
        return focusEvent;
    }
    if (!workspaceOwnsForeground) {
        auto warningEvent = evidence.Record(
            "workspace.focus_warning",
            {{"message", "OS foreground policy denied the final focus request; Workspace remains "
                         "visible with a confirmed presented frame"}});
        if (warningEvent.IsErr()) {
            return warningEvent;
        }
    }
    auto activatedCapture = CaptureAndRecord(evidence, session.workspaceHandle, nullptr,
                                             "vulkan.activated_composed_frame",
                                             "vulkan-activated-present.bmp", kVisibleCaptureColor);
    if (activatedCapture.IsErr()) {
        return Result<void>::Err(std::move(activatedCapture).TakeError());
    }
    if (!activatedCapture.Unwrap().workspaceObservable ||
        !activatedCapture.Unwrap().expectedColorMatched) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "activated Vulkan Workspace was not observable with the post-show presented frame",
            ErrorSubsystem::Rendering);
    }
    if (preparedFrame.workspaceObservable && !preparedFrame.expectedColorMatched) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "observable pre-reveal Vulkan Workspace did not contain the prepared clear color",
            ErrorSubsystem::Rendering);
    }
    return evidence.Record("vulkan.handoff_complete");
}

[[nodiscard]] auto RunD3D12Handoff(const ProbeOptions& options, ProbeEvidence& evidence)
    -> Result<void> {
    if (options.revealMechanism != DeferredRevealMechanism::SdlHidden) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "D3D12 admission is defined only for the SDL-hidden reveal mechanism",
            ErrorSubsystem::Tooling);
    }

    auto sessionResult =
        CreateWindowSession(options, evidence, L"Creating D3D12 hidden presentation surface");
    if (sessionResult.IsErr()) {
        return Result<void>::Err(std::move(sessionResult).TakeError());
    }
    auto session = std::move(sessionResult).Unwrap();

    auto drawableExtent = session.workspace.PixelExtentValue();
    if (drawableExtent.IsErr()) {
        return Result<void>::Err(std::move(drawableExtent).TakeError());
    }
    auto d3d12Result = D3D12HandoffProbe::Create(session.workspaceHandle, drawableExtent.Unwrap(),
                                                 options.enableValidation);
    if (d3d12Result.IsErr()) {
        return Result<void>::Err(std::move(d3d12Result).TakeError());
    }
    auto d3d12 = std::move(d3d12Result).Unwrap();

    const D3D12EnvironmentSnapshot& environment = d3d12.Environment();
    auto createEvent = evidence.Record(
        "d3d12.backend_created",
        {{"adapterName", environment.adapterName},
         {"d3d12RuntimePath", environment.d3d12RuntimePath},
         {"d3d12RuntimeVersion", environment.d3d12RuntimeVersion},
         {"dxgiRuntimePath", environment.dxgiRuntimePath},
         {"dxgiRuntimeVersion", environment.dxgiRuntimeVersion},
         {"vendorId", std::to_string(environment.vendorId)},
         {"deviceId", std::to_string(environment.deviceId)},
         {"subsystemId", std::to_string(environment.subsystemId)},
         {"revision", std::to_string(environment.revision)},
         {"dedicatedVideoMemory", std::to_string(environment.dedicatedVideoMemory)},
         {"dedicatedSystemMemory", std::to_string(environment.dedicatedSystemMemory)},
         {"sharedSystemMemory", std::to_string(environment.sharedSystemMemory)},
         {"adapterLuidHigh", std::to_string(environment.adapterLuidHigh)},
         {"adapterLuidLow", std::to_string(environment.adapterLuidLow)},
         {"driverVersion", D3D12DriverVersionText(environment)},
         {"driverVersionHighRaw", std::to_string(environment.driverVersionHigh)},
         {"driverVersionLowRaw", std::to_string(environment.driverVersionLow)},
         {"requestedFeatureLevel", D3D12FeatureLevelName(environment.requestedFeatureLevel)},
         {"requestedFeatureLevelRaw",
          std::to_string(static_cast<std::uint32_t>(environment.requestedFeatureLevel))},
         {"maximumFeatureLevel", D3D12FeatureLevelName(environment.maximumFeatureLevel)},
         {"maximumFeatureLevelRaw",
          std::to_string(static_cast<std::uint32_t>(environment.maximumFeatureLevel))},
         {"swapchainFormat", DxgiFormatName(environment.swapchainFormat)},
         {"swapchainFormatRaw",
          std::to_string(static_cast<std::uint32_t>(environment.swapchainFormat))},
         {"swapEffect", DxgiSwapEffectName(environment.swapEffect)},
         {"swapEffectRaw", std::to_string(static_cast<std::uint32_t>(environment.swapEffect))},
         {"swapchainFlags", std::to_string(environment.swapchainFlags)},
         {"bufferCount", std::to_string(environment.bufferCount)},
         {"syncInterval", std::to_string(environment.syncInterval)},
         {"tearingSupported", ToEvidenceString(environment.tearingSupported)},
         {"debugLayerEnabled", ToEvidenceString(environment.debugLayerEnabled)},
         {"dxgiFactoryDebugEnabled", ToEvidenceString(environment.dxgiFactoryDebugEnabled)},
         {"swapchainExtent", ExtentText(d3d12.Extent())},
         {"windowIdentity", std::to_string(d3d12.WindowIdentity())},
         {"swapchainIdentity", std::to_string(d3d12.SwapchainIdentity())},
         {"surfaceGeneration", std::to_string(d3d12.SurfaceGeneration())}});
    if (createEvent.IsErr()) {
        return createEvent;
    }

    auto statusResult =
        session.splash.UpdateStatus(L"Presenting prepared D3D12 frame while SDL-hidden");
    if (statusResult.IsErr()) {
        return statusResult;
    }
    auto preparedPresent = d3d12.PresentClearFrame(kPreparedClearColor);
    if (preparedPresent.IsErr()) {
        return Result<void>::Err(std::move(preparedPresent).TakeError());
    }
    auto preparedEvent =
        RecordD3D12Present(evidence, "d3d12.hidden_present", preparedPresent.Unwrap());
    if (preparedEvent.IsErr()) {
        return preparedEvent;
    }
    auto preparedRequired = RequireD3D12Presented(preparedPresent.Unwrap(), "hidden D3D12 frame");
    if (preparedRequired.IsErr()) {
        return preparedRequired;
    }
    if (!session.workspace.IsHidden() || IsWindowVisible(session.workspaceHandle)) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace became visible before the hidden D3D12 Present",
                                 ErrorSubsystem::Platform);
    }
    if (preparedPresent.Unwrap().windowIdentity != d3d12.WindowIdentity() ||
        preparedPresent.Unwrap().swapchainIdentity != d3d12.SwapchainIdentity() ||
        preparedPresent.Unwrap().surfaceGeneration != d3d12.SurfaceGeneration() ||
        preparedPresent.Unwrap().targetExtent.width != drawableExtent.Unwrap().width ||
        preparedPresent.Unwrap().targetExtent.height != drawableExtent.Unwrap().height) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "hidden D3D12 Present did not target the created window, swapchain, and extent",
            ErrorSubsystem::Rendering);
    }

    auto preRevealClient = QueryWindowClientExtent(session.workspaceHandle);
    if (preRevealClient.IsErr()) {
        return Result<void>::Err(std::move(preRevealClient).TakeError());
    }
    auto preRevealDrawable = session.workspace.PixelExtentValue();
    if (preRevealDrawable.IsErr()) {
        return Result<void>::Err(std::move(preRevealDrawable).TakeError());
    }
    const HWND foregroundBeforeShow = GetForegroundWindow();
    const std::uint64_t windowBeforeShow = d3d12.WindowIdentity();
    const std::uint64_t swapchainBeforeShow = d3d12.SwapchainIdentity();
    const std::uint64_t generationBeforeShow = d3d12.SurfaceGeneration();

    statusResult = session.splash.UpdateStatus(L"Revealing prepared D3D12 Workspace");
    if (statusResult.IsErr()) {
        return statusResult;
    }
    auto showResult = session.workspace.ShowNoActivate();
    if (showResult.IsErr()) {
        return showResult;
    }
    auto revealPump = session.sdl.ObserveFor(std::chrono::milliseconds{120});
    if (revealPump.IsErr()) {
        return revealPump;
    }
    if (session.workspace.IsHidden() || !IsWindowVisible(session.workspaceHandle)) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "SDL accepted Show but D3D12 Workspace did not become visible",
                                 ErrorSubsystem::Platform);
    }

    auto postRevealClient = QueryWindowClientExtent(session.workspaceHandle);
    if (postRevealClient.IsErr()) {
        return Result<void>::Err(std::move(postRevealClient).TakeError());
    }
    auto postRevealDrawable = session.workspace.PixelExtentValue();
    if (postRevealDrawable.IsErr()) {
        return Result<void>::Err(std::move(postRevealDrawable).TakeError());
    }
    const bool extentStable =
        preRevealClient.Unwrap().width == postRevealClient.Unwrap().width &&
        preRevealClient.Unwrap().height == postRevealClient.Unwrap().height &&
        preRevealDrawable.Unwrap().width == postRevealDrawable.Unwrap().width &&
        preRevealDrawable.Unwrap().height == postRevealDrawable.Unwrap().height &&
        postRevealDrawable.Unwrap().width == d3d12.Extent().width &&
        postRevealDrawable.Unwrap().height == d3d12.Extent().height;
    const bool identityStable = windowBeforeShow == d3d12.WindowIdentity() &&
                                swapchainBeforeShow == d3d12.SwapchainIdentity() &&
                                generationBeforeShow == d3d12.SurfaceGeneration();
    const HWND foregroundAfterShow = GetForegroundWindow();
    const bool noActivatePreserved = foregroundBeforeShow == foregroundAfterShow;
    auto revealEvent = evidence.Record(
        "workspace.revealed",
        {{"mechanism", DeferredRevealMechanismName(options.revealMechanism)},
         {"backend", "d3d12"},
         {"showActivation", "no-activate"},
         {"visible", ToEvidenceString(IsWindowVisible(session.workspaceHandle) != FALSE)},
         {"preClientExtent", ExtentText(preRevealClient.Unwrap())},
         {"postClientExtent", ExtentText(postRevealClient.Unwrap())},
         {"preDrawableExtent", ExtentText(preRevealDrawable.Unwrap())},
         {"postDrawableExtent", ExtentText(postRevealDrawable.Unwrap())},
         {"swapchainExtent", ExtentText(d3d12.Extent())},
         {"extentStable", ToEvidenceString(extentStable)},
         {"surfaceIdentityStable", ToEvidenceString(identityStable)},
         {"foregroundBeforeShow", HandleText(foregroundBeforeShow)},
         {"foregroundAfterShow", HandleText(foregroundAfterShow)},
         {"noActivatePreserved", ToEvidenceString(noActivatePreserved)}});
    if (revealEvent.IsErr()) {
        return revealEvent;
    }
    if (!extentStable || !identityStable) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "D3D12 reveal changed client/drawable extent or window/swapchain identity",
            ErrorSubsystem::Rendering);
    }
    if (!noActivatePreserved) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "no-activate D3D12 Workspace reveal changed foreground ownership",
                                 ErrorSubsystem::Platform);
    }

    auto preparedCapture = CaptureAndRecord(
        evidence, session.workspaceHandle, session.splash.NativeHandle(),
        "d3d12.reveal_first_composed_frame", "d3d12-reveal-prepared.bmp", kPreparedCaptureColor);
    if (preparedCapture.IsErr()) {
        return Result<void>::Err(std::move(preparedCapture).TakeError());
    }
    const ComposedFrameAssessment preparedFrame = preparedCapture.Unwrap();

    statusResult = session.splash.UpdateStatus(L"Confirming post-show D3D12 Present");
    if (statusResult.IsErr()) {
        return statusResult;
    }
    auto visiblePresent = d3d12.PresentClearFrame(kVisibleClearColor);
    if (visiblePresent.IsErr()) {
        return Result<void>::Err(std::move(visiblePresent).TakeError());
    }
    auto visibleEvent =
        RecordD3D12Present(evidence, "d3d12.post_show_present", visiblePresent.Unwrap());
    if (visibleEvent.IsErr()) {
        return visibleEvent;
    }
    auto visibleRequired = RequireD3D12Presented(visiblePresent.Unwrap(), "post-show D3D12 frame");
    if (visibleRequired.IsErr()) {
        return visibleRequired;
    }
    if (visiblePresent.Unwrap().windowIdentity != windowBeforeShow ||
        visiblePresent.Unwrap().swapchainIdentity != swapchainBeforeShow ||
        visiblePresent.Unwrap().surfaceGeneration != generationBeforeShow ||
        visiblePresent.Unwrap().targetExtent.width != postRevealDrawable.Unwrap().width ||
        visiblePresent.Unwrap().targetExtent.height != postRevealDrawable.Unwrap().height) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "post-show D3D12 Present did not target the stable revealed swapchain and extent",
            ErrorSubsystem::Rendering);
    }
    auto visibleCapture = CaptureAndRecord(
        evidence, session.workspaceHandle, session.splash.NativeHandle(),
        "d3d12.post_show_composed_frame", "d3d12-post-show-present.bmp", kVisibleCaptureColor);
    if (visibleCapture.IsErr()) {
        return Result<void>::Err(std::move(visibleCapture).TakeError());
    }
    const ComposedFrameAssessment visibleFrame = visibleCapture.Unwrap();
    if (visibleFrame.workspaceObservable && !visibleFrame.expectedColorMatched) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "post-show D3D12 control frame did not contain enough expected clear-color pixels",
            ErrorSubsystem::Rendering);
    }

    auto debugResult = WriteD3D12DebugEvidence(evidence, d3d12);
    if (debugResult.IsErr()) {
        return debugResult;
    }
    auto closeResult = session.splash.Close();
    if (closeResult.IsErr()) {
        return closeResult;
    }
    auto activateResult = session.workspace.Activate();
    if (activateResult.IsErr()) {
        return activateResult;
    }
    auto activationPump = session.sdl.ObserveFor(options.observationDuration);
    if (activationPump.IsErr()) {
        return activationPump;
    }
    const HWND foregroundAfterActivate = GetForegroundWindow();
    const bool workspaceOwnsForeground = foregroundAfterActivate == session.workspaceHandle;
    auto focusEvent =
        evidence.Record("workspace.focus_handoff",
                        {{"requested", "true"},
                         {"workspaceIdentity", HandleText(session.workspaceHandle)},
                         {"foregroundAfterActivate", HandleText(foregroundAfterActivate)},
                         {"workspaceOwnsForeground", ToEvidenceString(workspaceOwnsForeground)},
                         {"failurePolicy", "warning-after-visible"}});
    if (focusEvent.IsErr()) {
        return focusEvent;
    }
    if (!workspaceOwnsForeground) {
        auto warningEvent = evidence.Record(
            "workspace.focus_warning",
            {{"message", "OS foreground policy denied the final focus request; Workspace remains "
                         "visible with a confirmed presented frame"}});
        if (warningEvent.IsErr()) {
            return warningEvent;
        }
    }
    auto activatedCapture = CaptureAndRecord(evidence, session.workspaceHandle, nullptr,
                                             "d3d12.activated_composed_frame",
                                             "d3d12-activated-present.bmp", kVisibleCaptureColor);
    if (activatedCapture.IsErr()) {
        return Result<void>::Err(std::move(activatedCapture).TakeError());
    }
    if (!activatedCapture.Unwrap().workspaceObservable ||
        !activatedCapture.Unwrap().expectedColorMatched) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "activated D3D12 Workspace was not observable with the post-show presented frame",
            ErrorSubsystem::Rendering);
    }
    if (preparedFrame.workspaceObservable && !preparedFrame.expectedColorMatched) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "observable pre-reveal D3D12 Workspace did not contain the prepared clear color",
            ErrorSubsystem::Rendering);
    }
    return evidence.Record("d3d12.handoff_complete");
}

} // namespace

} // namespace duct::startup_handoff_probe

int wmain(int argc, wchar_t** argv) {
    using namespace duct::startup_handoff_probe;

    auto optionsResult = ParseProbeOptions(argc, argv);
    if (optionsResult.IsErr()) {
        if (optionsResult.GetError().Code() != duct::ErrorCode::InvalidState) {
            std::fprintf(stderr, "argument error: %s\n",
                         std::string(optionsResult.GetError().Message()).c_str());
            PrintProbeUsage();
        }
        return 2;
    }
    const ProbeOptions options = std::move(optionsResult).Unwrap();

    auto evidenceResult = ProbeEvidence::Create(options.outputDirectory, options.runId);
    if (evidenceResult.IsErr()) {
        std::fprintf(stderr, "evidence setup failed: %s\n",
                     std::string(evidenceResult.GetError().Message()).c_str());
        return 1;
    }
    auto evidence = std::move(evidenceResult).Unwrap();

    auto backgroundPath = duct::io::PathToUtf8(options.backgroundPath);
    if (backgroundPath.IsErr()) {
        return RecordFailure(evidence, backgroundPath.GetError());
    }
    auto outputPath = duct::io::PathToUtf8(evidence.RunDirectory());
    if (outputPath.IsErr()) {
        return RecordFailure(evidence, outputPath.GetError());
    }
    auto startEvent = evidence.Record(
        "probe.started", {{"mode", ProbeModeName(options.mode)},
                          {"revealMechanism", DeferredRevealMechanismName(options.revealMechanism)},
                          {"background", backgroundPath.Unwrap()},
                          {"runDirectory", outputPath.Unwrap()},
                          {"validation", ToEvidenceString(options.enableValidation)}});
    if (startEvent.IsErr()) {
        return RecordFailure(evidence, startEvent.GetError());
    }

    duct::Result<void> runResult =
        duct::Result<void>::Err(duct::ErrorCode::InvalidState, "probe mode was not dispatched",
                                duct::ErrorSubsystem::Tooling);
    std::string successMessage;
    switch (options.mode) {
    case ProbeMode::WindowOnly:
        runResult = RunWindowFoundation(options, evidence);
        successMessage = "window foundation completed";
        break;
    case ProbeMode::Vulkan:
        runResult = RunVulkanHandoff(options, evidence);
        successMessage = "Vulkan startup handoff completed";
        break;
    case ProbeMode::D3D12:
        runResult = RunD3D12Handoff(options, evidence);
        successMessage = "D3D12 startup handoff completed";
        break;
    }
    if (runResult.IsErr()) {
        return RecordFailure(evidence, runResult.GetError());
    }

    auto summaryResult = evidence.WriteSummary(true, successMessage);
    if (summaryResult.IsErr()) {
        return RecordFailure(evidence, summaryResult.GetError());
    }
    std::printf("startup_handoff_probe %s; evidence: %s\n", successMessage.c_str(),
                outputPath.Unwrap().c_str());
    return 0;
}
