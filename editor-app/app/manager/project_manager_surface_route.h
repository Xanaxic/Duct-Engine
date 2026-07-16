#pragma once

#include "editor-app/app/manager/project_manager/mock/project_manager_mock_intent_handler.h"
#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"
#include "editor-app/app/manager/project_manager/product/project_manager_product_session.h"
#include "editor-app/app/manager/project_manager/project_manager_finalized_action_queue.h"
#include "editor-app/app/manager/project_manager_startup_error.h"

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_surface_layout.h"
#include "engine/ui/editor_surfaces/project_manager_surface_runtime.h"

#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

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
class ProjectManagerLaunchRequestSink;

namespace detail {

void ConfigureProjectManagerMaximizeButtonPresentation(
    platform::WindowHitTestProvider& provider) noexcept;
void RemapProjectManagerSelection(ProjectManagerSurfaceState& state,
                                  std::span<const ProjectManagerProjectView> projects,
                                  std::string_view previousProjectId) noexcept;
void SyncProjectManagerOperationFeedbackPresentation(ProjectManagerSurfaceState& state,
                                                     bool hasFeedback) noexcept;
[[nodiscard]] auto
ApplyProjectManagerLocationSelection(ProjectManagerSurfaceState& state,
                                     const ProjectManagerLocationSelected& selection)
    -> Result<void>;
[[nodiscard]] auto CommitProjectManagerProductActions(
    ProjectManagerSurfaceState& state, ProjectManagerProductSession& session,
    std::vector<ProjectManagerExternalIntent> actions, app::EngineContext& engine) -> Result<void>;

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
    [[nodiscard]] static auto CreateFormal(
        std::filesystem::path indexPath, ProjectManagerLaunchRequestSink& launchRequestSink,
        std::optional<ProjectManagerStartupError> startupError,
        std::optional<ProjectManagerWorkspaceLaunchRecovery> workspaceRecovery = std::nullopt)
        -> Result<ProjectManagerSurfaceRoute>;

    [[nodiscard]] auto Draw(app::EngineContext& engine, dgui::DguiFrame& frame,
                            EditorChromeController& chromeController, float chromeHeight,
                            bool executeWindowChromeCommands) -> Result<void>;
    [[nodiscard]] auto AdvancePendingNativeDialog() -> Result<void>;
    [[nodiscard]] auto HasPendingNativeDialog() const noexcept -> bool;
    [[nodiscard]] auto BeginActionFrame() -> Result<void>;
    [[nodiscard]] auto AbortActionFrame() -> Result<void>;
    [[nodiscard]] auto FinalizeActionFrame() -> Result<void>;
    [[nodiscard]] auto CommitFinalizedFrameActions(app::EngineContext& engine) -> Result<void>;

  private:
    struct PreviewMode {
        ProjectManagerPreviewScenario scenario = ProjectManagerPreviewScenario::Projects;
        ProjectManagerMockIntentHandler intentHandler{};
    };

    ProjectManagerSurfaceState state_{};
    ProjectManagerFinalizedActionQueue actionQueue_{};
    std::variant<PreviewMode, ProjectManagerProductSession> mode_{};
    std::optional<ProjectManagerStartupError> startupError_;
};

} // namespace duct::editor
