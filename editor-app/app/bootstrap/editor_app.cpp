#include "editor_app.h"

#include "editor-app/app/manager/project_manager_render_path.h"
#include "editor-app/app/render/editor_render_path.h"
#include "engine/application/application.h"
#include "engine/application/engine_context.h"
#include "engine/application/render_path.h"
#include "engine/core/log/log.h"
#include "engine/platform/window_chrome.h"

#include <memory>
#include <string>
#include <utility>

namespace duct::editor {

namespace {
constexpr log::Category kLogCategory{"EditorApp"};

[[nodiscard]] auto DefaultEditorWindowChromeMode() noexcept -> platform::WindowChromeMode {
#if defined(DUCT_PLATFORM_WINDOWS)
    return platform::WindowChromeMode::CustomEditorChrome;
#else
    return platform::WindowChromeMode::NativeDecorated;
#endif
}
} // namespace

auto RunEditor(const EditorLaunchDesc& launchDesc) -> duct::Result<void> {
    app::ApplicationDesc desc;
    desc.projectPath = launchDesc.projectPath;
    desc.engineResourceRoot = launchDesc.engineResourceRoot;
    desc.renderPathRequiresEngineResources = true;
    desc.windowChromeMode = DefaultEditorWindowChromeMode();
    desc.windowSizeConstraints = platform::WindowSizeConstraints{
        .minimumWidth = 960,
        .minimumHeight = 640,
        .workAreaPolicy = platform::WindowWorkAreaPolicy::KeepAccessible,
        .accessibleTitleBarHeight = 64,
        .accessibleHorizontalSpan = 64,
    };
    desc.renderPathFactory =
        [](app::EngineContext& context,
           const std::string& shaderDir) -> Result<std::unique_ptr<app::IRenderPath>> {
        auto pathResult = EditorRenderPath::Create(context, shaderDir);
        if (pathResult.IsErr()) {
            return Result<std::unique_ptr<app::IRenderPath>>::Err(
                pathResult.GetError(), std::string(pathResult.GetMessage()));
        }
        return Result<std::unique_ptr<app::IRenderPath>>::Ok(std::move(pathResult).Unwrap());
    };

    DUCT_LOG_INFO(kLogCategory, "Creating editor application");

    auto appResult = app::Application::Create(desc);
    if (appResult.IsErr()) {
        return Result<void>::Err(appResult.GetError(), std::string(appResult.GetMessage()));
    }
    auto application = std::move(appResult).Unwrap();
    return application.Run();
}

auto RunProjectManager(const EditorProjectManagerLaunchDesc& launchDesc)
    -> duct::Result<EditorProjectManagerLaunchResult> {
    ProjectManagerResult managerResult;

    app::ApplicationDesc desc;
    desc.configPath = "config/project_manager.toml";
    desc.projectPath = nullptr;
    desc.engineResourceRoot = launchDesc.engineResourceRoot;
    desc.renderPathRequiresEngineResources = true;
    desc.windowChromeMode = DefaultEditorWindowChromeMode();
    desc.windowSizeConstraints = platform::WindowSizeConstraints{
        .minimumWidth = 760,
        .minimumHeight = 624,
        .workAreaPolicy = platform::WindowWorkAreaPolicy::KeepAccessible,
        .accessibleTitleBarHeight = 64,
        .accessibleHorizontalSpan = 64,
    };
    desc.renderPathFactory =
        [launchDesc, &managerResult](
            app::EngineContext& context,
            const std::string& shaderDir) -> Result<std::unique_ptr<app::IRenderPath>> {
        ProjectManagerRenderPathDesc pathDesc{
            .manager =
                ProjectManagerDesc{
                    .indexPath = launchDesc.indexPath,
                    .initialError = launchDesc.initialError,
                },
            .result = &managerResult,
            .visualPreview = launchDesc.visualPreview,
            .visualPreviewScenario = launchDesc.visualPreviewScenario,
        };
        auto pathResult = ProjectManagerRenderPath::Create(context, shaderDir, std::move(pathDesc));
        if (pathResult.IsErr()) {
            return Result<std::unique_ptr<app::IRenderPath>>::Err(
                pathResult.GetError(), std::string(pathResult.GetMessage()));
        }
        return Result<std::unique_ptr<app::IRenderPath>>::Ok(std::move(pathResult).Unwrap());
    };

    DUCT_LOG_INFO(kLogCategory, "Creating project manager application");

    auto appResult = app::Application::Create(desc);
    if (appResult.IsErr()) {
        return Result<EditorProjectManagerLaunchResult>::Err(appResult.GetError(),
                                                             std::string(appResult.GetMessage()));
    }
    auto application = std::move(appResult).Unwrap();
    auto run = application.Run();
    if (run.IsErr()) {
        return Result<EditorProjectManagerLaunchResult>::Err(run.GetError(),
                                                             std::string(run.GetMessage()));
    }

    EditorProjectManagerLaunchResult result;
    if (managerResult.selectedProject.has_value()) {
        result.selectedProjectPath = managerResult.selectedProject->projectPath;
    }
    return Result<EditorProjectManagerLaunchResult>::Ok(std::move(result));
}

} // namespace duct::editor
