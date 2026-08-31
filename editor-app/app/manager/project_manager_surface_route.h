#pragma once

#include "editor-app/app/manager/project_manager/mock/project_manager_mock_intent_handler.h"
#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"
#include "editor-app/app/manager/project_manager/product/project_manager_product_session.h"
#include "editor-app/app/manager/project_manager/project_manager_finalized_action_queue.h"
#include "editor-app/app/manager/project_manager_startup_error.h"

#include "engine/core/error/result.h"
#include "engine/platform/window_chrome.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/editor_surfaces/project_manager_surface_layout.h"
#include "engine/ui/editor_surfaces/project_manager_surface_runtime.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::app {
struct EngineContext;
}

namespace duct::dgui {
class DguiFrame;
}

namespace duct::editor_widgets {
struct DuctWindowChromeButtonStripResult;
}

namespace duct::editor {

class EditorChromeController;
class EditorProductUiHost;
class EditorSettingsSession;
class ProjectManagerLaunchRequestSink;

enum class ProjectManagerVisualTargetGeometryKind : std::uint8_t {
    WindowHitTest,
    DguiHitTarget,
    DguiVerticalScrollbarThumb,
};

struct ProjectManagerVisualTargetSnapshot {
    ProjectManagerVisualTarget target = ProjectManagerVisualTarget::ChromeMinimize;
    ProjectManagerVisualTargetGeometryKind kind =
        ProjectManagerVisualTargetGeometryKind::WindowHitTest;
    // Coordinates are in the current window client space used by submitted mouse input.
    dgui::DguiRect clientRect{};
};

namespace detail {

struct ProjectManagerCreateDraftProjection {
    std::string sourceProjectName;
    std::string sourceParentLocation;
    std::string displayPath;
    ProjectManagerDraftFieldState projectNameState = ProjectManagerDraftFieldState::Missing;
    ProjectManagerDraftFieldState parentLocationState = ProjectManagerDraftFieldState::Missing;
    bool canCreate = false;

    [[nodiscard]] auto View() const noexcept -> ProjectManagerCreateDraftView;
};

[[nodiscard]] auto BuildProjectManagerCreateDraftProjection(std::string_view projectName,
                                                            std::string_view parentLocation,
                                                            bool createCapability)
    -> Result<ProjectManagerCreateDraftProjection>;

void ConfigureProjectManagerMaximizeButtonPresentation(
    platform::WindowHitTestProvider& provider) noexcept;
[[nodiscard]] auto ShouldExecuteProjectManagerMaximizeAction(
    const platform::WindowChromeCapabilities& capabilities) noexcept -> bool;
[[nodiscard]] auto CaptureProjectManagerChromeVisualTarget(
    ProjectManagerVisualTarget target,
    const editor_widgets::DuctWindowChromeButtonStripResult& strip,
    const platform::WindowHitTestProvider& provider) -> Result<ProjectManagerVisualTargetSnapshot>;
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
    ProjectManagerLaunchRequestSink& launchRequestSink,
    std::vector<ProjectManagerExternalIntent> actions, app::EngineContext& engine) -> Result<void>;

} // namespace detail

// App-private owner of the single Project Manager surface composition. Preview mode owns
// deterministic fixtures; formal mode owns the real ProjectIndex-backed product session.
class ProjectManagerSurfaceRoute final {
  public:
    [[nodiscard]] static constexpr auto ChromeHeight() noexcept -> float {
        return kProjectManagerChromeHeight;
    }
    [[nodiscard]] static auto
    CreatePreview(ProjectManagerPreviewScenario scenario,
                  std::optional<ProjectManagerStartupError> startupError,
                  std::optional<ProjectManagerVisualTarget> visualTarget = std::nullopt)
        -> Result<ProjectManagerSurfaceRoute>;
    [[nodiscard]] static auto CreateFormal(
        std::filesystem::path indexPath, ProjectManagerLaunchRequestSink& launchRequestSink,
        std::optional<ProjectManagerStartupError> startupError,
        std::optional<ProjectManagerWorkspaceLaunchRecovery> workspaceRecovery = std::nullopt)
        -> Result<ProjectManagerSurfaceRoute>;

    [[nodiscard]] auto Draw(app::EngineContext& engine, dgui::DguiFrame& frame,
                            EditorChromeController& chromeController, float chromeHeight,
                            bool executeWindowChromeCommands) -> Result<void>;
    [[nodiscard]] auto AdvancePendingOperations(app::EngineContext& engine) -> Result<void>;
    [[nodiscard]] auto HasPendingNativeDialog() const noexcept -> bool;
    void CancelActiveProjectScan() noexcept;
    [[nodiscard]] auto BeginActionFrame() -> Result<void>;
    [[nodiscard]] auto AbortActionFrame() -> Result<void>;
    [[nodiscard]] auto FinalizeActionFrame() -> Result<void>;
    [[nodiscard]] auto CommitFinalizedFrameActions(app::EngineContext& engine,
                                                   EditorSettingsSession& settings) -> Result<void>;
    void SetUiScaleProjection(ui_runtime::UiUserScale scale) noexcept {
        state_.settingsDisplayScale = scale;
    }
    [[nodiscard]] auto RequestedVisualTarget() const noexcept
        -> std::optional<ProjectManagerVisualTarget>;
    [[nodiscard]] auto CurrentVisualTargetSnapshot() const noexcept
        -> const std::optional<ProjectManagerVisualTargetSnapshot>& {
        return currentVisualTargetSnapshot_;
    }

  private:
    struct PreviewMode {
        ProjectManagerPreviewScenario scenario = ProjectManagerPreviewScenario::Projects;
        std::optional<ProjectManagerVisualTarget> visualTarget;
        ProjectManagerMockIntentHandler intentHandler{};
    };

    struct FormalMode {
        ProjectManagerProductSession session;
        std::reference_wrapper<ProjectManagerLaunchRequestSink> launchRequestSink;
    };

    ProjectManagerSurfaceState state_{};
    ProjectManagerFinalizedActionQueue actionQueue_{};
    std::variant<PreviewMode, FormalMode> mode_{PreviewMode{}};
    std::optional<ProjectManagerStartupError> startupError_;
    std::optional<ProjectManagerVisualTargetSnapshot> currentVisualTargetSnapshot_;
};

} // namespace duct::editor
