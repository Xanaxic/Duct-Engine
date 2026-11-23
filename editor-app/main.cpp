#include "app/bootstrap/editor_bootstrap.h"
#include "engine/core/core.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"

#if defined(DUCT_PLATFORM_WINDOWS)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#endif

#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace {

void ReportExitError(const duct::Error& error, const std::filesystem::path& logPath) {
    const auto message = duct::FormatError(error);
    std::cerr << "Editor exited with error: " << message << '\n';
    DUCT_LOG_ERROR_OBJECT(duct::log::Category{"Editor"}, error);
    const auto flushed = duct::log::EmergencyFlush();
    if (flushed.IsErr()) {
        std::cerr << "Log flush failed: " << duct::FormatError(flushed.GetError()) << '\n';
    }
#if defined(DUCT_PLATFORM_WINDOWS)
    const int length = MultiByteToWideChar(CP_UTF8, 0, message.data(),
                                           static_cast<int>(message.size()), nullptr, 0);
    std::wstring text(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, message.data(), static_cast<int>(message.size()), text.data(),
                        length);
    text += L"\n\nLog: ";
    text += logPath.wstring();
    MessageBoxW(nullptr, text.c_str(), L"Duct Editor", MB_OK | MB_ICONERROR);
#else
    std::cerr << "Log: " << logPath << '\n';
#endif
}

#if defined(DUCT_PLATFORM_WINDOWS)
using NativeArgChar = wchar_t;
#define DUCT_NATIVE_ARG(text) L##text
#else
using NativeArgChar = char;
#define DUCT_NATIVE_ARG(text) text
#endif

#if defined(DUCT_PLATFORM_WINDOWS)
constexpr std::wstring_view kProcessDpiAwarenessDiagnosticArgument =
    L"--diagnose-process-dpi-awareness";
constexpr std::string_view kLegacyPerMonitorManifestValue = "true/pm";
constexpr std::string_view kModernPerMonitorV2ManifestValue = "PerMonitorV2, PerMonitor";
constexpr WORD kEditorManifestResourceId = 1;
constexpr WORD kManifestResourceType = 24;

// This integration seam runs at the executable entry point before bootstrap, SDL, or any
// Duct-owned HWND creation. It validates both the embedded process manifest resource and the
// effective default awareness established by Windows from that manifest.
[[nodiscard]] auto TryRunProcessDpiAwarenessDiagnostic(int argc, wchar_t** argv)
    -> std::optional<int> {
    if (argc != 2 || argv[1] == nullptr ||
        std::wstring_view{argv[1]} != kProcessDpiAwarenessDiagnosticArgument) {
        return std::nullopt;
    }

    const HMODULE executableModule = GetModuleHandleW(nullptr);
    if (executableModule == nullptr) {
        std::cerr << "editor process DPI diagnostic failed: executable module unavailable\n";
        return 2;
    }

    const HRSRC manifest =
        FindResourceW(executableModule, MAKEINTRESOURCEW(kEditorManifestResourceId),
                      MAKEINTRESOURCEW(kManifestResourceType));
    if (manifest == nullptr) {
        std::cerr << "editor process DPI diagnostic failed: embedded manifest resource missing\n";
        return 3;
    }

    const HGLOBAL loadedManifest = LoadResource(executableModule, manifest);
    const DWORD manifestSize = SizeofResource(executableModule, manifest);
    const void* manifestBytes = loadedManifest == nullptr ? nullptr : LockResource(loadedManifest);
    if (manifestBytes == nullptr || manifestSize == 0) {
        std::cerr << "editor process DPI diagnostic failed: embedded manifest is unreadable\n";
        return 4;
    }

    const std::string_view manifestXml{static_cast<const char*>(manifestBytes), manifestSize};
    if (manifestXml.find(kLegacyPerMonitorManifestValue) == std::string_view::npos ||
        manifestXml.find(kModernPerMonitorV2ManifestValue) == std::string_view::npos) {
        std::cerr << "editor process DPI diagnostic failed: required DPI declarations missing\n";
        return 5;
    }

    const DPI_AWARENESS_CONTEXT context = GetThreadDpiAwarenessContext();
    if (!AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
        std::cerr << "editor process DPI diagnostic failed: expected Per-Monitor V2 awareness\n";
        return 6;
    }

    std::cout << "editor.process_dpi_awareness=per-monitor-v2\n";
    return 0;
}
#endif

[[nodiscard]] auto ParsePathArgument(const NativeArgChar* value)
    -> duct::Result<std::filesystem::path> {
#if defined(DUCT_PLATFORM_WINDOWS)
    if (value == nullptr || std::wstring_view(value).empty()) {
        return duct::Result<std::filesystem::path>::Err(duct::ErrorCode::InvalidPath,
                                                        "Path argument must not be empty",
                                                        duct::ErrorSubsystem::Application);
    }
    return duct::Result<std::filesystem::path>::Ok(std::filesystem::path{value});
#else
    if (value == nullptr) {
        return duct::Result<std::filesystem::path>::Err(duct::ErrorCode::InvalidPath,
                                                        "Path argument must not be empty",
                                                        duct::ErrorSubsystem::Application);
    }
    return duct::io::PathFromUtf8(value);
#endif
}

[[nodiscard]] auto ParseAsciiArgument(const NativeArgChar* value) -> duct::Result<std::string> {
#if defined(DUCT_PLATFORM_WINDOWS)
    const std::wstring_view nativeValue{value};
    std::string text;
    text.reserve(nativeValue.size());
    for (const wchar_t character : nativeValue) {
        if (character < 0 || character > 0x7F) {
            return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                                  "Scenario id must be ASCII",
                                                  duct::ErrorSubsystem::Application);
        }
        text.push_back(static_cast<char>(character));
    }
    return duct::Result<std::string>::Ok(std::move(text));
#else
    return duct::Result<std::string>::Ok(value);
#endif
}

auto ParseLaunchArgs(int argc, NativeArgChar** argv, duct::editor::BootstrapDesc& outArgs) -> bool {
    for (int i = 1; i < argc; ++i) {
        const std::basic_string_view<NativeArgChar> arg{argv[i]};
        if (arg == DUCT_NATIVE_ARG("--project")) {
            if (i + 1 >= argc) {
                std::cerr << "--project requires a path\n";
                return false;
            }
            auto projectPath = ParsePathArgument(argv[++i]);
            if (projectPath.IsErr()) {
                std::cerr << projectPath.GetError().Message() << '\n';
                return false;
            }
            outArgs.projectPath = std::move(projectPath).Unwrap();
            continue;
        }
        if (arg == DUCT_NATIVE_ARG("--engine-resource-root")) {
            if (i + 1 >= argc) {
                std::cerr << "--engine-resource-root requires a path\n";
                return false;
            }
            auto resourceRoot = ParsePathArgument(argv[++i]);
            if (resourceRoot.IsErr()) {
                std::cerr << resourceRoot.GetError().Message() << '\n';
                return false;
            }
            outArgs.engineResourceRoot = std::move(resourceRoot).Unwrap();
            continue;
        }
        if (arg == DUCT_NATIVE_ARG("--pm-visual-preview")) {
            outArgs.pmVisualPreview = true;
            continue;
        }
        if (arg == DUCT_NATIVE_ARG("--editor-console-visual-review")) {
            outArgs.consoleVisualReview = true;
            continue;
        }
        if (arg == DUCT_NATIVE_ARG("--editor-scene-visual-review")) {
            outArgs.sceneVisualReview = true;
            continue;
        }
        if (arg == DUCT_NATIVE_ARG("--editor-asset-browser-visual-review")) {
            outArgs.assetBrowserVisualReview = true;
            continue;
        }
        if (arg == DUCT_NATIVE_ARG("--pm-visual-preview-capture-sync")) {
            outArgs.pmVisualPreview = true;
            outArgs.pmVisualPreviewCaptureSync = true;
            continue;
        }
        if (arg == DUCT_NATIVE_ARG("--pm-visual-preview-scenario")) {
            if (i + 1 >= argc) {
                std::cerr << "--pm-visual-preview-scenario requires an id\n";
                return false;
            }
            auto scenarioText = ParseAsciiArgument(argv[++i]);
            if (scenarioText.IsErr()) {
                std::cerr << scenarioText.GetError().Message() << '\n';
                return false;
            }
            auto scenario =
                duct::editor::project_manager::ParsePreviewScenario(scenarioText.Unwrap());
            if (scenario.IsErr()) {
                std::cerr << scenario.GetError().Message() << '\n';
                return false;
            }
            outArgs.pmVisualPreview = true;
            outArgs.pmVisualPreviewScenario = scenario.Unwrap();
            continue;
        }
        if (arg == DUCT_NATIVE_ARG("--pm-visual-preview-target")) {
            if (i + 1 >= argc) {
                std::cerr << "--pm-visual-preview-target requires an id\n";
                return false;
            }
            auto targetText = ParseAsciiArgument(argv[++i]);
            if (targetText.IsErr()) {
                std::cerr << targetText.GetError().Message() << '\n';
                return false;
            }
            auto target = duct::editor::project_manager::ParseVisualTarget(targetText.Unwrap());
            if (target.IsErr()) {
                std::cerr << target.GetError().Message() << '\n';
                return false;
            }
            outArgs.pmVisualPreview = true;
            outArgs.pmVisualPreviewTarget = target.Unwrap();
            continue;
        }
#if defined(DUCT_PLATFORM_WINDOWS)
        std::wcerr << L"Unknown argument: " << arg << L'\n';
#else
        std::cerr << "Unknown argument: " << arg << '\n';
#endif
        return false;
    }
    return true;
}

#undef DUCT_NATIVE_ARG

} // namespace

#if defined(DUCT_PLATFORM_WINDOWS)
int wmain(int argc, wchar_t** argv) {
    if (const auto diagnosticExitCode = TryRunProcessDpiAwarenessDiagnostic(argc, argv);
        diagnosticExitCode.has_value()) {
        return diagnosticExitCode.value();
    }
#else
int main(int argc, char** argv) {
#endif
    std::cout << "Duct Editor " << duct::core::VersionString() << '\n';

    duct::editor::BootstrapDesc launchArgs;
    if (!ParseLaunchArgs(argc, argv, launchArgs)) {
        return 1;
    }

    const duct::log::Config logConfig;
    std::error_code pathError;
    const auto logPath = std::filesystem::absolute(logConfig.filePath, pathError);
    if (pathError) {
        std::cerr << "Cannot resolve editor log path: " << pathError.message() << '\n';
        return 1;
    }
    const auto initialized = duct::log::Init(logConfig);
    if (initialized.IsErr()) {
        ReportExitError(initialized.GetError(), logPath);
        return 1;
    }
#if defined(DUCT_RELEASE)
    duct::log::SetLevel(duct::log::Level::Debug);
#endif
    duct::Result<void> result = duct::editor::RunBootstrap(launchArgs);
    if (result.IsErr()) {
        ReportExitError(result.GetError(), logPath);
    }
    const auto shutdown = duct::log::Shutdown();
    if (shutdown.IsErr()) {
        ReportExitError(shutdown.GetError(), logPath);
        return 1;
    }
    if (result.IsErr()) {
        return 1;
    }
    return 0;
}
