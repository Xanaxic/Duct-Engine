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
class Frame;
}

namespace duct::editor_widgets {
struct WindowChromeButtonStripResult;
}

namespace duct::editor {
class ChromeController;
class ProductUiHost;
class SettingsSession;
class ProjectManagerLaunchRequestSink;
namespace project_manager {

enum class VisualTargetGeometryKind : std::uint8_t {
    WindowHitTest,
    DguiHitTarget,
    DguiVerticalScrollbarThumb,
};

struct VisualTargetSnapshot {
    VisualTarget target = VisualTarget::ChromeMinimize;
    VisualTargetGeometryKind kind = VisualTargetGeometryKind::WindowHitTest;
    // Coordinates are in the current window client space used by submitted mouse input.
    dgui::Rect clientRect{};
};

struct CreateDraftProjection {
    std::string sourceProjectName;
    std::string sourceParentLocation;
    std::string displayPath;
    DraftFieldState projectNameState = DraftFieldState::Missing;
    DraftFieldState parentLocationState = DraftFieldState::Missing;
    bool canCreate = false;

    [[nodiscard]] auto View() const noexcept -> CreateDraftView;
};

[[nodiscard]] auto BuildCreateDraftProjection(std::string_view projectName,
                                              std::string_view parentLocation,
                                              bool createCapability)
    -> Result<CreateDraftProjection>;

void ConfigureMaximizeButton(platform::WindowHitTestProvider& provider) noexcept;
[[nodiscard]] auto
ShouldExecuteMaximizeAction(const platform::WindowChromeCapabilities& capabilities) noexcept
    -> bool;
[[nodiscard]] auto CaptureChromeVisualTarget(
    VisualTarget target, const editor_widgets::WindowChromeButtonStripResult& strip,
    const platform::WindowHitTestProvider& provider) -> Result<VisualTargetSnapshot>;
void RemapSelection(SurfaceState& state, std::span<const ProjectView> projects,
                    std::string_view previousProjectId) noexcept;
void SyncOperationFeedback(SurfaceState& state, bool hasFeedback) noexcept;
[[nodiscard]] auto ApplyProjectManagerLocationSelection(SurfaceState& state,
                                                        const LocationSelected& selection)
    -> Result<void>;
[[nodiscard]] auto CommitProductActions(SurfaceState& state, ProductSession& session,
                                        ProjectManagerLaunchRequestSink& launchRequestSink,
                                        std::vector<ExternalIntent> actions,
                                        app::EngineContext& engine) -> Result<void>;

// App-private owner of the single Project Manager surface composition. Preview mode owns
// deterministic fixtures; formal mode owns the real ProjectIndex-backed product session.
class SurfaceRoute final {
  public:
    [[nodiscard]] static constexpr auto ChromeHeight() noexcept -> float { return kChromeHeight; }
    [[nodiscard]] static auto CreatePreview(PreviewScenario scenario,
                                            std::optional<StartupError> startupError,
                                            std::optional<VisualTarget> visualTarget = std::nullopt)
        -> Result<SurfaceRoute>;
    [[nodiscard]] static auto CreateFormal(
        std::filesystem::path indexPath, ProjectManagerLaunchRequestSink& launchRequestSink,
        std::optional<StartupError> startupError,
        std::optional<ProjectManagerWorkspaceLaunchRecovery> workspaceRecovery = std::nullopt)
        -> Result<SurfaceRoute>;

    [[nodiscard]] auto Draw(app::EngineContext& engine, dgui::Frame& frame,
                            ChromeController& chromeController, float chromeHeight,
                            bool executeWindowChromeCommands) -> Result<void>;
    [[nodiscard]] auto AdvancePendingOperations(app::EngineContext& engine) -> Result<void>;
    [[nodiscard]] auto HasPendingNativeDialog() const noexcept -> bool;
    void CancelActiveProjectScan() noexcept;
    [[nodiscard]] auto BeginActionFrame() -> Result<void>;
    [[nodiscard]] auto AbortActionFrame() -> Result<void>;
    [[nodiscard]] auto FinalizeActionFrame() -> Result<void>;
    [[nodiscard]] auto CommitFinalizedFrameActions(app::EngineContext& engine,
                                                   SettingsSession& settings) -> Result<void>;
    void SetUserScaleProjection(ui_runtime::UserScale scale) noexcept {
        state_.settingsDisplayScale = scale;
    }
    [[nodiscard]] auto RequestedVisualTarget() const noexcept -> std::optional<VisualTarget>;
    [[nodiscard]] auto CurrentVisualTargetSnapshot() const noexcept
        -> const std::optional<VisualTargetSnapshot>& {
        return currentVisualTargetSnapshot_;
    }

  private:
    struct PreviewMode {
        PreviewScenario scenario = PreviewScenario::Projects;
        std::optional<VisualTarget> visualTarget;
        MockIntentHandler intentHandler{};
    };

    struct FormalMode {
        ProductSession session;
        std::reference_wrapper<ProjectManagerLaunchRequestSink> launchRequestSink;
    };

    SurfaceState state_{};
    FinalizedActionQueue actionQueue_{};
    std::variant<PreviewMode, FormalMode> mode_{PreviewMode{}};
    std::optional<StartupError> startupError_;
    std::optional<VisualTargetSnapshot> currentVisualTargetSnapshot_;
};

} // namespace project_manager
} // namespace duct::editor
