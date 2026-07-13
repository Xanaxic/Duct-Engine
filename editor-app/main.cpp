#include "app/bootstrap/editor_bootstrap.h"
#include "engine/core/core.h"

#include <iostream>
#include <string_view>

namespace {

auto ParseLaunchArgs(int argc, char** argv, duct::editor::EditorBootstrapDesc& outArgs) -> bool {
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--project") {
            if (i + 1 >= argc) {
                std::cerr << "--project requires a path\n";
                return false;
            }
            outArgs.projectPath = argv[++i];
            continue;
        }
        if (arg == "--engine-resource-root") {
            if (i + 1 >= argc) {
                std::cerr << "--engine-resource-root requires a path\n";
                return false;
            }
            outArgs.engineResourceRoot = argv[++i];
            continue;
        }
        if (arg == "--pm-visual-preview") {
            outArgs.pmVisualPreview = true;
            continue;
        }
        if (arg == "--pm-visual-preview-capture-sync") {
            outArgs.pmVisualPreview = true;
            outArgs.pmVisualPreviewCaptureSync = true;
            continue;
        }
        if (arg == "--pm-visual-preview-scenario") {
            if (i + 1 >= argc) {
                std::cerr << "--pm-visual-preview-scenario requires an id\n";
                return false;
            }
            auto scenario = duct::editor::ParseProjectManagerVisualPreviewScenario(argv[++i]);
            if (scenario.IsErr()) {
                std::cerr << scenario.GetError().Message() << '\n';
                return false;
            }
            outArgs.pmVisualPreview = true;
            outArgs.pmVisualPreviewScenario = scenario.Unwrap();
            continue;
        }
        std::cerr << "Unknown argument: " << arg << '\n';
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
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
