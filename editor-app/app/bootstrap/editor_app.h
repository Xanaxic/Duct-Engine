#pragma once

#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"
#include "editor-app/app/manager/project_manager_startup_error.h"
#include "editor-app/app/preview/editor_ui_preview_scenarios.h"

// duct_editor_app — editor application entry point.
//
// Application-layer boundary for the editor.  This library wraps
// duct_application by injecting EditorRenderPath as the RenderPathFactory and
// wiring duct_editor_panels into the application lifecycle.
//
// It is the ONLY place in the editor that is allowed to include
// engine/application headers.  Panels and widgets MUST NOT depend on
// this library.
//
// Layer: L12 (depends on duct_application, duct_editor_panels)
// Namespace: duct::editor
//
// Forbidden includes in this file and its TUs:
//   engine/application/internal/application_internal.h

#include "engine/application/startup_transaction.h"
#include "engine/core/error/result.h"
#include "engine/core/identity/project_id.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <variant>

namespace duct::editor {

struct ProjectManagerUserExit {
    constexpr auto operator==(const ProjectManagerUserExit&) const noexcept -> bool = default;
};

struct ProjectManagerOpenWorkspace {
    std::filesystem::path projectPath;

    auto operator==(const ProjectManagerOpenWorkspace&) const -> bool = default;
};

enum class ProjectManagerWorkspaceLaunchOrigin : std::uint8_t {
    RecentProjectOpen,
    ProjectCreation,
};

struct ProjectManagerWorkspaceLaunchRequest {
    core::ProjectId projectId = core::ProjectId::Null();
    std::filesystem::path canonicalProjectPath;
    ProjectManagerWorkspaceLaunchOrigin origin =
        ProjectManagerWorkspaceLaunchOrigin::RecentProjectOpen;
};

struct ProjectManagerWorkspaceLaunchRecovery {
    core::ProjectId projectId = core::ProjectId::Null();
    ProjectManagerWorkspaceLaunchOrigin origin =
        ProjectManagerWorkspaceLaunchOrigin::RecentProjectOpen;
    Error failure;
};

[[nodiscard]] auto
ValidateProjectManagerWorkspaceLaunchRequest(const ProjectManagerWorkspaceLaunchRequest& request)
    -> Result<void>;
[[nodiscard]] auto
ValidateProjectManagerWorkspaceLaunchRecovery(const ProjectManagerWorkspaceLaunchRecovery& recovery)
    -> Result<void>;

using ProjectManagerRunResult =
    std::variant<ProjectManagerUserExit, ProjectManagerWorkspaceLaunchRequest,
                 ProjectManagerOpenWorkspace>;

class ProjectManagerLaunchRequestSink final {
  public:
    [[nodiscard]] auto ValidateWorkspaceRequestAvailability() const -> Result<void>;
    [[nodiscard]] auto RequestWorkspace(ProjectManagerWorkspaceLaunchRequest request)
        -> Result<void>;
    [[nodiscard]] auto RequestWorkspace(std::filesystem::path projectPath) -> Result<void>;
    [[nodiscard]] auto TakeRunResult() -> ProjectManagerRunResult;

  private:
    using PendingRequest =
        std::variant<ProjectManagerWorkspaceLaunchRequest, ProjectManagerOpenWorkspace>;
    std::optional<PendingRequest> requestedWorkspace_;
};

/// Resolve the editor product's engine-owned resource root before launching either product
/// surface. An explicit root takes precedence; otherwise the product config is authoritative.
[[nodiscard]] auto
ResolveEditorProductResourceRoot(std::optional<std::filesystem::path> explicitRoot = std::nullopt,
                                 std::filesystem::path productConfigPath = std::filesystem::path{
                                     "config/engine.toml"}) -> Result<std::filesystem::path>;

struct EditorLaunchDesc {
    std::optional<std::filesystem::path> projectPath;
    core::ProjectId expectedProjectId = core::ProjectId::Null();
    std::optional<std::filesystem::path> engineResourceRoot;
    // Created and terminalized by the bootstrap coordinator. RunEditor/Application borrow shared
    // ownership only until Ready/Failed/Aborted and never expose it to EngineContext or Workbench.
    std::shared_ptr<app::StartupTransaction> startupTransaction;
};

struct EditorWorkspaceUserExit {
    constexpr auto operator==(const EditorWorkspaceUserExit&) const noexcept -> bool = default;
};

struct EditorWorkspaceStartupFailed {
    app::StartupGateId gateId;
    Error failure;
};

using EditorWorkspaceRunOutcome =
    std::variant<EditorWorkspaceUserExit, EditorWorkspaceStartupFailed>;

struct EditorProjectManagerLaunchDesc {
    std::optional<ProjectManagerStartupError> startupError;
    std::optional<ProjectManagerWorkspaceLaunchRecovery> workspaceRecovery;
    std::optional<std::filesystem::path> engineResourceRoot;
    // Selects dev-only deterministic fixtures, not a separate renderer.
    bool visualPreview = false;
    bool visualPreviewCaptureSync = false;
    ProjectManagerPreviewScenario visualPreviewScenario = ProjectManagerPreviewScenario::Projects;
    std::optional<ProjectManagerVisualTarget> visualPreviewTarget;
};

struct EditorUiPreviewLaunchDesc {
    std::optional<std::filesystem::path> engineResourceRoot;
    EditorUiPreviewScenario scenario = EditorUiPreviewScenario::SceneDefault;
    std::optional<std::filesystem::path> visualCaptureOutput;
    std::optional<std::filesystem::path> visualCaptureArmFile;
};

/// Build and run the editor application: injects EditorRenderPath via
/// ApplicationDesc::renderPathFactory and runs the app loop.
/// Startup-aware wiring may return a recoverable pre-ready failure as a typed outcome; errors
/// outside that interval remain Result::Err.
[[nodiscard]] auto RunEditor(const EditorLaunchDesc& launchDesc)
    -> duct::Result<EditorWorkspaceRunOutcome>;

[[nodiscard]] auto RunProjectManager(const EditorProjectManagerLaunchDesc& launchDesc)
    -> duct::Result<ProjectManagerRunResult>;

/// Run the dev-only app-local Editor UI visual experiment.
[[nodiscard]] auto RunEditorUiPreview(const EditorUiPreviewLaunchDesc& launchDesc)
    -> duct::Result<void>;

} // namespace duct::editor
