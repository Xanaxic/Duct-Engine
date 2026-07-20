#include "captured_window_frame.h"
#include "probe_evidence.h"
#include "probe_options.h"
#include "sdl_workspace_window.h"
#include "vulkan_handoff_probe.h"
#include "win32_probe_support.h"
#include "win32_splash_window.h"

#include "engine/core/error/error.h"
#include "engine/core/io/path_codec.h"

#include <Windows.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <sstream>
#include <string>
#include <utility>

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

[[nodiscard]] auto RectText(const RECT& rectangle) -> std::string {
    return std::to_string(rectangle.left) + "," + std::to_string(rectangle.top) + "," +
           std::to_string(rectangle.right) + "," + std::to_string(rectangle.bottom);
}

[[nodiscard]] auto HandleText(HWND handle) -> std::string {
    return std::to_string(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(handle)));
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

[[nodiscard]] auto CaptureAndRecord(ProbeEvidence& evidence, HWND workspaceHandle,
                                    std::string_view eventName, std::string_view fileName,
                                    CaptureColor expectedColor) -> Result<void> {
    const std::filesystem::path outputPath = evidence.RunDirectory() / std::string{fileName};
    auto captureResult = CaptureWindowClientBmp(workspaceHandle, outputPath, expectedColor, 16);
    if (captureResult.IsErr()) {
        return Result<void>::Err(std::move(captureResult).TakeError());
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
                    {"requiredMatchPermille", std::to_string(kRequiredCaptureMatchPermille)}});
    if (eventResult.IsErr()) {
        return eventResult;
    }
    if (matchPermille < kRequiredCaptureMatchPermille) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 std::string(eventName) +
                                     " did not contain enough expected clear-color pixels; "
                                     "possible black/white/occluded frame",
                                 ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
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
    auto vulkanResult = VulkanHandoffProbe::Create(session.workspace.Get(), drawableExtent.Unwrap(),
                                                   options.enableValidation);
    if (vulkanResult.IsErr()) {
        return Result<void>::Err(std::move(vulkanResult).TakeError());
    }
    auto vulkan = std::move(vulkanResult).Unwrap();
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
         {"deviceApiVersion", VulkanVersionText(environment.deviceApiVersion)},
         {"loaderApiVersion", VulkanVersionText(environment.loaderApiVersion)},
         {"headerApiVersion", VulkanVersionText(environment.headerApiVersion)},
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

    auto statusResult =
        session.splash.UpdateStatus(L"Presenting prepared Vulkan frame while hidden");
    if (statusResult.IsErr()) {
        return statusResult;
    }
    auto preparedPresent = vulkan.PresentClearFrame(kPreparedClearColor);
    if (preparedPresent.IsErr()) {
        return Result<void>::Err(std::move(preparedPresent).TakeError());
    }
    auto preparedEvent =
        RecordVulkanPresent(evidence, "vulkan.hidden_present", preparedPresent.Unwrap());
    if (preparedEvent.IsErr()) {
        return preparedEvent;
    }
    auto preparedRequired = RequirePresented(preparedPresent.Unwrap(), "hidden Vulkan frame");
    if (preparedRequired.IsErr()) {
        return preparedRequired;
    }
    if (!session.workspace.IsHidden() || IsWindowVisible(session.workspaceHandle)) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace became visible before the hidden Vulkan Present",
                                 ErrorSubsystem::Platform);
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
        {{"showActivation", "no-activate"},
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
    auto preparedCapture =
        CaptureAndRecord(evidence, session.workspaceHandle, "vulkan.reveal_first_composed_frame",
                         "vulkan-reveal-prepared.bmp", kPreparedCaptureColor);
    if (preparedCapture.IsErr()) {
        return preparedCapture;
    }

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
    auto visibleCapture =
        CaptureAndRecord(evidence, session.workspaceHandle, "vulkan.post_show_composed_frame",
                         "vulkan-post-show-present.bmp", kVisibleCaptureColor);
    if (visibleCapture.IsErr()) {
        return visibleCapture;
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
    auto focusEvent =
        evidence.Record("workspace.focus_handoff",
                        {{"requested", "true"},
                         {"workspaceIdentity", HandleText(session.workspaceHandle)},
                         {"foregroundAfterActivate", HandleText(foregroundAfterActivate)},
                         {"workspaceOwnsForeground",
                          ToEvidenceString(foregroundAfterActivate == session.workspaceHandle)}});
    if (focusEvent.IsErr()) {
        return focusEvent;
    }
    if (foregroundAfterActivate != session.workspaceHandle) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 "Workspace did not own foreground after final focus handoff",
                                 ErrorSubsystem::Platform);
    }
    return evidence.Record("vulkan.handoff_complete");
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
    auto startEvent = evidence.Record("probe.started",
                                      {{"mode", ProbeModeName(options.mode)},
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
        runResult =
            duct::Result<void>::Err(duct::ErrorCode::InvalidState,
                                    "D3D12 execution is not part of the Vulkan handoff unit yet; "
                                    "use --mode window-only or vulkan",
                                    duct::ErrorSubsystem::Tooling);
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
