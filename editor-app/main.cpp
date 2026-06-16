#include "app/editor_app.h"
#include "engine/core/core.h"

#include <iostream>
#include <string_view>

namespace {

auto ParseProjectPath(int argc, char** argv, const char*& projectPath) -> bool {
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--project") {
            if (i + 1 >= argc) {
                std::cerr << "--project requires a path\n";
                return false;
            }
            projectPath = argv[++i];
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

    const char* projectPath = nullptr;
    if (!ParseProjectPath(argc, argv, projectPath)) {
        return 1;
    }

    auto result = duct::editor::RunEditor(duct::editor::EditorLaunchDesc{
        .projectPath = projectPath,
    });
    if (result.IsErr()) {
        std::cerr << "Editor exited with error: " << result.GetMessage() << '\n';
        return 1;
    }
    return 0;
}
