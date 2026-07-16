#include "app/bootstrap/editor_bootstrap.h"
#include "engine/core/core.h"
#include "engine/core/io/path_codec.h"

#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>

namespace {

#if defined(DUCT_PLATFORM_WINDOWS)
using NativeArgChar = wchar_t;
#define DUCT_NATIVE_ARG(text) L##text
#else
using NativeArgChar = char;
#define DUCT_NATIVE_ARG(text) text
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

auto ParseLaunchArgs(int argc, NativeArgChar** argv, duct::editor::EditorBootstrapDesc& outArgs)
    -> bool {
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
            auto scenario = duct::editor::ParseProjectManagerPreviewScenario(scenarioText.Unwrap());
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
            auto target = duct::editor::ParseProjectManagerVisualTarget(targetText.Unwrap());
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
#else
int main(int argc, char** argv) {
#endif
    std::cout << "Duct Editor " << duct::core::VersionString() << '\n';

    duct::editor::EditorBootstrapDesc launchArgs;
    if (!ParseLaunchArgs(argc, argv, launchArgs)) {
        return 1;
    }

    auto result = duct::editor::RunEditorBootstrap(launchArgs);
    if (result.IsErr()) {
        std::cerr << "Editor exited with error: " << result.GetError().Message() << '\n';
        return 1;
    }
    return 0;
}
