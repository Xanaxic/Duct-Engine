#include "runtime_project_scene.h"

#include "engine/application/application.h"
#include "engine/core/core.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"

#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <optional>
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

struct RuntimeLaunchArgs {
    std::optional<std::filesystem::path> projectPath;
    std::optional<std::filesystem::path> engineResourceRoot;
};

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

auto ParseLaunchArgs(int argc, NativeArgChar** argv, RuntimeLaunchArgs& outArgs) -> bool {
    for (int i = 1; i < argc; ++i) {
        const std::basic_string_view<NativeArgChar> arg{argv[i]};
        if (arg == DUCT_NATIVE_ARG("--project")) {
            if (i + 1 >= argc) {
                std::printf("--project requires a path\n");
                return false;
            }
            auto projectPath = ParsePathArgument(argv[++i]);
            if (projectPath.IsErr()) {
                std::printf("%s\n", projectPath.GetError().Message().data());
                return false;
            }
            outArgs.projectPath = std::move(projectPath).Unwrap();
            continue;
        }
        if (arg == DUCT_NATIVE_ARG("--engine-resource-root")) {
            if (i + 1 >= argc) {
                std::printf("--engine-resource-root requires a path\n");
                return false;
            }
            auto resourceRoot = ParsePathArgument(argv[++i]);
            if (resourceRoot.IsErr()) {
                std::printf("%s\n", resourceRoot.GetError().Message().data());
                return false;
            }
            outArgs.engineResourceRoot = std::move(resourceRoot).Unwrap();
            continue;
        }
#if defined(DUCT_PLATFORM_WINDOWS)
        std::wprintf(L"Unknown argument: %ls\n", argv[i]);
#else
        std::printf("Unknown argument: %s\n", argv[i]);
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
    using namespace duct;

    std::printf("Duct Runtime %s\n", core::VersionString());

    RuntimeLaunchArgs launchArgs;
    if (!ParseLaunchArgs(argc, argv, launchArgs)) {
        return 1;
    }

    app::ApplicationDesc desc;
    desc.pipelineDiskCache = {.mode = app::PipelineDiskCacheMode::UserLocal,
                              .product = app::PipelineDiskCacheProduct::Runtime};
    desc.simulateMainWorld = true;
    desc.projectPath = std::move(launchArgs.projectPath);
    desc.engineResourceRoot = std::move(launchArgs.engineResourceRoot);
    if (desc.projectPath)
        desc.prepareMainScene = runtime::PrepareProjectScene;
    auto appResult = app::Application::Create(desc);
    if (appResult.IsErr()) {
        std::fprintf(stderr, "FATAL: Failed to create application: %s\n",
                     FormatError(appResult.GetError()).c_str());
        return 1;
    }

    auto app = std::move(appResult).Unwrap();

    auto runResult = app.Run();
    if (runResult.IsErr()) {
        std::printf("FATAL: Application run failed: %s\n", runResult.GetError().Message().data());
        return 1;
    }

    return 0;
}
