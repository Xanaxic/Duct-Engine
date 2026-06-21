#include "editor_app.h"

#include "editor_render_path.h"
#include "engine/application/application.h"
#include "engine/application/engine_context.h"
#include "engine/application/render_path.h"
#include "engine/core/log/log.h"

#include <memory>
#include <string>
#include <utility>

namespace duct::editor {

namespace {
constexpr log::Category kLogCategory{"EditorApp"};
} // namespace

auto RunEditor(const EditorLaunchDesc& launchDesc) -> duct::Result<void> {
    app::ApplicationDesc desc;
    desc.projectPath = launchDesc.projectPath;
    desc.engineResourceRoot = launchDesc.engineResourceRoot;
    desc.renderPathRequiresEngineResources = true;
    desc.renderPathFactory =
        [](app::EngineContext& context, const std::string& shaderDir)
        -> Result<std::unique_ptr<app::IRenderPath>>
    {
        auto pathResult = EditorRenderPath::Create(context, shaderDir);
        if (pathResult.IsErr()) {
            return Result<std::unique_ptr<app::IRenderPath>>::Err(
                pathResult.GetError(), std::string(pathResult.GetMessage()));
        }
        return Result<std::unique_ptr<app::IRenderPath>>::Ok(
            std::move(pathResult).Unwrap());
    };

    DUCT_LOG_INFO(kLogCategory, "Creating editor application");

    auto appResult = app::Application::Create(desc);
    if (appResult.IsErr()) {
        return Result<void>::Err(appResult.GetError(),
                                 std::string(appResult.GetMessage()));
    }
    auto application = std::move(appResult).Unwrap();
    return application.Run();
}

} // namespace duct::editor
