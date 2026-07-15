#pragma once

#include "editor-app/app/manager/project_manager/mock/project_manager_mock_intent_handler.h"
#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"
#include "editor-app/app/manager/project_manager/product/project_manager_product_session.h"
#include "editor-app/app/manager/project_manager_startup_error.h"

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_surface_layout.h"
#include "engine/ui/editor_surfaces/project_manager_surface_runtime.h"

#include <filesystem>
#include <optional>
#include <variant>

namespace duct::app {
struct EngineContext;
}

namespace duct::dgui {
class DguiFrame;
}

namespace duct::platform {
struct WindowHitTestProvider;
}

namespace duct::editor {

class EditorChromeController;
class EditorProductUiHost;

namespace detail {

void MakeProjectManagerMaximizeClientOwned(platform::WindowHitTestProvider& provider) noexcept;

} // namespace detail

// App-private owner of the single Project Manager surface composition. Preview mode owns
// deterministic fixtures; formal mode owns the real ProjectIndex-backed product session.
class ProjectManagerSurfaceRoute final {
  public:
    [[nodiscard]] static constexpr auto ChromeHeight() noexcept -> float {
        return kProjectManagerChromeHeight;
    }
    [[nodiscard]] static auto CreatePreview(ProjectManagerPreviewScenario scenario,
                                            std::optional<ProjectManagerStartupError> startupError)
        -> Result<ProjectManagerSurfaceRoute>;
    [[nodiscard]] static auto CreateFormal(std::filesystem::path indexPath,
                                           std::optional<ProjectManagerStartupError> startupError)
        -> Result<ProjectManagerSurfaceRoute>;

    [[nodiscard]] auto Draw(app::EngineContext& engine, dgui::DguiFrame& frame,
                            EditorChromeController& chromeController, float chromeHeight)
        -> Result<void>;

  private:
    struct PreviewMode {
        ProjectManagerPreviewScenario scenario = ProjectManagerPreviewScenario::Projects;
        ProjectManagerMockIntentHandler intentHandler{};
    };

    ProjectManagerSurfaceState state_{};
    std::variant<PreviewMode, ProjectManagerProductSession> mode_{};
    std::optional<ProjectManagerStartupError> startupError_;
};

} // namespace duct::editor
