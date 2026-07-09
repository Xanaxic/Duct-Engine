#include "editor_bootstrap.h"

#include "editor_app.h"
#include "editor_project_paths.h"

#include "engine/core/error/error_code.h"

#include <string>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto HasProjectPath(const EditorBootstrapDesc& desc) -> bool {
    return desc.projectPath != nullptr;
}

} // namespace

auto ResolveEditorBootstrap(const EditorBootstrapDesc& desc) -> Result<EditorBootstrapPlan> {
    if (desc.devEmptyWorkspace && HasProjectPath(desc)) {
        return Result<EditorBootstrapPlan>::Err(
            ErrorCode::InvalidData, "--project and --dev-empty-workspace cannot be used together");
    }
    if (desc.pmVisualPreview && HasProjectPath(desc)) {
        return Result<EditorBootstrapPlan>::Err(
            ErrorCode::InvalidData, "--project and --pm-visual-preview cannot be used together");
    }
    if (desc.pmVisualPreview && desc.devEmptyWorkspace) {
        return Result<EditorBootstrapPlan>::Err(
            ErrorCode::InvalidData,
            "--dev-empty-workspace and --pm-visual-preview cannot be used together");
    }

    if (desc.devEmptyWorkspace) {
        EditorBootstrapPlan plan;
        if (desc.buildKind == EditorBuildKind::Release) {
            plan.mode = EditorBootstrapMode::ProjectManager;
            plan.managerInitialError =
                "--dev-empty-workspace is unavailable in release editor builds";
        } else {
            plan.mode = EditorBootstrapMode::DevEmptyWorkspace;
        }
        return Result<EditorBootstrapPlan>::Ok(std::move(plan));
    }

    if (desc.pmVisualPreview) {
        EditorBootstrapPlan plan;
        plan.mode = EditorBootstrapMode::ProjectManager;
        if (desc.buildKind == EditorBuildKind::Release) {
            plan.managerInitialError =
                "--pm-visual-preview is unavailable in release editor builds";
        }
        return Result<EditorBootstrapPlan>::Ok(std::move(plan));
    }

    if (!HasProjectPath(desc)) {
        EditorBootstrapPlan plan;
        plan.mode = EditorBootstrapMode::ProjectManager;
        return Result<EditorBootstrapPlan>::Ok(std::move(plan));
    }

    auto project = config::LoadProject(desc.projectPath);
    if (project.IsErr()) {
        EditorBootstrapPlan plan;
        plan.mode = EditorBootstrapMode::ProjectManager;
        plan.managerInitialError = "Project load failed: " + std::string(project.GetMessage());
        return Result<EditorBootstrapPlan>::Ok(std::move(plan));
    }

    EditorBootstrapPlan plan;
    plan.mode = EditorBootstrapMode::Workspace;
    plan.project = std::move(project).Unwrap();
    return Result<EditorBootstrapPlan>::Ok(std::move(plan));
}

auto RunEditorBootstrap(const EditorBootstrapDesc& desc) -> Result<void> {
    auto planResult = ResolveEditorBootstrap(desc);
    if (planResult.IsErr()) {
        return Result<void>::Err(planResult.GetError(), std::string(planResult.GetMessage()));
    }

    auto plan = std::move(planResult).Unwrap();
    switch (plan.mode) {
    case EditorBootstrapMode::ProjectManager: {
        std::filesystem::path indexPath;
        if (desc.projectIndexPath != nullptr) {
            indexPath = desc.projectIndexPath;
        } else {
            auto resolved = ResolveEditorRecentProjectsPath();
            if (resolved.IsErr()) {
                return Result<void>::Err(resolved.GetError(),
                                         "Project Manager recent projects path: " +
                                             std::string(resolved.GetMessage()));
            }
            indexPath = std::move(resolved).Unwrap();
        }
        const bool visualPreview =
            desc.pmVisualPreview && desc.buildKind != EditorBuildKind::Release;
        auto manager = RunProjectManager(EditorProjectManagerLaunchDesc{
            .indexPath = std::move(indexPath),
            .initialError = std::move(plan.managerInitialError),
            .engineResourceRoot = desc.engineResourceRoot,
            .visualPreview = visualPreview,
        });
        if (manager.IsErr()) {
            return Result<void>::Err(manager.GetError(), std::string(manager.GetMessage()));
        }
        auto managerResult = std::move(manager).Unwrap();
        if (!managerResult.selectedProjectPath.has_value()) {
            return Result<void>::Ok();
        }
        const auto projectPathText = managerResult.selectedProjectPath->string();
        return RunEditor(EditorLaunchDesc{
            .projectPath = projectPathText.c_str(),
            .engineResourceRoot = desc.engineResourceRoot,
        });
    }
    case EditorBootstrapMode::Workspace: {
        if (!plan.project.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Workspace bootstrap requires a validated project");
        }
        const auto projectPathText = plan.project->projectPath.string();
        return RunEditor(EditorLaunchDesc{
            .projectPath = projectPathText.c_str(),
            .engineResourceRoot = desc.engineResourceRoot,
        });
    }
    case EditorBootstrapMode::DevEmptyWorkspace:
        return RunEditor(EditorLaunchDesc{
            .projectPath = nullptr,
            .engineResourceRoot = desc.engineResourceRoot,
        });
    }

    return Result<void>::Err(ErrorCode::InvalidData, "Unknown editor bootstrap mode");
}

} // namespace duct::editor
