#pragma once

#include "editor-app/app/bootstrap/editor_app.h"
#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"
#include "editor-app/app/manager/project_manager_startup_error.h"
#include "editor-app/app/startup/editor_startup_session.h"

#include "engine/core/error/result.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace duct::editor {

enum class EditorBootstrapMode : std::uint8_t {
    ProjectManager,
    Workspace,
};

enum class EditorBuildKind : std::uint8_t {
    Debug,
    Development,
    Release,
};

[[nodiscard]] constexpr auto DefaultEditorBuildKind() noexcept -> EditorBuildKind {
#if defined(DUCT_RELEASE)
    return EditorBuildKind::Release;
#elif defined(DUCT_DEVELOPMENT)
    return EditorBuildKind::Development;
#else
    return EditorBuildKind::Debug;
#endif
}

struct EditorBootstrapDesc {
    std::optional<std::filesystem::path> projectPath;
    std::optional<std::filesystem::path> engineResourceRoot;
    // Dev-only deterministic Project Manager scenario. The formal entry uses the same renderer.
    bool pmVisualPreview = false;
    // App-private synchronization for the visual capture harness.
    bool pmVisualPreviewCaptureSync = false;
    ProjectManagerPreviewScenario pmVisualPreviewScenario = ProjectManagerPreviewScenario::Projects;
    std::optional<ProjectManagerVisualTarget> pmVisualPreviewTarget;
    // Dev-only fixture injected into the formal Editor surface. Product Console readiness remains
    // unavailable because no command service is installed by this option.
    bool consoleVisualReview = false;
    // Dev-only hierarchy fixture for manual visual review. It is app-private and never enters the
    // normal SceneWorld, project, or persistence path.
    bool sceneVisualReview = false;
    // Dev-only Asset Browser fixture for manual visual review. It is app-private and never enters
    // the normal project-content scan or dispatcher path.
    bool assetBrowserVisualReview = false;
    EditorBuildKind buildKind = DefaultEditorBuildKind();
};

// Internal owned handoff. Project IO happens only when the coordinator enters Workspace.
struct EditorWorkspaceLaunchCandidate {
    std::filesystem::path projectPath;
    std::optional<core::ProjectId> expectedProjectId;
    std::optional<ProjectManagerWorkspaceLaunchOrigin> projectManagerOrigin;
    EditorStartupLaunchSource startupLaunchSource = EditorStartupLaunchSource::CommandLine;
};

struct EditorBootstrapPlan {
    EditorBootstrapMode mode = EditorBootstrapMode::ProjectManager;
    std::optional<EditorWorkspaceLaunchCandidate> workspaceCandidate;
    std::optional<ProjectManagerStartupError> managerStartupError;
    std::optional<ProjectManagerWorkspaceLaunchRecovery> managerWorkspaceRecovery;
};

[[nodiscard]] auto ResolveEditorBootstrap(const EditorBootstrapDesc& desc)
    -> Result<EditorBootstrapPlan>;

namespace detail {

struct EditorBootstrapOperations {
    std::function<Result<ProjectManagerRunResult>(const EditorProjectManagerLaunchDesc&)>
        runProjectManager;
    std::function<Result<EditorWorkspaceRunOutcome>(const EditorLaunchDesc&)> runEditor;
    std::function<Result<EditorStartupSession>(std::vector<app::StartupGateSpec>,
                                               EditorStartupLaunchSource)>
        createStartupSession;
};

[[nodiscard]] auto RunEditorBootstrapCoordinator(const EditorBootstrapDesc& desc,
                                                 const EditorBootstrapOperations& operations)
    -> Result<void>;

} // namespace detail

[[nodiscard]] auto RunEditorBootstrap(const EditorBootstrapDesc& desc) -> Result<void>;

} // namespace duct::editor
