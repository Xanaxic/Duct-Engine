#include "engine/application/application.h"
#include "engine/core/core.h"
#include "engine/core/log/log.h"

#include <cstdio>
#include <string_view>

namespace {

struct RuntimeLaunchArgs {
    const char* projectPath = nullptr;
    const char* engineResourceRoot = nullptr;
};

auto ParseLaunchArgs(int argc, char** argv, RuntimeLaunchArgs& outArgs) -> bool {
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--project") {
            if (i + 1 >= argc) {
                std::printf("--project requires a path\n");
                return false;
            }
            outArgs.projectPath = argv[++i];
            continue;
        }
        if (arg == "--engine-resource-root") {
            if (i + 1 >= argc) {
                std::printf("--engine-resource-root requires a path\n");
                return false;
            }
            outArgs.engineResourceRoot = argv[++i];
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

    RuntimeLaunchArgs launchArgs;
    if (!ParseLaunchArgs(argc, argv, launchArgs)) {
        return 1;
    }

    app::ApplicationDesc desc;
    desc.projectPath = launchArgs.projectPath;
    desc.engineResourceRoot = launchArgs.engineResourceRoot;
    auto appResult = app::Application::Create(desc);
    if (appResult.IsErr()) {
        printf("FATAL: Failed to create application: %s\n",
               appResult.GetError().Message().data());
        return 1;
    }

    auto app = std::move(appResult).Unwrap();

    auto runResult = app.Run();
    if (runResult.IsErr()) {
        printf("FATAL: Application run failed: %s\n",
               runResult.GetError().Message().data());
        return 1;
    }

    return 0;
}
