#include "editor_bootstrap.h"

#include "editor_app.h"

#include "engine/core/error/error_code.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"

#include <string>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

constexpr log::Category kLogCategory{"EditorBootstrap"};

[[nodiscard]] auto HasProjectPath(const EditorBootstrapDesc& desc) -> bool {
    return desc.projectPath.has_value();
}

[[nodiscard]] auto BuildProjectManagerStartupError(const Error& error,
                                                   const std::filesystem::path& projectPath)
    -> Result<ProjectManagerStartupError> {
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

    auto projectPathText = io::PathToUtf8(projectPath);
    if (projectPathText.IsErr()) {
        return Result<ProjectManagerStartupError>::Err(std::move(projectPathText).TakeError());
    }
    startupError.detail = projectPathText.Unwrap();
    if (error.Code() != ErrorCode::FileNotFound && error.Code() != ErrorCode::PermissionDenied &&
        error.Code() != ErrorCode::InvalidPath) {
        startupError.detail = std::string(error.Message());
        if (!projectPath.empty()) {
            startupError.detail += "\n";
            startupError.detail += projectPathText.Unwrap();
        }
    }
    return Result<ProjectManagerStartupError>::Ok(std::move(startupError));
}

[[nodiscard]] auto
BuildWorkspaceHandoffFailurePlan(const ProjectManagerWorkspaceLaunchRequest& request, Error failure)
    -> Result<EditorBootstrapPlan> {
    const auto diagnostic = FormatError(failure);
    DUCT_LOG_WARN(kLogCategory, "Project launch returned to Project Manager: %s",
                  diagnostic.c_str());
    auto startupError = BuildProjectManagerStartupError(failure, request.canonicalProjectPath);
    if (startupError.IsErr()) {
        return Result<EditorBootstrapPlan>::Err(std::move(startupError).TakeError());
    }

    EditorBootstrapPlan plan;
    plan.mode = EditorBootstrapMode::ProjectManager;
    plan.managerStartupError = std::move(startupError).Unwrap();
    plan.managerWorkspaceRecovery = ProjectManagerWorkspaceLaunchRecovery{
        .projectId = request.projectId,
        .origin = request.origin,
        .failure = std::move(failure),
    };
    return Result<EditorBootstrapPlan>::Ok(std::move(plan));
}

[[nodiscard]] auto ResolveWorkspaceHandoff(const ProjectManagerWorkspaceLaunchRequest& request)
    -> Result<EditorBootstrapPlan> {
    auto valid = ValidateProjectManagerWorkspaceLaunchRequest(request);
    if (valid.IsErr()) {
        return Result<EditorBootstrapPlan>::Err(std::move(valid).TakeError());
    }

    auto project = config::LoadProject(request.canonicalProjectPath);
    if (project.IsErr()) {
        return BuildWorkspaceHandoffFailurePlan(request, std::move(project).TakeError());
    }

    auto loadedProject = std::move(project).Unwrap();
    if (loadedProject.id != request.projectId) {
        std::string message = "Workspace handoff ProjectId mismatch: requested ";
        message += core::FormatGuid(request.projectId);
        message += ", loaded ";
        message += core::FormatGuid(loadedProject.id);
        return BuildWorkspaceHandoffFailurePlan(
            request, Error(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor));
    }

    EditorBootstrapPlan plan;
    plan.mode = EditorBootstrapMode::Workspace;
    plan.project = std::move(loadedProject);
    return Result<EditorBootstrapPlan>::Ok(std::move(plan));
}

} // namespace

auto ResolveEditorBootstrap(const EditorBootstrapDesc& desc) -> Result<EditorBootstrapPlan> {
    if (desc.pmVisualPreviewCaptureSync && !desc.pmVisualPreview) {
        return Result<EditorBootstrapPlan>::Err(
            ErrorCode::InvalidData, "--pm-visual-preview-capture-sync requires --pm-visual-preview",
            duct::ErrorSubsystem::Editor);
    }
    if (desc.pmVisualPreviewTarget.has_value() && !desc.pmVisualPreviewCaptureSync) {
        return Result<EditorBootstrapPlan>::Err(
            ErrorCode::InvalidData,
            "--pm-visual-preview-target requires --pm-visual-preview-capture-sync",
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
                .detail = {},
            };
        }
        return Result<EditorBootstrapPlan>::Ok(std::move(plan));
    }

    if (!HasProjectPath(desc)) {
        EditorBootstrapPlan plan;
        plan.mode = EditorBootstrapMode::ProjectManager;
        return Result<EditorBootstrapPlan>::Ok(std::move(plan));
    }

    auto project = config::LoadProject(*desc.projectPath);
    if (project.IsErr()) {
        EditorBootstrapPlan plan;
        plan.mode = EditorBootstrapMode::ProjectManager;
        const auto diagnostic = FormatError(project.GetError());
        DUCT_LOG_WARN(kLogCategory, "Project launch returned to Project Manager: %s",
                      diagnostic.c_str());
        auto startupError = BuildProjectManagerStartupError(project.GetError(), *desc.projectPath);
        if (startupError.IsErr()) {
            return Result<EditorBootstrapPlan>::Err(std::move(startupError).TakeError());
        }
        plan.managerStartupError = std::move(startupError).Unwrap();
        return Result<EditorBootstrapPlan>::Ok(std::move(plan));
    }

    EditorBootstrapPlan plan;
    plan.mode = EditorBootstrapMode::Workspace;
    plan.project = std::move(project).Unwrap();
    return Result<EditorBootstrapPlan>::Ok(std::move(plan));
}

namespace detail {

auto RunEditorBootstrapCoordinator(const EditorBootstrapDesc& desc,
                                   const EditorBootstrapOperations& operations) -> Result<void> {
    if (!operations.runProjectManager || !operations.runEditor) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor bootstrap operations are incomplete",
                                 duct::ErrorSubsystem::Editor);
    }

    auto planResult = ResolveEditorBootstrap(desc);
    if (planResult.IsErr()) {
        return Result<void>::Err(std::move(planResult).TakeError());
    }

    auto plan = std::move(planResult).Unwrap();
    bool initialManagerLaunch = true;
    while (true) {
        switch (plan.mode) {
        case EditorBootstrapMode::ProjectManager: {
            const bool visualPreview = initialManagerLaunch && desc.pmVisualPreview &&
                                       desc.buildKind != EditorBuildKind::Release;
            initialManagerLaunch = false;
            auto managerResult = operations.runProjectManager(EditorProjectManagerLaunchDesc{
                .startupError = std::move(plan.managerStartupError),
                .workspaceRecovery = std::move(plan.managerWorkspaceRecovery),
                .engineResourceRoot = desc.engineResourceRoot,
                .visualPreview = visualPreview,
                .visualPreviewCaptureSync = visualPreview && desc.pmVisualPreviewCaptureSync,
                .visualPreviewScenario = desc.pmVisualPreviewScenario,
                .visualPreviewTarget = visualPreview ? desc.pmVisualPreviewTarget : std::nullopt,
            });
            if (managerResult.IsErr()) {
                return Result<void>::Err(std::move(managerResult).TakeError());
            }

            auto outcome = std::move(managerResult).Unwrap();
            if (std::holds_alternative<ProjectManagerUserExit>(outcome)) {
                return Result<void>::Ok();
            }

            Result<EditorBootstrapPlan> handoffPlan = [&]() {
                if (const auto* request =
                        std::get_if<ProjectManagerWorkspaceLaunchRequest>(&outcome)) {
                    return ResolveWorkspaceHandoff(*request);
                }
                auto selectedProject =
                    std::move(std::get<ProjectManagerOpenWorkspace>(outcome).projectPath);
                return ResolveEditorBootstrap(EditorBootstrapDesc{
                    .projectPath = std::move(selectedProject),
                    .engineResourceRoot = desc.engineResourceRoot,
                    .pmVisualPreview = false,
                    .pmVisualPreviewCaptureSync = false,
                    .pmVisualPreviewScenario = ProjectManagerPreviewScenario::Projects,
                    .pmVisualPreviewTarget = std::nullopt,
                    .buildKind = desc.buildKind,
                });
            }();
            if (handoffPlan.IsErr()) {
                return Result<void>::Err(std::move(handoffPlan).TakeError());
            }
            plan = std::move(handoffPlan).Unwrap();
            break;
        }
        case EditorBootstrapMode::Workspace: {
            if (!plan.project.has_value()) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Workspace bootstrap requires a validated project",
                                         duct::ErrorSubsystem::Editor);
            }
            return operations.runEditor(EditorLaunchDesc{
                .projectPath = plan.project->projectPath,
                .engineResourceRoot = desc.engineResourceRoot,
            });
        }
        default:
            return Result<void>::Err(ErrorCode::InvalidData, "Unknown editor bootstrap mode",
                                     duct::ErrorSubsystem::Editor);
        }
    }
}

} // namespace detail

auto RunEditorBootstrap(const EditorBootstrapDesc& desc) -> Result<void> {
    auto resourceRoot = ResolveEditorProductResourceRoot(desc.engineResourceRoot);
    if (resourceRoot.IsErr()) {
        return Result<void>::Err(std::move(resourceRoot).TakeError());
    }
    auto resolvedDesc = desc;
    resolvedDesc.engineResourceRoot = std::move(resourceRoot).Unwrap();

    return detail::RunEditorBootstrapCoordinator(
        resolvedDesc,
        detail::EditorBootstrapOperations{
            .runProjectManager =
                [](const EditorProjectManagerLaunchDesc& launchDesc) {
                    return RunProjectManager(launchDesc);
                },
            .runEditor = [](const EditorLaunchDesc& launchDesc) { return RunEditor(launchDesc); },
        });
}

} // namespace duct::editor
