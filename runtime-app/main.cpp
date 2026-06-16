#include "engine/application/application.h"
#include "engine/core/core.h"
#include "engine/core/log/log.h"

#include <cstdio>
#include <string_view>

namespace {

auto ParseProjectPath(int argc, char** argv, const char*& projectPath) -> bool {
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--project") {
            if (i + 1 >= argc) {
                std::printf("--project requires a path\n");
                return false;
            }
            projectPath = argv[++i];
            continue;
        }
        std::printf("Unknown argument: %s\n", argv[i]);
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    using namespace duct;

    printf("Duct Runtime %s\n", core::VersionString());

    const char* projectPath = nullptr;
    if (!ParseProjectPath(argc, argv, projectPath)) {
        return 1;
    }

    app::ApplicationDesc desc;
    desc.projectPath = projectPath;
    auto appResult = app::Application::Create(desc);
    if (appResult.IsErr()) {
        printf("FATAL: Failed to create application: %s\n",
               appResult.GetMessage().data());
        return 1;
    }

    auto app = std::move(appResult).Unwrap();

    auto runResult = app.Run();
    if (runResult.IsErr()) {
        printf("FATAL: Application run failed: %s\n",
               runResult.GetMessage().data());
        return 1;
    }

    return 0;
}
