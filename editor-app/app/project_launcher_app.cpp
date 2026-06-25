#include "project_launcher_app.h"

#include "project_launcher_render_path.h"

#include "engine/application/application.h"
#include "engine/application/engine_context.h"
#include "engine/application/render_path.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#ifndef DUCT_PROJECT_LAUNCHER_CONFIG_PATH
#define DUCT_PROJECT_LAUNCHER_CONFIG_PATH "config/editor_project_launcher.toml"
#endif

namespace duct::editor {

namespace {
constexpr log::Category kLogCategory{"ProjectLauncher"};
} // namespace

auto ResolveProjectLauncherConfigPath(const ProjectLauncherLaunchDesc& launchDesc)
    -> duct::Result<std::string> {
    const char* configPath = launchDesc.launcherConfigPath != nullptr
                                 ? launchDesc.launcherConfigPath
                                 : DUCT_PROJECT_LAUNCHER_CONFIG_PATH;
    if (configPath == nullptr || std::string_view{configPath}.empty()) {
        return Result<std::string>::Err(ErrorCode::InvalidPath,
                                        "Project Launcher config path must not be empty");
    }

    std::error_code ec;
    const auto absolutePath = std::filesystem::absolute(configPath, ec);
    if (ec) {
        return Result<std::string>::Err(ErrorCode::InvalidPath,
                                        "Failed to resolve Project Launcher config path '" +
                                            std::string(configPath) + "': " + ec.message());
    }

    const auto status = std::filesystem::status(absolutePath, ec);
    if (ec) {
        return Result<std::string>::Err(ErrorCode::InvalidPath,
                                        "Failed to query Project Launcher config path '" +
                                            absolutePath.string() + "': " + ec.message());
    }
    if (!std::filesystem::is_regular_file(status)) {
        return Result<std::string>::Err(ErrorCode::InvalidPath,
                                        "Project Launcher config is not a file: " +
                                            absolutePath.string());
    }

    return Result<std::string>::Ok(absolutePath.string());
}

auto RunProjectLauncher(const ProjectLauncherLaunchDesc& launchDesc) -> duct::Result<void> {
    std::string startupError;
    if (launchDesc.startupError != nullptr) {
        startupError = launchDesc.startupError;
    }
    if (!startupError.empty()) {
        DUCT_LOG_WARN(kLogCategory, "Project Launcher startup error: %s", startupError.c_str());
    }

    auto configPathResult = ResolveProjectLauncherConfigPath(launchDesc);
    if (configPathResult.IsErr()) {
        return Result<void>::Err(configPathResult.GetError(),
                                 std::string(configPathResult.GetMessage()));
    }
    const std::string configPath = std::move(configPathResult).Unwrap();

    app::ApplicationDesc desc;
    desc.configPath = configPath.c_str();
    desc.engineResourceRoot = launchDesc.engineResourceRoot;
    desc.renderPathRequiresEngineResources = false;
    desc.renderPathFactory =
        [startupError = std::move(startupError)](
            app::EngineContext& context,
            const std::string& shaderDir) -> Result<std::unique_ptr<app::IRenderPath>> {
        auto pathResult = ProjectLauncherRenderPath::Create(
            context, shaderDir, ProjectLauncherRenderPathDesc{.startupError = startupError});
        if (pathResult.IsErr()) {
            return Result<std::unique_ptr<app::IRenderPath>>::Err(
                pathResult.GetError(), std::string(pathResult.GetMessage()));
        }

        std::unique_ptr<app::IRenderPath> path = std::move(pathResult).Unwrap();
        return Result<std::unique_ptr<app::IRenderPath>>::Ok(std::move(path));
    };

    DUCT_LOG_INFO(kLogCategory, "Creating Project Launcher application");

    auto appResult = app::Application::Create(desc);
    if (appResult.IsErr()) {
        return Result<void>::Err(appResult.GetError(), std::string(appResult.GetMessage()));
    }

    auto application = std::move(appResult).Unwrap();
    return application.Run();
}

} // namespace duct::editor
