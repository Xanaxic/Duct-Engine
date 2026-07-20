#include "probe_evidence.h"
#include "probe_options.h"
#include "sdl_workspace_window.h"
#include "win32_probe_support.h"
#include "win32_splash_window.h"

#include "engine/core/error/error.h"
#include "engine/core/io/path_codec.h"

#include <Windows.h>

#include <cstdio>
#include <string>
#include <utility>

namespace duct::startup_handoff_probe {

namespace {

[[nodiscard]] auto ExtentText(PixelExtent extent) -> std::string {
    return std::to_string(extent.width) + "x" + std::to_string(extent.height);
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

[[nodiscard]] auto RunWindowFoundation(const ProbeOptions& options, ProbeEvidence& evidence)
    -> Result<void> {
    const DPI_AWARENESS_CONTEXT processContext = GetThreadDpiAwarenessContext();
    const std::string processAwareness = DpiAwarenessName(processContext);
    auto processEvent = evidence.Record(
        "process.dpi_awareness",
        {{"awareness", processAwareness},
         {"perMonitorV2", ToEvidenceString(IsPerMonitorV2Awareness(processContext))}});
    if (processEvent.IsErr()) {
        return processEvent;
    }
    if (!IsPerMonitorV2Awareness(processContext)) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "probe process is not Per-Monitor V2 before the first HWND; manifest is ineffective",
            ErrorSubsystem::Platform);
    }

    auto splashResult =
        Win32SplashWindow::Create(options.backgroundPath, L"Validating process DPI awareness");
    if (splashResult.IsErr()) {
        return Result<void>::Err(std::move(splashResult).TakeError());
    }
    auto splash = std::move(splashResult).Unwrap();
    const HWND splashHandle = splash.NativeHandle();
    const UINT splashDpi = GetDpiForWindow(splashHandle);
    const std::string splashAwareness =
        DpiAwarenessName(GetWindowDpiAwarenessContext(splashHandle));
    auto splashExtent = QueryWindowClientExtent(splashHandle);
    if (splashExtent.IsErr()) {
        return Result<void>::Err(std::move(splashExtent).TakeError());
    }
    auto splashEvent = evidence.Record(
        "splash.visible",
        {{"dpi", std::to_string(splashDpi)},
         {"awareness", splashAwareness},
         {"clientExtent", ExtentText(splashExtent.Unwrap())},
         {"topmost",
          ToEvidenceString((GetWindowLongPtrW(splashHandle, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0)},
         {"noActivate", ToEvidenceString((GetWindowLongPtrW(splashHandle, GWL_EXSTYLE) &
                                          WS_EX_NOACTIVATE) != 0)}});
    if (splashEvent.IsErr()) {
        return splashEvent;
    }
    if (!IsPerMonitorV2Awareness(GetWindowDpiAwarenessContext(splashHandle))) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "native splash HWND is not Per-Monitor V2",
                                 ErrorSubsystem::Platform);
    }

    auto updateResult = splash.UpdateStatus(L"Creating SDL Workspace in hidden state");
    if (updateResult.IsErr()) {
        return updateResult;
    }

    auto sdlResult = SdlRuntime::Create();
    if (sdlResult.IsErr()) {
        return Result<void>::Err(std::move(sdlResult).TakeError());
    }
    auto sdl = std::move(sdlResult).Unwrap();
    auto workspaceResult = SdlWorkspaceWindow::Create(options.mode);
    if (workspaceResult.IsErr()) {
        return Result<void>::Err(std::move(workspaceResult).TakeError());
    }
    auto workspace = std::move(workspaceResult).Unwrap();
    auto workspaceHandle = workspace.NativeHandle();
    if (workspaceHandle.IsErr()) {
        return Result<void>::Err(std::move(workspaceHandle).TakeError());
    }
    auto logicalExtent = workspace.LogicalExtent();
    if (logicalExtent.IsErr()) {
        return Result<void>::Err(std::move(logicalExtent).TakeError());
    }
    auto pixelExtent = workspace.PixelExtentValue();
    if (pixelExtent.IsErr()) {
        return Result<void>::Err(std::move(pixelExtent).TakeError());
    }

    const HWND workspaceHwnd = workspaceHandle.Unwrap();
    const std::string workspaceAwareness =
        DpiAwarenessName(GetWindowDpiAwarenessContext(workspaceHwnd));
    auto workspaceEvent = evidence.Record("workspace.created_hidden",
                                          {{"hidden", ToEvidenceString(workspace.IsHidden())},
                                           {"logicalExtent", ExtentText(logicalExtent.Unwrap())},
                                           {"pixelExtent", ExtentText(pixelExtent.Unwrap())},
                                           {"dpi", std::to_string(GetDpiForWindow(workspaceHwnd))},
                                           {"awareness", workspaceAwareness}});
    if (workspaceEvent.IsErr()) {
        return workspaceEvent;
    }
    if (!workspace.IsHidden()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "workspace became visible before any prepared Present",
                                 ErrorSubsystem::Platform);
    }
    if (!IsPerMonitorV2Awareness(GetWindowDpiAwarenessContext(workspaceHwnd))) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "SDL Workspace HWND is not Per-Monitor V2",
                                 ErrorSubsystem::Platform);
    }

    updateResult = splash.UpdateStatus(L"Window-only foundation ready; Workspace remains hidden");
    if (updateResult.IsErr()) {
        return updateResult;
    }
    auto observeResult = sdl.ObserveFor(options.observationDuration);
    if (observeResult.IsErr()) {
        return observeResult;
    }
    auto observedEvent =
        evidence.Record("foundation.observation_complete",
                        {{"durationMs", std::to_string(options.observationDuration.count())},
                         {"workspaceStillHidden", ToEvidenceString(workspace.IsHidden())},
                         {"splashClosedByUser", ToEvidenceString(splash.WasClosedByUser())}});
    if (observedEvent.IsErr()) {
        return observedEvent;
    }
    if (!workspace.IsHidden()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "workspace visibility changed during window-only observation",
                                 ErrorSubsystem::Platform);
    }

    auto closeResult = splash.Close();
    if (closeResult.IsErr()) {
        return closeResult;
    }
    return evidence.Record("foundation.complete");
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

    if (options.mode != ProbeMode::WindowOnly) {
        return RecordFailure(
            evidence,
            duct::Error(duct::ErrorCode::InvalidState,
                        "GPU backend execution is not part of the window-foundation unit yet; "
                        "use --mode window-only",
                        duct::ErrorSubsystem::Tooling));
    }

    auto runResult = RunWindowFoundation(options, evidence);
    if (runResult.IsErr()) {
        return RecordFailure(evidence, runResult.GetError());
    }

    auto summaryResult = evidence.WriteSummary(true, "window foundation completed");
    if (summaryResult.IsErr()) {
        return RecordFailure(evidence, summaryResult.GetError());
    }
    std::printf("startup_handoff_probe window foundation completed; evidence: %s\n",
                outputPath.Unwrap().c_str());
    return 0;
}
