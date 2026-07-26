#include "d3d12_multi_window_probe.h"
#include "probe_common.h"
#include "vulkan_multi_window_probe.h"

#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"

#include <Windows.h>
#include <dwmapi.h>
#include <winternl.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace duct::multi_window_probe {

namespace {

constexpr std::uint32_t kMaximumTargets = 4;

[[nodiscard]] auto MakeHresultError(const char* operation, HRESULT result) -> Error {
    return Error(ErrorCode::PlatformFailure,
                 std::string(operation) + " failed with HRESULT " +
                     Hex(static_cast<std::int64_t>(result)),
                 ErrorSubsystem::Platform,
                 NativeErrorCode{.domain = NativeErrorDomain::HResult,
                                 .value = static_cast<std::int64_t>(result)});
}

[[nodiscard]] auto MakeWin32PlatformError(const char* operation, DWORD errorCode) -> Error {
    return Error(ErrorCode::PlatformFailure,
                 std::string(operation) + " failed with Win32 error " + std::to_string(errorCode),
                 ErrorSubsystem::Platform,
                 NativeErrorCode{.domain = NativeErrorDomain::Win32,
                                 .value = static_cast<std::int64_t>(errorCode)});
}

[[nodiscard]] auto PumpOrFail(SdlRuntime& runtime, std::chrono::milliseconds wait) -> Result<void> {
    auto result = runtime.PumpEvents(wait);
    if (result.IsErr()) {
        return Result<void>::Err(std::move(result).TakeError());
    }
    if (!result.Unwrap()) {
        return Result<void>::Err(ErrorCode::InvalidState, "probe received a process quit request",
                                 ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto RecordProcessEnvironment(ProbeEvidence& evidence) -> Result<void> {
    using RtlGetVersionFunction = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll == nullptr) {
        return Result<void>::Err(
            MakeWin32PlatformError("GetModuleHandleW(ntdll.dll)", GetLastError()));
    }
    auto rtlGetVersion =
        reinterpret_cast<RtlGetVersionFunction>(GetProcAddress(ntdll, "RtlGetVersion"));
    if (rtlGetVersion == nullptr) {
        return Result<void>::Err(
            MakeWin32PlatformError("GetProcAddress(RtlGetVersion)", GetLastError()));
    }
    RTL_OSVERSIONINFOW version{};
    version.dwOSVersionInfoSize = sizeof(version);
    const LONG versionResult = rtlGetVersion(&version);
    if (versionResult != 0) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 "RtlGetVersion failed with NTSTATUS " +
                                     Hex(static_cast<std::int64_t>(versionResult)),
                                 ErrorSubsystem::Platform);
    }
    const DPI_AWARENESS_CONTEXT dpiContext = GetThreadDpiAwarenessContext();
    const bool perMonitorV2 = dpiContext != nullptr &&
                              AreDpiAwarenessContextsEqual(
                                  dpiContext, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) != FALSE;
    auto commandLine = Utf8FromWide(GetCommandLineW());
    if (commandLine.IsErr()) {
        return Result<void>::Err(std::move(commandLine).TakeError());
    }
    std::array<wchar_t, 32768> executablePathBuffer{};
    const DWORD executablePathLength = GetModuleFileNameW(
        nullptr, executablePathBuffer.data(), static_cast<DWORD>(executablePathBuffer.size()));
    if (executablePathLength == 0 || executablePathLength >= executablePathBuffer.size()) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 "failed to resolve probe executable path",
                                 ErrorSubsystem::Platform);
    }
    auto executablePath = Utf8FromWide({executablePathBuffer.data(), executablePathLength});
    if (executablePath.IsErr()) {
        return Result<void>::Err(std::move(executablePath).TakeError());
    }
    const int monitorCount = GetSystemMetrics(SM_CMONITORS);
    if (monitorCount <= 0) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 "GetSystemMetrics(SM_CMONITORS) returned no monitors",
                                 ErrorSubsystem::Platform);
    }
    const UINT systemDpi = GetDpiForSystem();
    if (systemDpi == 0) {
        return Result<void>::Err(MakeWin32PlatformError("GetDpiForSystem", GetLastError()));
    }
#if defined(_M_X64)
    constexpr char kArchitecture[] = "x64";
#elif defined(_M_ARM64)
    constexpr char kArchitecture[] = "arm64";
#else
#error "multi_window_presentation_probe requires an explicitly identified Windows architecture"
#endif
    auto event = evidence.Record(
        "process.environment", {{"windowsVersion", std::to_string(version.dwMajorVersion) + "." +
                                                       std::to_string(version.dwMinorVersion) +
                                                       "." + std::to_string(version.dwBuildNumber)},
                                {"perMonitorV2", ToString(perMonitorV2)},
                                {"monitorCount", std::to_string(monitorCount)},
                                {"systemDpi", std::to_string(systemDpi)},
                                {"commandLine", commandLine.Unwrap()},
                                {"executablePath", executablePath.Unwrap()},
                                {"architecture", kArchitecture},
                                {"foregroundWindowBeforeShow",
                                 std::to_string(static_cast<std::uint64_t>(
                                     reinterpret_cast<std::uintptr_t>(GetForegroundWindow())))}});
    if (event.IsErr()) {
        return event;
    }
    if (!perMonitorV2) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "M1-0 process is not Per-Monitor V2 before the first probe window",
                                 ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto RecordWindowCreated(ProbeEvidence& evidence, const ProbeWindow& window)
    -> Result<void> {
    auto logical = window.LogicalSize();
    if (logical.IsErr()) {
        return Result<void>::Err(std::move(logical).TakeError());
    }
    auto pixels = window.PixelSize();
    if (pixels.IsErr()) {
        return Result<void>::Err(std::move(pixels).TakeError());
    }
    auto scale = window.DisplayScale();
    if (scale.IsErr()) {
        return Result<void>::Err(std::move(scale).TakeError());
    }
    auto native = window.NativeWindow();
    if (native.IsErr()) {
        return Result<void>::Err(std::move(native).TakeError());
    }
    return evidence.Record(
        "window.created_hidden",
        {{"index", std::to_string(window.Index())},
         {"logicalExtent", ToString(logical.Unwrap())},
         {"pixelExtent", ToString(pixels.Unwrap())},
         {"displayScale", std::to_string(scale.Unwrap())},
         {"dpi", std::to_string(GetDpiForWindow(native.Unwrap()))},
         {"hidden", ToString(window.IsHidden())},
         {"nativeIdentity", std::to_string(static_cast<std::uint64_t>(
                                reinterpret_cast<std::uintptr_t>(native.Unwrap())))}});
}

[[nodiscard]] auto ArrangeWindow(ProbeWindow& window, const DisplaySnapshot& display,
                                 PixelExtent extent) -> Result<void> {
    const std::uint32_t column = window.Index() % 2U;
    const std::uint32_t row = window.Index() / 2U;
    const std::int32_t x =
        display.x + 24 + static_cast<std::int32_t>(column * (extent.width + 48U));
    const std::int32_t y = display.y + 24 + static_cast<std::int32_t>(row * (extent.height + 72U));
    return window.SetPosition(x, y);
}

[[nodiscard]] auto RecordBatch(ProbeEvidence& evidence, std::string_view phase,
                               const BatchFrameObservation& frame) -> Result<void> {
    auto batch = evidence.Record(
        "frame.batch", {{"phase", std::string{phase}},
                        {"frame", std::to_string(frame.frameIndex)},
                        {"graphicsSubmissionCount", std::to_string(frame.graphicsSubmissionCount)},
                        {"cpuFrame", ToString(frame.cpuFrameDuration)},
                        {"submit", ToString(frame.submitDuration)},
                        {"gpuCompletion", ToString(frame.gpuCompletionDuration)},
                        {"wsiCompletion", ToString(frame.wsiCompletionDuration)},
                        {"overallPresentResult", frame.overallPresentResult}});
    if (batch.IsErr()) {
        return batch;
    }
    constexpr std::uint32_t kBatchTarget = std::numeric_limits<std::uint32_t>::max();
    auto frameTiming = evidence.RecordTiming(phase, frame.frameIndex, kBatchTarget, "cpu-frame",
                                             frame.cpuFrameDuration, frame.overallPresentResult);
    if (frameTiming.IsErr()) {
        return frameTiming;
    }
    auto submitTiming =
        evidence.RecordTiming(phase, frame.frameIndex, kBatchTarget, "submit", frame.submitDuration,
                              std::to_string(frame.graphicsSubmissionCount));
    if (submitTiming.IsErr()) {
        return submitTiming;
    }
    auto gpuTiming = evidence.RecordTiming(phase, frame.frameIndex, kBatchTarget, "gpu-completion",
                                           frame.gpuCompletionDuration, "graphics-fence");
    if (gpuTiming.IsErr()) {
        return gpuTiming;
    }
    auto wsiTiming = evidence.RecordTiming(
        phase, frame.frameIndex, kBatchTarget, "wsi-completion", frame.wsiCompletionDuration,
        frame.wsiCompletionDuration.count() == 0 ? "not-polled-this-frame" : "completion-observed");
    if (wsiTiming.IsErr()) {
        return wsiTiming;
    }
    for (const TargetFrameObservation& target : frame.targets) {
        auto targetEvent = evidence.Record(
            "frame.target", {{"phase", std::string{phase}},
                             {"frame", std::to_string(frame.frameIndex)},
                             {"target", std::to_string(target.targetIndex)},
                             {"requested", ToString(target.requested)},
                             {"rendered", ToString(target.rendered)},
                             {"presented", ToString(target.presented)},
                             {"injectedUnavailable", ToString(target.injectedUnavailable)},
                             {"acquireResult", target.acquireResult},
                             {"presentResult", target.presentResult},
                             {"extent", ToString(target.extent)}});
        if (targetEvent.IsErr()) {
            return targetEvent;
        }
        auto acquireTiming =
            evidence.RecordTiming(phase, frame.frameIndex, target.targetIndex, "acquire",
                                  target.acquireDuration, target.acquireResult);
        if (acquireTiming.IsErr()) {
            return acquireTiming;
        }
        auto presentTiming =
            evidence.RecordTiming(phase, frame.frameIndex, target.targetIndex, "present",
                                  target.presentDuration, target.presentResult);
        if (presentTiming.IsErr()) {
            return presentTiming;
        }
    }
    if (frame.graphicsSubmissionCount != 1) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "renderable probe frame did not execute exactly one submission",
                                 ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto RequireTargetPresented(const BatchFrameObservation& frame,
                                          std::uint32_t targetIndex, std::string_view context)
    -> Result<void> {
    const auto found = std::find_if(
        frame.targets.begin(), frame.targets.end(),
        [&](const TargetFrameObservation& target) { return target.targetIndex == targetIndex; });
    if (found == frame.targets.end() || !found->presented) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 std::string(context) + " did not present required target " +
                                     std::to_string(targetIndex),
                                 ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto RecordRetirement(ProbeEvidence& evidence, std::string_view operation,
                                    const RetirementObservation& observation) -> Result<void> {
    auto event = evidence.Record("target.retirement",
                                 {{"operation", std::string{operation}},
                                  {"target", std::to_string(observation.targetIndex)},
                                  {"gpuCompletionMode", observation.gpuCompletionMode},
                                  {"wsiCompletionMode", observation.wsiCompletionMode},
                                  {"gpuCompletion", ToString(observation.gpuCompletionDuration)},
                                  {"wsiCompletion", ToString(observation.wsiCompletionDuration)}});
    if (event.IsErr()) {
        return event;
    }
    auto gpu =
        evidence.RecordTiming(operation, 0, observation.targetIndex, "retirement-gpu",
                              observation.gpuCompletionDuration, observation.gpuCompletionMode);
    if (gpu.IsErr()) {
        return gpu;
    }
    return evidence.RecordTiming(operation, 0, observation.targetIndex, "retirement-wsi",
                                 observation.wsiCompletionDuration, observation.wsiCompletionMode);
}

[[nodiscard]] auto ShowPreparedWindows(const ProbeOptions& options, ProbeEvidence& evidence,
                                       SdlRuntime& runtime, std::span<ProbeWindow> windows,
                                       const BatchFrameObservation& preparedFrame) -> Result<void> {
    const HWND foregroundBefore = GetForegroundWindow();
    for (ProbeWindow& window : windows) {
        auto beforeExtent = window.PixelSize();
        if (beforeExtent.IsErr()) {
            return Result<void>::Err(std::move(beforeExtent).TakeError());
        }
        auto show = window.ShowNoActivate();
        if (show.IsErr()) {
            return show;
        }
        const HRESULT flushResult = DwmFlush();
        if (FAILED(flushResult)) {
            return Result<void>::Err(MakeHresultError("DwmFlush(first show)", flushResult));
        }
        auto pump = PumpOrFail(runtime, std::chrono::milliseconds{120});
        if (pump.IsErr()) {
            return pump;
        }
        auto native = window.NativeWindow();
        if (native.IsErr()) {
            return Result<void>::Err(std::move(native).TakeError());
        }
        auto pixel = CaptureWindowCenterPixel(native.Unwrap());
        if (pixel.IsErr()) {
            return Result<void>::Err(std::move(pixel).TakeError());
        }
        auto afterExtent = window.PixelSize();
        if (afterExtent.IsErr()) {
            return Result<void>::Err(std::move(afterExtent).TakeError());
        }
        const ProbeColor expected = ProbeColorForTarget(window.Index(), preparedFrame.frameIndex);
        CapturedPixel captured = pixel.Unwrap();
        bool matches = PixelMatchesColor(captured, expected);
        bool emptyColor = IsBlackOrWhite(captured);
        RECT client{};
        if (!GetClientRect(native.Unwrap(), &client)) {
            return Result<void>::Err(ErrorCode::PlatformFailure,
                                     "GetClientRect failed during first-show ownership sample",
                                     ErrorSubsystem::Platform);
        }
        POINT center{.x = (client.right - client.left) / 2, .y = (client.bottom - client.top) / 2};
        if (!ClientToScreen(native.Unwrap(), &center)) {
            return Result<void>::Err(ErrorCode::PlatformFailure,
                                     "ClientToScreen failed during first-show ownership sample",
                                     ErrorSubsystem::Platform);
        }
        const HWND initialSample = GetAncestor(WindowFromPoint(center), GA_ROOT);
        const bool wasTopmost =
            (GetWindowLongPtrW(native.Unwrap(), GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        bool visibilityOverrideApplied = false;
        if (!matches || emptyColor || initialSample != native.Unwrap()) {
            visibilityOverrideApplied = true;
            if (!SetWindowPos(native.Unwrap(), HWND_TOPMOST, 0, 0, 0, 0,
                              SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
                return Result<void>::Err(
                    ErrorCode::PlatformFailure,
                    "SetWindowPos failed for first-show capture visibility override",
                    ErrorSubsystem::Platform);
            }
            const HRESULT overrideFlush = DwmFlush();
            if (FAILED(overrideFlush)) {
                return Result<void>::Err(
                    MakeHresultError("DwmFlush(first-show visibility override)", overrideFlush));
            }
            pump = PumpOrFail(runtime, std::chrono::milliseconds{50});
            if (pump.IsErr()) {
                return pump;
            }
            auto overridePixel = CaptureWindowCenterPixel(native.Unwrap());
            if (overridePixel.IsErr()) {
                return Result<void>::Err(std::move(overridePixel).TakeError());
            }
            captured = overridePixel.Unwrap();
            matches = PixelMatchesColor(captured, expected);
            emptyColor = IsBlackOrWhite(captured);
            if (!SetWindowPos(native.Unwrap(), wasTopmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0,
                              0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
                return Result<void>::Err(
                    ErrorCode::PlatformFailure,
                    "SetWindowPos failed to restore first-show capture Z order",
                    ErrorSubsystem::Platform);
            }
        }
        const HWND finalSample = GetAncestor(WindowFromPoint(center), GA_ROOT);
        const std::string artifactName =
            "first-show-target-" + std::to_string(window.Index()) + ".bmp";
        auto frameCapture = CaptureWindowClientBmp(
            native.Unwrap(), evidence.RunDirectory() / artifactName, expected);
        if (frameCapture.IsErr()) {
            return Result<void>::Err(std::move(frameCapture).TakeError());
        }
        const std::uint64_t matchPermille =
            frameCapture.Unwrap().totalPixelCount == 0
                ? 0
                : (frameCapture.Unwrap().matchingPixelCount * 1000ULL) /
                      frameCapture.Unwrap().totalPixelCount;
        auto event = evidence.Record(
            "first_show.pixel",
            {{"target", std::to_string(window.Index())},
             {"presentedBeforeShow", "true"},
             {"preShowExtent", ToString(beforeExtent.Unwrap())},
             {"postShowExtent", ToString(afterExtent.Unwrap())},
             {"capturedRgb", std::to_string(captured.red) + "," + std::to_string(captured.green) +
                                 "," + std::to_string(captured.blue)},
             {"matchesPreparedClear", ToString(matches)},
             {"blackOrWhite", ToString(emptyColor)},
             {"initialSampledTopLevel", std::to_string(static_cast<std::uint64_t>(
                                            reinterpret_cast<std::uintptr_t>(initialSample)))},
             {"finalSampledTopLevel", std::to_string(static_cast<std::uint64_t>(
                                          reinterpret_cast<std::uintptr_t>(finalSample)))},
             {"visibilityOverrideApplied", ToString(visibilityOverrideApplied)},
             {"artifact", artifactName},
             {"captureTool", "win32-gdi-bitblt-v1"},
             {"matchingPixels", std::to_string(frameCapture.Unwrap().matchingPixelCount)},
             {"totalPixels", std::to_string(frameCapture.Unwrap().totalPixelCount)},
             {"matchPermille", std::to_string(matchPermille)},
             {"noActivation", ToString(GetForegroundWindow() == foregroundBefore)}});
        if (event.IsErr()) {
            return event;
        }
        if (beforeExtent.Unwrap() != afterExtent.Unwrap() || !matches || emptyColor ||
            matchPermille < 350) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "first native Show did not preserve the prepared non-empty backbuffer",
                ErrorSubsystem::Rendering);
        }
    }
    return evidence.Record("first_show.complete",
                           {{"backend", ProbeBackendName(options.backend)},
                            {"windowCount", std::to_string(windows.size())}});
}

[[nodiscard]] auto
ExerciseLifecycle(const ProbeOptions& options, ProbeEvidence& evidence, SdlRuntime& runtime,
                  const std::vector<DisplaySnapshot>& displays, std::vector<ProbeWindow>& windows,
                  ProbePresentationBackend& backend, std::array<bool, kMaximumTargets>& eligible,
                  std::uint64_t& nextFrame) -> Result<void> {
    if (!options.exerciseLifecycle || windows.size() < 2) {
        return evidence.Record("lifecycle.skipped",
                               {{"reason", windows.size() < 2 ? "single-target scenario"
                                                              : "disabled by command line"}});
    }
    constexpr std::uint32_t kAuxiliary = 1;

    const PixelExtent resizedLogical{.width = options.extent.width + 96,
                                     .height = options.extent.height + 64};
    auto setSize = windows[kAuxiliary].SetLogicalSize(resizedLogical);
    if (setSize.IsErr()) {
        return setSize;
    }
    auto pump = PumpOrFail(runtime, std::chrono::milliseconds{32});
    if (pump.IsErr()) {
        return pump;
    }
    auto resizedPixels = windows[kAuxiliary].PixelSize();
    if (resizedPixels.IsErr()) {
        return Result<void>::Err(std::move(resizedPixels).TakeError());
    }
    auto resized = backend.ResizeTarget(kAuxiliary, resizedPixels.Unwrap());
    if (resized.IsErr()) {
        return Result<void>::Err(std::move(resized).TakeError());
    }
    auto resizeEvidence = RecordRetirement(evidence, "resize", resized.Unwrap());
    if (resizeEvidence.IsErr()) {
        return resizeEvidence;
    }
    auto resizeFrame = backend.PresentFrame(nextFrame++, eligible, false);
    if (resizeFrame.IsErr()) {
        return Result<void>::Err(std::move(resizeFrame).TakeError());
    }
    auto recordResize = RecordBatch(evidence, "lifecycle-resize", resizeFrame.Unwrap());
    if (recordResize.IsErr()) {
        return recordResize;
    }

    auto minimize = windows[kAuxiliary].Minimize();
    if (minimize.IsErr()) {
        return minimize;
    }
    pump = PumpOrFail(runtime, std::chrono::milliseconds{32});
    if (pump.IsErr()) {
        return pump;
    }
    eligible[kAuxiliary] = false;
    auto minimizedFrame = backend.PresentFrame(nextFrame++, eligible, false);
    if (minimizedFrame.IsErr()) {
        return Result<void>::Err(std::move(minimizedFrame).TakeError());
    }
    auto recordMinimized =
        RecordBatch(evidence, "lifecycle-aux-minimized", minimizedFrame.Unwrap());
    if (recordMinimized.IsErr()) {
        return recordMinimized;
    }
    auto primaryPresented = RequireTargetPresented(minimizedFrame.Unwrap(), 0, "aux minimize");
    if (primaryPresented.IsErr()) {
        return primaryPresented;
    }
    auto restore = windows[kAuxiliary].Restore();
    if (restore.IsErr()) {
        return restore;
    }
    pump = PumpOrFail(runtime, std::chrono::milliseconds{32});
    if (pump.IsErr()) {
        return pump;
    }
    auto restoredExtent = windows[kAuxiliary].PixelSize();
    if (restoredExtent.IsErr()) {
        return Result<void>::Err(std::move(restoredExtent).TakeError());
    }
    auto restoredTarget = backend.ResizeTarget(kAuxiliary, restoredExtent.Unwrap());
    if (restoredTarget.IsErr()) {
        return Result<void>::Err(std::move(restoredTarget).TakeError());
    }
    auto restoreEvidence = RecordRetirement(evidence, "restore-recreate", restoredTarget.Unwrap());
    if (restoreEvidence.IsErr()) {
        return restoreEvidence;
    }
    eligible[kAuxiliary] = true;

    eligible[0] = false;
    auto minimizePrimary = windows[0].Minimize();
    if (minimizePrimary.IsErr()) {
        return minimizePrimary;
    }
    pump = PumpOrFail(runtime, std::chrono::milliseconds{32});
    if (pump.IsErr()) {
        return pump;
    }
    auto fallbackFrame = backend.PresentFrame(nextFrame++, eligible, false);
    if (fallbackFrame.IsErr()) {
        return Result<void>::Err(std::move(fallbackFrame).TakeError());
    }
    auto recordFallback =
        RecordBatch(evidence, "lifecycle-primary-minimized", fallbackFrame.Unwrap());
    if (recordFallback.IsErr()) {
        return recordFallback;
    }
    auto auxiliaryPresented =
        RequireTargetPresented(fallbackFrame.Unwrap(), kAuxiliary, "primary minimize fallback");
    if (auxiliaryPresented.IsErr()) {
        return auxiliaryPresented;
    }
    auto restorePrimary = windows[0].Restore();
    if (restorePrimary.IsErr()) {
        return restorePrimary;
    }
    pump = PumpOrFail(runtime, std::chrono::milliseconds{32});
    if (pump.IsErr()) {
        return pump;
    }
    auto primaryExtent = windows[0].PixelSize();
    if (primaryExtent.IsErr()) {
        return Result<void>::Err(std::move(primaryExtent).TakeError());
    }
    auto primaryRecreate = backend.ResizeTarget(0, primaryExtent.Unwrap());
    if (primaryRecreate.IsErr()) {
        return Result<void>::Err(std::move(primaryRecreate).TakeError());
    }
    auto primaryEvidence =
        RecordRetirement(evidence, "primary-restore-recreate", primaryRecreate.Unwrap());
    if (primaryEvidence.IsErr()) {
        return primaryEvidence;
    }
    eligible[0] = true;

    auto mainHandle = windows[0].NativeWindow();
    if (mainHandle.IsErr()) {
        return Result<void>::Err(std::move(mainHandle).TakeError());
    }
    auto mainPosition = windows[0].SetPosition(displays.front().x + 24, displays.front().y + 24);
    if (mainPosition.IsErr()) {
        return mainPosition;
    }
    auto coverPosition =
        windows[kAuxiliary].SetPosition(displays.front().x + 24, displays.front().y + 24);
    if (coverPosition.IsErr()) {
        return coverPosition;
    }
    if (!SetWindowPos(mainHandle.Unwrap(), HWND_TOP, 0, 0, 0, 0,
                      SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 "SetWindowPos failed during occlusion exercise",
                                 ErrorSubsystem::Platform);
    }
    const HRESULT occlusionFlush = DwmFlush();
    if (FAILED(occlusionFlush)) {
        return Result<void>::Err(MakeHresultError("DwmFlush(occlusion)", occlusionFlush));
    }
    auto occludedFrame = backend.PresentFrame(nextFrame++, eligible, false);
    if (occludedFrame.IsErr()) {
        return Result<void>::Err(std::move(occludedFrame).TakeError());
    }
    auto recordOccluded = RecordBatch(evidence, "lifecycle-aux-covered", occludedFrame.Unwrap());
    if (recordOccluded.IsErr()) {
        return recordOccluded;
    }
    auto occlusionEvent =
        evidence.Record("lifecycle.occlusion",
                        {{"method", "aux client area covered by primary native window"},
                         {"backendResult", occludedFrame.Unwrap().overallPresentResult},
                         {"policy", "target remains local; no process quit or device teardown"}});
    if (occlusionEvent.IsErr()) {
        return occlusionEvent;
    }
    auto rearrangeAux = ArrangeWindow(windows[kAuxiliary], displays.front(), resizedLogical);
    if (rearrangeAux.IsErr()) {
        return rearrangeAux;
    }

    if (displays.size() >= 2) {
        auto destination = std::find_if(
            std::next(displays.begin()), displays.end(),
            [](const DisplaySnapshot& display) { return display.x < 0 || display.y < 0; });
        if (destination == displays.end()) {
            destination = std::next(displays.begin());
        }
        auto move = windows[kAuxiliary].SetPosition(destination->x + 32, destination->y + 32);
        if (move.IsErr()) {
            return move;
        }
        pump = PumpOrFail(runtime, std::chrono::milliseconds{64});
        if (pump.IsErr()) {
            return pump;
        }
        auto movedExtent = windows[kAuxiliary].PixelSize();
        auto movedScale = windows[kAuxiliary].DisplayScale();
        if (movedExtent.IsErr()) {
            return Result<void>::Err(std::move(movedExtent).TakeError());
        }
        if (movedScale.IsErr()) {
            return Result<void>::Err(std::move(movedScale).TakeError());
        }
        const SDL_DisplayID actualDisplay =
            SDL_GetDisplayForWindow(windows[kAuxiliary].SdlWindow());
        if (actualDisplay == 0 || actualDisplay != destination->nativeId) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "cross-monitor move did not settle on the requested SDL display",
                ErrorSubsystem::Platform);
        }
        auto movedTarget = backend.ResizeTarget(kAuxiliary, movedExtent.Unwrap());
        if (movedTarget.IsErr()) {
            return Result<void>::Err(std::move(movedTarget).TakeError());
        }
        auto movedRetirement =
            RecordRetirement(evidence, "cross-monitor-recreate", movedTarget.Unwrap());
        if (movedRetirement.IsErr()) {
            return movedRetirement;
        }
        auto monitorEvent = evidence.Record(
            "lifecycle.cross_monitor",
            {{"display", std::to_string(destination->index)},
             {"nativeDisplayId", std::to_string(actualDisplay)},
             {"position",
              std::to_string(destination->x + 32) + "," + std::to_string(destination->y + 32)},
             {"negativeCoordinate", ToString(destination->x < 0 || destination->y < 0)},
             {"contentScale", std::to_string(movedScale.Unwrap())},
             {"refreshHz", std::to_string(destination->refreshRate)},
             {"pixelExtent", ToString(movedExtent.Unwrap())}});
        if (monitorEvent.IsErr()) {
            return monitorEvent;
        }
        auto movedFrame = backend.PresentFrame(nextFrame++, eligible, false);
        if (movedFrame.IsErr()) {
            return Result<void>::Err(std::move(movedFrame).TakeError());
        }
        auto recordMoved = RecordBatch(evidence, "lifecycle-cross-monitor", movedFrame.Unwrap());
        if (recordMoved.IsErr()) {
            return recordMoved;
        }
    } else {
        auto unavailable = evidence.Record(
            "lifecycle.cross_monitor_unavailable",
            {{"reason", "SDL reported fewer than two displays; no support claim made"}});
        if (unavailable.IsErr()) {
            return unavailable;
        }
    }

    auto release = backend.ReleaseTarget(kAuxiliary);
    if (release.IsErr()) {
        return Result<void>::Err(std::move(release).TakeError());
    }
    auto releaseEvidence = RecordRetirement(evidence, "close-before-window", release.Unwrap());
    if (releaseEvidence.IsErr()) {
        return releaseEvidence;
    }
    windows[kAuxiliary].Destroy();
    auto destroyed = evidence.Record(
        "window.destroyed", {{"target", std::to_string(kAuxiliary)},
                             {"targetResourcesReleasedFirst", "true"},
                             {"mainWindowStillLive", ToString(windows[0].SdlWindow() != nullptr)}});
    if (destroyed.IsErr()) {
        return destroyed;
    }
    auto replacement = ProbeWindow::Create(options.backend, kAuxiliary, options.extent);
    if (replacement.IsErr()) {
        return Result<void>::Err(std::move(replacement).TakeError());
    }
    windows[kAuxiliary] = std::move(replacement).Unwrap();
    auto arrangeReplacement = ArrangeWindow(windows[kAuxiliary], displays.front(), options.extent);
    if (arrangeReplacement.IsErr()) {
        return arrangeReplacement;
    }
    auto add = backend.AddTarget(kAuxiliary, windows[kAuxiliary]);
    if (add.IsErr()) {
        return add;
    }
    const std::uint64_t replacementFrameIndex = nextFrame++;
    auto replacementFrame = backend.PresentFrame(replacementFrameIndex, eligible, false);
    if (replacementFrame.IsErr()) {
        return Result<void>::Err(std::move(replacementFrame).TakeError());
    }
    auto recordReplacement =
        RecordBatch(evidence, "lifecycle-recreated-hidden", replacementFrame.Unwrap());
    if (recordReplacement.IsErr()) {
        return recordReplacement;
    }
    auto replacementPresented =
        RequireTargetPresented(replacementFrame.Unwrap(), kAuxiliary, "recreated hidden target");
    if (replacementPresented.IsErr()) {
        return replacementPresented;
    }
    auto showReplacement = windows[kAuxiliary].ShowNoActivate();
    if (showReplacement.IsErr()) {
        return showReplacement;
    }
    const HRESULT recreateFlush = DwmFlush();
    if (FAILED(recreateFlush)) {
        return Result<void>::Err(MakeHresultError("DwmFlush(recreated show)", recreateFlush));
    }
    pump = PumpOrFail(runtime, std::chrono::milliseconds{120});
    if (pump.IsErr()) {
        return pump;
    }
    auto replacementHandle = windows[kAuxiliary].NativeWindow();
    if (replacementHandle.IsErr()) {
        return Result<void>::Err(std::move(replacementHandle).TakeError());
    }
    auto replacementPixel = CaptureWindowCenterPixel(replacementHandle.Unwrap());
    if (replacementPixel.IsErr()) {
        return Result<void>::Err(std::move(replacementPixel).TakeError());
    }
    const ProbeColor replacementColor = ProbeColorForTarget(kAuxiliary, replacementFrameIndex);
    const bool replacementMatches =
        PixelMatchesColor(replacementPixel.Unwrap(), replacementColor) &&
        !IsBlackOrWhite(replacementPixel.Unwrap());
    constexpr std::string_view kReplacementArtifact = "recreated-first-show-target-1.bmp";
    auto replacementCapture =
        CaptureWindowClientBmp(replacementHandle.Unwrap(),
                               evidence.RunDirectory() / kReplacementArtifact, replacementColor);
    if (replacementCapture.IsErr()) {
        return Result<void>::Err(std::move(replacementCapture).TakeError());
    }
    const std::uint64_t replacementMatchPermille =
        replacementCapture.Unwrap().totalPixelCount == 0
            ? 0
            : (replacementCapture.Unwrap().matchingPixelCount * 1000ULL) /
                  replacementCapture.Unwrap().totalPixelCount;
    auto recreateEvent =
        evidence.Record("lifecycle.recreated_first_show",
                        {{"target", std::to_string(kAuxiliary)},
                         {"presentedBeforeShow", "true"},
                         {"pixelMatches", ToString(replacementMatches)},
                         {"artifact", std::string{kReplacementArtifact}},
                         {"matchPermille", std::to_string(replacementMatchPermille)},
                         {"mainWindowStillLive", ToString(windows[0].SdlWindow() != nullptr)}});
    if (recreateEvent.IsErr()) {
        return recreateEvent;
    }
    if (!replacementMatches || replacementMatchPermille < 350) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "recreated target first Show exposed an empty backbuffer",
                                 ErrorSubsystem::Rendering);
    }
    auto soakPolicy =
        evidence.Record("lifecycle.recreate_soak_policy",
                        {{"cyclesAfterVisibleProof", std::to_string(options.recreateCycles - 1U)},
                         {"nativeVisibility", options.showRecreateSoak ? "shown" : "hidden"},
                         {"operatorVisibleFlashingExpected", ToString(options.showRecreateSoak)}});
    if (soakPolicy.IsErr()) {
        return soakPolicy;
    }
    for (std::uint32_t cycle = 1; cycle < options.recreateCycles; ++cycle) {
        auto cycleRelease = backend.ReleaseTarget(kAuxiliary);
        if (cycleRelease.IsErr()) {
            return Result<void>::Err(std::move(cycleRelease).TakeError());
        }
        auto cycleRetirement =
            RecordRetirement(evidence, "soak-close-before-window", cycleRelease.Unwrap());
        if (cycleRetirement.IsErr()) {
            return cycleRetirement;
        }
        windows[kAuxiliary].Destroy();
        auto cycleWindow = ProbeWindow::Create(options.backend, kAuxiliary, options.extent);
        if (cycleWindow.IsErr()) {
            return Result<void>::Err(std::move(cycleWindow).TakeError());
        }
        windows[kAuxiliary] = std::move(cycleWindow).Unwrap();
        auto cycleArrange = ArrangeWindow(windows[kAuxiliary], displays.front(), options.extent);
        if (cycleArrange.IsErr()) {
            return cycleArrange;
        }
        auto cycleAdd = backend.AddTarget(kAuxiliary, windows[kAuxiliary]);
        if (cycleAdd.IsErr()) {
            return cycleAdd;
        }
        const std::uint64_t cycleFrameIndex = nextFrame++;
        auto cycleFrame = backend.PresentFrame(cycleFrameIndex, eligible, false);
        if (cycleFrame.IsErr()) {
            return Result<void>::Err(std::move(cycleFrame).TakeError());
        }
        auto cycleBatch = RecordBatch(evidence, "soak-recreated-hidden", cycleFrame.Unwrap());
        if (cycleBatch.IsErr()) {
            return cycleBatch;
        }
        auto cyclePresented =
            RequireTargetPresented(cycleFrame.Unwrap(), kAuxiliary, "soak recreated target");
        if (cyclePresented.IsErr()) {
            return cyclePresented;
        }
        if (options.showRecreateSoak) {
            auto cycleShow = windows[kAuxiliary].ShowNoActivate();
            if (cycleShow.IsErr()) {
                return cycleShow;
            }
            const HRESULT cycleFlush = DwmFlush();
            if (FAILED(cycleFlush)) {
                return Result<void>::Err(MakeHresultError("DwmFlush(soak recreate)", cycleFlush));
            }
        }
        pump = PumpOrFail(runtime, std::chrono::milliseconds{1});
        if (pump.IsErr()) {
            return pump;
        }
        auto cycleEvent =
            evidence.Record("lifecycle.recreate_cycle",
                            {{"cycle", std::to_string(cycle + 1U)},
                             {"targetResourcesReleasedBeforeWindow", "true"},
                             {"presentedWhileHidden", "true"},
                             {"nativeShowAttempted", ToString(options.showRecreateSoak)},
                             {"mainWindowStillLive", ToString(windows[0].SdlWindow() != nullptr)}});
        if (cycleEvent.IsErr()) {
            return cycleEvent;
        }
    }
    return evidence.Record(
        "lifecycle.complete",
        {{"auxCloseDidNotAffectMain", "true"},
         {"resourceBeforeWindowOrder", "true"},
         {"recreateCycles", std::to_string(options.recreateCycles)},
         {"recreateSoakVisibility", options.showRecreateSoak ? "shown" : "hidden"}});
}

[[nodiscard]] auto RunProbe(const ProbeOptions& options, ProbeEvidence& evidence) -> Result<void> {
    auto sdl = SdlRuntime::Create();
    if (sdl.IsErr()) {
        return Result<void>::Err(std::move(sdl).TakeError());
    }
    SdlRuntime runtime = std::move(sdl).Unwrap();
    auto process = RecordProcessEnvironment(evidence);
    if (process.IsErr()) {
        return process;
    }
    auto topology = QueryDisplayTopology();
    if (topology.IsErr()) {
        return Result<void>::Err(std::move(topology).TakeError());
    }
    std::vector<DisplaySnapshot> displays = std::move(topology).Unwrap();
    auto topologyEvidence = RecordDisplayTopology(evidence, displays);
    if (topologyEvidence.IsErr()) {
        return topologyEvidence;
    }

    std::vector<ProbeWindow> windows;
    windows.reserve(options.windowCount);
    for (std::uint32_t index = 0; index < options.windowCount; ++index) {
        auto created = ProbeWindow::Create(options.backend, index, options.extent);
        if (created.IsErr()) {
            return Result<void>::Err(std::move(created).TakeError());
        }
        windows.push_back(std::move(created).Unwrap());
        auto arranged = ArrangeWindow(windows.back(), displays.front(), options.extent);
        if (arranged.IsErr()) {
            return arranged;
        }
        auto windowEvidence = RecordWindowCreated(evidence, windows.back());
        if (windowEvidence.IsErr()) {
            return windowEvidence;
        }
        if (!windows.back().IsHidden()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "window became visible before backend first Present",
                                     ErrorSubsystem::Platform);
        }
    }

    Result<std::unique_ptr<ProbePresentationBackend>> backendResult =
        options.backend == ProbeBackend::Vulkan
            ? CreateVulkanMultiWindowProbe(windows, options.enableValidation)
            : CreateD3D12MultiWindowProbe(windows, options.enableValidation);
    if (backendResult.IsErr()) {
        return Result<void>::Err(std::move(backendResult).TakeError());
    }
    std::unique_ptr<ProbePresentationBackend> backend = std::move(backendResult).Unwrap();
    auto environment = backend->RecordEnvironment(evidence);
    if (environment.IsErr()) {
        return environment;
    }

    std::array<bool, kMaximumTargets> eligible{};
    std::fill_n(eligible.begin(), options.windowCount, true);
    std::uint64_t nextFrame = 0;
    auto prepared = backend->PresentFrame(nextFrame++, eligible, false);
    if (prepared.IsErr()) {
        return Result<void>::Err(std::move(prepared).TakeError());
    }
    auto preparedEvidence = RecordBatch(evidence, "hidden-first-present", prepared.Unwrap());
    if (preparedEvidence.IsErr()) {
        return preparedEvidence;
    }
    for (std::uint32_t index = 0; index < options.windowCount; ++index) {
        auto presented = RequireTargetPresented(prepared.Unwrap(), index, "hidden first frame");
        if (presented.IsErr()) {
            return presented;
        }
    }
    auto firstShow = ShowPreparedWindows(options, evidence, runtime, windows, prepared.Unwrap());
    if (firstShow.IsErr()) {
        return firstShow;
    }

    bool injectionObserved = options.windowCount < 2;
    for (std::uint32_t frame = 0; frame < options.steadyFrames; ++frame) {
        auto pump = PumpOrFail(runtime, std::chrono::milliseconds{0});
        if (pump.IsErr()) {
            return pump;
        }
        const bool inject = options.windowCount > 1 && frame == options.steadyFrames / 2U;
        auto observed = backend->PresentFrame(nextFrame++, eligible, inject);
        if (observed.IsErr()) {
            return Result<void>::Err(std::move(observed).TakeError());
        }
        auto recorded =
            RecordBatch(evidence, inject ? "steady-injected" : "steady", observed.Unwrap());
        if (recorded.IsErr()) {
            return recorded;
        }
        auto primary = RequireTargetPresented(observed.Unwrap(), 0, "steady frame");
        if (primary.IsErr()) {
            return primary;
        }
        if (inject) {
            const bool hasInjected = std::any_of(
                observed.Unwrap().targets.begin(), observed.Unwrap().targets.end(),
                [](const TargetFrameObservation& target) { return target.injectedUnavailable; });
            if (!hasInjected) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "follower-unavailable injection was not preserved as a target-local result",
                    ErrorSubsystem::Rendering);
            }
            injectionObserved = true;
        }
    }
    if (!injectionObserved) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "follower-unavailable injection scenario did not execute",
                                 ErrorSubsystem::Rendering);
    }

    auto retirementCapability = backend->RecordRetirementCapabilityEvidence(evidence);
    if (retirementCapability.IsErr()) {
        return retirementCapability;
    }

    auto lifecycle = ExerciseLifecycle(options, evidence, runtime, displays, windows, *backend,
                                       eligible, nextFrame);
    if (lifecycle.IsErr()) {
        return lifecycle;
    }

    const std::string capability = backend->CapabilityDecision();
    for (std::uint32_t index = 0; index < options.windowCount; ++index) {
        auto retirement = backend->ReleaseTarget(index);
        if (retirement.IsErr()) {
            return Result<void>::Err(std::move(retirement).TakeError());
        }
        auto recorded = RecordRetirement(evidence, "shutdown", retirement.Unwrap());
        if (recorded.IsErr()) {
            return recorded;
        }
    }
    auto finalized = backend->FinalizeForValidation();
    if (finalized.IsErr()) {
        return finalized;
    }
    auto debugArtifacts = backend->WriteDebugArtifacts(evidence);
    if (debugArtifacts.IsErr()) {
        return debugArtifacts;
    }
    const std::uint32_t validationIssues = backend->ValidationIssueCount();
    auto validationGate =
        evidence.Record("validation.gate", {{"issueCount", std::to_string(validationIssues)},
                                            {"passed", ToString(validationIssues == 0)}});
    if (validationGate.IsErr()) {
        return validationGate;
    }
    if (validationIssues != 0) {
        return Result<void>::Err(ErrorCode::BackendFailure,
                                 "backend validation/debug layer reported correctness issues",
                                 ErrorSubsystem::Rendering);
    }
    backend.reset();
    for (ProbeWindow& window : windows) {
        window.Destroy();
    }
    auto shutdown =
        evidence.Record("shutdown.complete", {{"allTargetResourcesReleasedBeforeWindows", "true"},
                                              {"backendDestroyedBeforeSdlQuit", "true"}});
    if (shutdown.IsErr()) {
        return shutdown;
    }
    return evidence.WriteSummary(true, capability,
                                 "M1-0 backend scenario completed with closed lifetime evidence");
}

} // namespace

} // namespace duct::multi_window_probe

int wmain(int argc, wchar_t** argv) {
    using namespace duct;
    using namespace duct::multi_window_probe;

    auto optionsResult = ParseProbeOptions(argc, argv);
    if (optionsResult.IsErr()) {
        const Error& error = optionsResult.GetError();
        if (error.Message() == "help requested") {
            return 0;
        }
        std::fprintf(stderr, "multi_window_presentation_probe: %s\n", FormatError(error).c_str());
        return 2;
    }
    ProbeOptions options = std::move(optionsResult).Unwrap();
    auto evidenceResult = ProbeEvidence::Create(options);
    if (evidenceResult.IsErr()) {
        std::fprintf(stderr, "multi_window_presentation_probe: %s\n",
                     FormatError(evidenceResult.GetError()).c_str());
        return 2;
    }
    ProbeEvidence evidence = std::move(evidenceResult).Unwrap();
    auto run = RunProbe(options, evidence);
    if (run.IsErr()) {
        const std::string formatted = FormatError(run.GetError());
        std::fprintf(stderr, "multi_window_presentation_probe failed: %s\n", formatted.c_str());
        auto failureEvent = evidence.Record("probe.failed", {{"error", formatted}});
        if (failureEvent.IsErr()) {
            std::fprintf(stderr, "failed to record probe failure: %s\n",
                         FormatError(failureEvent.GetError()).c_str());
        }
        auto summary = evidence.WriteSummary(false, "unavailable", formatted);
        if (summary.IsErr()) {
            std::fprintf(stderr, "failed to write probe summary: %s\n",
                         FormatError(summary.GetError()).c_str());
        }
        return 1;
    }
    std::printf("multi_window_presentation_probe succeeded: %s\n",
                evidence.RunDirectory().string().c_str());
    return 0;
}
