#include "app/editor_app.h"
#include "engine/core/core.h"

#include <iostream>
#include <string_view>

namespace {

struct EditorLaunchArgs {
    const char* projectPath = nullptr;
    const char* engineResourceRoot = nullptr;
};

auto ParseLaunchArgs(int argc, char** argv, EditorLaunchArgs& outArgs) -> bool {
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
        std::cerr << "Unknown argument: " << arg << '\n';
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    std::cout << "Duct Editor " << duct::core::VersionString() << '\n';

    EditorLaunchArgs launchArgs;
    if (!ParseLaunchArgs(argc, argv, launchArgs)) {
        return 1;
    }

    auto result = duct::editor::RunEditor(duct::editor::EditorLaunchDesc{
        .projectPath = launchArgs.projectPath,
        .engineResourceRoot = launchArgs.engineResourceRoot,
    });
    if (result.IsErr()) {
        std::cerr << "Editor exited with error: " << result.GetMessage() << '\n';
        return 1;
    }
    return 0;
}
