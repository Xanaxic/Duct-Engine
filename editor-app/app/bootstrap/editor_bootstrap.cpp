#include "editor_bootstrap.h"

#include "editor_app.h"
#include "editor_project_paths.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"

#include <string>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

constexpr log::Category kLogCategory{"EditorBootstrap"};

[[nodiscard]] auto HasProjectPath(const EditorBootstrapDesc& desc) -> bool {
    return desc.projectPath != nullptr;
}

[[nodiscard]] auto BuildProjectManagerStartupError(const Error& error,
                                                   std::string_view projectPath)
    -> ProjectManagerStartupError {
    ProjectManagerStartupError startupError;
    switch (error.Code()) {
    case ErrorCode::FileNotFound:
        startupError.summary = "The project file could not be found.";
        break;
    case ErrorCode::PermissionDenied:
        startupError.summary = "Duct Engine couldn't open the project file.";
        break;
    case ErrorCode::InvalidPath:
        startupError.summary = "The project path is invalid.";
        break;
    case ErrorCode::FileCorrupted:
    case ErrorCode::SchemaVersionMismatch:
    case ErrorCode::InvalidData:
        startupError.summary = "The project file is invalid.";
        break;
    default:
        startupError.summary = "The project couldn't be opened.";
        break;
    }

    startupError.detail = std::string(projectPath);
    if (error.Code() != ErrorCode::FileNotFound && error.Code() != ErrorCode::PermissionDenied &&
        error.Code() != ErrorCode::InvalidPath) {
        startupError.detail = std::string(error.Message());
        if (!projectPath.empty()) {
            startupError.detail += "\n";
            startupError.detail += projectPath;
        }
    }
    return startupError;
}

} // namespace

auto ResolveEditorBootstrap(const EditorBootstrapDesc& desc) -> Result<EditorBootstrapPlan> {
    if (desc.pmVisualPreviewCaptureSync && !desc.pmVisualPreview) {
        return Result<EditorBootstrapPlan>::Err(
            ErrorCode::InvalidData, "--pm-visual-preview-capture-sync requires --pm-visual-preview",
            duct::ErrorSubsystem::Editor);
    }
    if (desc.pmVisualPreview && HasProjectPath(desc)) {
        return Result<EditorBootstrapPlan>::Err(
            ErrorCode::InvalidData, "--project and --pm-visual-preview cannot be used together",
            duct::ErrorSubsystem::Editor);
    }

    if (desc.pmVisualPreview) {
        EditorBootstrapPlan plan;
        plan.mode = EditorBootstrapMode::ProjectManager;
        if (desc.buildKind == EditorBuildKind::Release) {
            plan.managerStartupError = ProjectManagerStartupError{
                .summary = "Visual preview is unavailable in release editor builds.",
            };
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
        const auto diagnostic = FormatError(project.GetError());
        DUCT_LOG_WARN(kLogCategory, "Project launch returned to Project Manager: %s",
                      diagnostic.c_str());
        plan.managerStartupError =
            BuildProjectManagerStartupError(project.GetError(), desc.projectPath);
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
        return Result<void>::Err(std::move(planResult).TakeError());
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
                return duct::PropagateError(std::move(resolved).TakeError(),
                                            "Project Manager recent projects path");
            }
            indexPath = std::move(resolved).Unwrap();
        }
        const bool visualPreview =
            desc.pmVisualPreview && desc.buildKind != EditorBuildKind::Release;
        auto manager = RunProjectManager(EditorProjectManagerLaunchDesc{
            .indexPath = std::move(indexPath),
            .startupError = std::move(plan.managerStartupError),
            .engineResourceRoot = desc.engineResourceRoot,
            .visualPreview = visualPreview,
            .visualPreviewCaptureSync = visualPreview && desc.pmVisualPreviewCaptureSync,
            .visualPreviewScenario = desc.pmVisualPreviewScenario,
        });
        if (manager.IsErr()) {
            return Result<void>::Err(std::move(manager).TakeError());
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
                                     "Workspace bootstrap requires a validated project",
                                     duct::ErrorSubsystem::Editor);
        }
        const auto projectPathText = plan.project->projectPath.string();
        return RunEditor(EditorLaunchDesc{
            .projectPath = projectPathText.c_str(),
            .engineResourceRoot = desc.engineResourceRoot,
        });
    }
    }

    return Result<void>::Err(ErrorCode::InvalidData, "Unknown editor bootstrap mode",
                             duct::ErrorSubsystem::Editor);
}

} // namespace duct::editor
