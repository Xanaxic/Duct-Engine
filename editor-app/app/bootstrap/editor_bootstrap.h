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

enum class BootstrapMode : std::uint8_t {
    ProjectManager,
    Workspace,
};

enum class BuildKind : std::uint8_t {
    Debug,
    Development,
    Release,
};

[[nodiscard]] constexpr auto DefaultBuildKind() noexcept -> BuildKind {
#if defined(DUCT_RELEASE)
    return BuildKind::Release;
#elif defined(DUCT_DEVELOPMENT)
    return BuildKind::Development;
#else
    return BuildKind::Debug;
#endif
}

struct BootstrapDesc {
    std::optional<std::filesystem::path> projectPath;
    std::optional<std::filesystem::path> engineResourceRoot;
    // Dev-only deterministic Project Manager scenario. The formal entry uses the same renderer.
    bool pmVisualPreview = false;
    // App-private synchronization for the visual capture harness.
    bool pmVisualPreviewCaptureSync = false;
    project_manager::PreviewScenario pmVisualPreviewScenario =
        project_manager::PreviewScenario::Projects;
    std::optional<project_manager::VisualTarget> pmVisualPreviewTarget;
    // Dev-only fixture injected into the formal Editor surface. Product Console readiness remains
    // unavailable because no command service is installed by this option.
    bool consoleVisualReview = false;
    // Dev-only hierarchy fixture for manual visual review. It is app-private and never enters the
    // normal SceneWorld, project, or persistence path.
    bool sceneVisualReview = false;
    // Dev-only Asset Browser fixture for manual visual review. It is app-private and never enters
    // the normal project-content scan or dispatcher path.
    bool assetBrowserVisualReview = false;
    BuildKind buildKind = DefaultBuildKind();
};

// Internal owned handoff. Project IO happens only when the coordinator enters Workspace.
struct WorkspaceLaunchCandidate {
    std::filesystem::path projectPath;
    std::optional<core::ProjectId> expectedProjectId;
    std::optional<ProjectManagerWorkspaceLaunchOrigin> projectManagerOrigin;
    StartupLaunchSource startupLaunchSource = StartupLaunchSource::CommandLine;
};

struct BootstrapPlan {
    BootstrapMode mode = BootstrapMode::ProjectManager;
    std::optional<WorkspaceLaunchCandidate> workspaceCandidate;
    std::optional<project_manager::StartupError> managerStartupError;
    std::optional<ProjectManagerWorkspaceLaunchRecovery> managerWorkspaceRecovery;
};

[[nodiscard]] auto ResolveBootstrap(const BootstrapDesc& desc)
    -> Result<BootstrapPlan>;

namespace detail {

struct BootstrapOperations {
    std::function<Result<ProjectManagerRunResult>(const ProjectManagerLaunchDesc&)>
        runProjectManager;
    std::function<Result<WorkspaceRunOutcome>(const WorkspaceLaunchDesc&)> runEditor;
    std::function<Result<StartupSession>(std::vector<app::StartupGateSpec>,
                                               StartupLaunchSource)>
        createStartupSession;
};

[[nodiscard]] auto RunBootstrapCoordinator(const BootstrapDesc& desc,
                                                 const BootstrapOperations& operations)
    -> Result<void>;

} // namespace detail

[[nodiscard]] auto RunBootstrap(const BootstrapDesc& desc) -> Result<void>;

} // namespace duct::editor
