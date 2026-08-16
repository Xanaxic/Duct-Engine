#include "editor_bootstrap.h"
#include "editor-app/app/bootstrap/editor_settings_session.h"

#include "editor-app/app/startup/editor_startup_session.h"
#include "editor-app/app/startup/editor_startup_visual_spec.h"
#include "editor_app.h"
#include "editor_startup_gates.h"

#include "engine/core/config/project_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"

#include <array>
#include <memory>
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

[[nodiscard]] auto BuildWorkspaceFailurePlan(const EditorWorkspaceLaunchCandidate& candidate,
                                             Error failure, const app::StartupGateId* startupGateId)
    -> Result<EditorBootstrapPlan> {
    const auto diagnostic = FormatError(failure);
    DUCT_LOG_WARN(kLogCategory, "Project launch returned to Project Manager: %s",
                  diagnostic.c_str());
    auto startupError = BuildProjectManagerStartupError(failure, candidate.projectPath);
    if (startupError.IsErr()) {
        return Result<EditorBootstrapPlan>::Err(std::move(startupError).TakeError());
    }

    auto startupErrorValue = std::move(startupError).Unwrap();
    if (startupGateId != nullptr) {
        std::string detail = "Startup gate: ";
        detail += startupGateId->Value();
        detail += "\n";
        detail += diagnostic;
        if (!startupErrorValue.detail.empty() &&
            diagnostic.find(startupErrorValue.detail) == std::string::npos) {
            detail += "\n";
            detail += startupErrorValue.detail;
        }
        startupErrorValue.detail = std::move(detail);
    }

    EditorBootstrapPlan plan;
    plan.mode = EditorBootstrapMode::ProjectManager;
    plan.managerStartupError = std::move(startupErrorValue);
    if (candidate.expectedProjectId.has_value() && candidate.projectManagerOrigin.has_value()) {
        plan.managerWorkspaceRecovery = ProjectManagerWorkspaceLaunchRecovery{
            .projectId = *candidate.expectedProjectId,
            .origin = *candidate.projectManagerOrigin,
            .failure = std::move(failure),
        };
    }
    return Result<EditorBootstrapPlan>::Ok(std::move(plan));
}

[[nodiscard]] auto ResolveWorkspaceHandoff(const ProjectManagerWorkspaceLaunchRequest& request)
    -> Result<EditorBootstrapPlan> {
    auto valid = ValidateProjectManagerWorkspaceLaunchRequest(request);
    if (valid.IsErr()) {
        return Result<EditorBootstrapPlan>::Err(std::move(valid).TakeError());
    }

    EditorBootstrapPlan plan;
    plan.mode = EditorBootstrapMode::Workspace;
    plan.workspaceCandidate = EditorWorkspaceLaunchCandidate{
        .projectPath = request.canonicalProjectPath,
        .expectedProjectId = request.projectId,
        .projectManagerOrigin = request.origin,
        .startupLaunchSource = EditorStartupLaunchSource::ProjectManager,
    };
    return Result<EditorBootstrapPlan>::Ok(std::move(plan));
}

struct ValidatedWorkspaceLaunch final {
    std::filesystem::path projectPath;
    core::ProjectId projectId = core::ProjectId::Null();
    std::string projectName;
};

[[nodiscard]] auto ValidateWorkspaceCandidate(const EditorWorkspaceLaunchCandidate& candidate)
    -> Result<ValidatedWorkspaceLaunch> {
    if (candidate.projectPath.empty()) {
        return Result<ValidatedWorkspaceLaunch>::Err(
            ErrorCode::InvalidPath, "Workspace project path is empty", ErrorSubsystem::Editor);
    }
    if (candidate.expectedProjectId.has_value() != candidate.projectManagerOrigin.has_value()) {
        return Result<ValidatedWorkspaceLaunch>::Err(ErrorCode::InvalidData,
                                                     "Workspace candidate expected ProjectId and "
                                                     "Project Manager origin must appear together",
                                                     ErrorSubsystem::Editor);
    }
    if (candidate.expectedProjectId.has_value() && candidate.expectedProjectId->IsNull()) {
        return Result<ValidatedWorkspaceLaunch>::Err(
            ErrorCode::InvalidData, "Workspace candidate expected ProjectId must not be Null",
            ErrorSubsystem::Editor);
    }

    auto project = config::LoadProject(candidate.projectPath);
    if (project.IsErr()) {
        return Result<ValidatedWorkspaceLaunch>::Err(std::move(project).TakeError());
    }
    auto loadedProject = std::move(project).Unwrap();
    if (candidate.expectedProjectId.has_value() &&
        loadedProject.id != *candidate.expectedProjectId) {
        std::string message = "Workspace handoff ProjectId mismatch: expected ";
        message += core::FormatGuid(*candidate.expectedProjectId);
        message += ", loaded ";
        message += core::FormatGuid(loadedProject.id);
        return Result<ValidatedWorkspaceLaunch>::Err(ErrorCode::InvalidData, std::move(message),
                                                     ErrorSubsystem::Editor);
    }
    return Result<ValidatedWorkspaceLaunch>::Ok(ValidatedWorkspaceLaunch{
        .projectPath = std::move(loadedProject.projectPath),
        .projectId = loadedProject.id,
        .projectName = std::move(loadedProject.name),
    });
}

void LogStartupPresentationDiagnostics(EditorStartupSession& session) {
    while (true) {
        auto diagnostic = session.TakePresentationDiagnostic();
        if (!diagnostic.has_value()) {
            return;
        }
        const std::string formatted = FormatError(*diagnostic);
        DUCT_LOG_WARN(kLogCategory, "Editor startup presentation continued headless: %s",
                      formatted.c_str());
    }
}

} // namespace

auto ResolveEditorBootstrap(const EditorBootstrapDesc& desc) -> Result<EditorBootstrapPlan> {
    if (desc.consoleVisualReview && desc.pmVisualPreview) {
        return Result<EditorBootstrapPlan>::Err(
            ErrorCode::InvalidData,
            "--editor-console-visual-review cannot be combined with --pm-visual-preview",
            duct::ErrorSubsystem::Editor);
    }
    if (desc.consoleVisualReview && !HasProjectPath(desc)) {
        return Result<EditorBootstrapPlan>::Err(ErrorCode::InvalidData,
                                                "--editor-console-visual-review requires --project",
                                                duct::ErrorSubsystem::Editor);
    }
    if (desc.consoleVisualReview && desc.buildKind == EditorBuildKind::Release) {
        return Result<EditorBootstrapPlan>::Err(
            ErrorCode::InvalidData, "Console visual review is unavailable in release editor builds",
            duct::ErrorSubsystem::Editor);
    }
    if (desc.sceneVisualReview && desc.pmVisualPreview) {
        return Result<EditorBootstrapPlan>::Err(
            ErrorCode::InvalidData,
            "--editor-scene-visual-review cannot be combined with --pm-visual-preview",
            duct::ErrorSubsystem::Editor);
    }
    if (desc.sceneVisualReview && !HasProjectPath(desc)) {
        return Result<EditorBootstrapPlan>::Err(ErrorCode::InvalidData,
                                                "--editor-scene-visual-review requires --project",
                                                duct::ErrorSubsystem::Editor);
    }
    if (desc.sceneVisualReview && desc.buildKind == EditorBuildKind::Release) {
        return Result<EditorBootstrapPlan>::Err(
            ErrorCode::InvalidData, "Scene visual review is unavailable in release editor builds",
            duct::ErrorSubsystem::Editor);
    }
    if (desc.assetBrowserVisualReview && desc.pmVisualPreview) {
        return Result<EditorBootstrapPlan>::Err(
            ErrorCode::InvalidData,
            "--editor-asset-browser-visual-review cannot be combined with --pm-visual-preview",
            duct::ErrorSubsystem::Editor);
    }
    if (desc.assetBrowserVisualReview && !HasProjectPath(desc)) {
        return Result<EditorBootstrapPlan>::Err(
            ErrorCode::InvalidData, "--editor-asset-browser-visual-review requires --project",
            duct::ErrorSubsystem::Editor);
    }
    if (desc.assetBrowserVisualReview && desc.buildKind == EditorBuildKind::Release) {
        return Result<EditorBootstrapPlan>::Err(
            ErrorCode::InvalidData,
            "Asset Browser visual review is unavailable in release editor builds",
            duct::ErrorSubsystem::Editor);
    }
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

    EditorBootstrapPlan plan;
    plan.mode = EditorBootstrapMode::Workspace;
    plan.workspaceCandidate = EditorWorkspaceLaunchCandidate{
        .projectPath = *desc.projectPath,
        .expectedProjectId = std::nullopt,
        .projectManagerOrigin = std::nullopt,
        .startupLaunchSource = EditorStartupLaunchSource::CommandLine,
    };
    return Result<EditorBootstrapPlan>::Ok(std::move(plan));
}

namespace detail {

[[nodiscard]] auto
FinalizePendingStartupAbort(const std::shared_ptr<app::StartupTransaction>& transaction,
                            std::string_view detail) -> Result<bool> {
    if (transaction == nullptr) {
        return Result<bool>::Ok(false);
    }
    const auto state = transaction->State();
    if (state != app::StartupTransactionState::Planned &&
        state != app::StartupTransactionState::Running) {
        return Result<bool>::Ok(false);
    }
    const auto reason = transaction->PendingAbortReason();
    if (!reason.has_value()) {
        return Result<bool>::Ok(false);
    }
    auto aborted = transaction->Abort(*reason, detail);
    if (aborted.IsErr()) {
        return Result<bool>::Err(std::move(aborted).TakeError().WithContext(
            "Pending startup cancellation terminalization failed"));
    }
    return Result<bool>::Ok(true);
}

auto RunEditorBootstrapCoordinator(const EditorBootstrapDesc& desc,
                                   const EditorBootstrapOperations& operations) -> Result<void> {
    if (!operations.runProjectManager || !operations.runEditor ||
        !operations.createStartupSession) {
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
                EditorBootstrapPlan workspacePlan;
                workspacePlan.mode = EditorBootstrapMode::Workspace;
                workspacePlan.workspaceCandidate = EditorWorkspaceLaunchCandidate{
                    .projectPath = std::move(selectedProject),
                    .expectedProjectId = std::nullopt,
                    .projectManagerOrigin = std::nullopt,
                    .startupLaunchSource = EditorStartupLaunchSource::ProjectManager,
                };
                return Result<EditorBootstrapPlan>::Ok(std::move(workspacePlan));
            }();
            if (handoffPlan.IsErr()) {
                return Result<void>::Err(std::move(handoffPlan).TakeError());
            }
            plan = std::move(handoffPlan).Unwrap();
            break;
        }
        case EditorBootstrapMode::Workspace: {
            if (!plan.workspaceCandidate.has_value()) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Workspace bootstrap requires a launch candidate",
                                         duct::ErrorSubsystem::Editor);
            }
            auto startupPlan = BuildEditorProductStartupPlan();
            if (startupPlan.IsErr()) {
                return Result<void>::Err(std::move(startupPlan).TakeError());
            }
            auto startupSessionResult = operations.createStartupSession(
                std::move(startupPlan).Unwrap(), plan.workspaceCandidate->startupLaunchSource);
            if (startupSessionResult.IsErr()) {
                return Result<void>::Err(std::move(startupSessionResult).TakeError());
            }
            auto startupSession = std::move(startupSessionResult).Unwrap();
            auto startupTransaction = startupSession.ShareTransaction();
            LogStartupPresentationDiagnostics(startupSession);
            auto cancelled = FinalizePendingStartupAbort(
                startupTransaction, "user requested exit during startup presentation creation");
            if (cancelled.IsErr()) {
                return Result<void>::Err(std::move(cancelled).TakeError());
            }
            if (cancelled.Unwrap()) {
                LogStartupPresentationDiagnostics(startupSession);
                return Result<void>::Ok();
            }

            const std::array bootstrapSegment{EditorBootstrapValidationGate()};
            auto bootstrapWriterResult = startupTransaction->CreateGateWriter(bootstrapSegment);
            if (bootstrapWriterResult.IsErr()) {
                cancelled = FinalizePendingStartupAbort(
                    startupTransaction, "user requested exit before workspace validation");
                if (cancelled.IsErr()) {
                    return Result<void>::Err(std::move(cancelled).TakeError());
                }
                if (cancelled.Unwrap()) {
                    LogStartupPresentationDiagnostics(startupSession);
                    return Result<void>::Ok();
                }
                return Result<void>::Err(std::move(bootstrapWriterResult).TakeError());
            }
            auto bootstrapWriter = std::move(bootstrapWriterResult).Unwrap();
            auto beginValidation = bootstrapWriter.BeginGate(EditorBootstrapValidationGate().id);
            if (beginValidation.IsErr()) {
                cancelled = FinalizePendingStartupAbort(
                    startupTransaction, "user requested exit during workspace validation");
                if (cancelled.IsErr()) {
                    return Result<void>::Err(std::move(cancelled).TakeError());
                }
                if (cancelled.Unwrap()) {
                    LogStartupPresentationDiagnostics(startupSession);
                    return Result<void>::Ok();
                }
                return Result<void>::Err(std::move(beginValidation).TakeError());
            }
            LogStartupPresentationDiagnostics(startupSession);

            auto validated = ValidateWorkspaceCandidate(*plan.workspaceCandidate);
            cancelled = FinalizePendingStartupAbort(
                startupTransaction, "user requested exit during workspace validation");
            if (cancelled.IsErr()) {
                return Result<void>::Err(std::move(cancelled).TakeError());
            }
            if (cancelled.Unwrap()) {
                LogStartupPresentationDiagnostics(startupSession);
                return Result<void>::Ok();
            }
            if (validated.IsErr()) {
                auto failure = std::move(validated).TakeError();
                auto terminal = startupTransaction->Fail(failure);
                if (terminal.IsErr()) {
                    failure =
                        std::move(failure).WithRelated(std::move(terminal).TakeError().WithContext(
                            "Workspace validation startup terminalization failed"));
                    return Result<void>::Err(std::move(failure));
                }
                LogStartupPresentationDiagnostics(startupSession);
                auto failurePlan =
                    BuildWorkspaceFailurePlan(*plan.workspaceCandidate, std::move(failure),
                                              &EditorBootstrapValidationGate().id);
                if (failurePlan.IsErr()) {
                    return Result<void>::Err(std::move(failurePlan).TakeError());
                }
                plan = std::move(failurePlan).Unwrap();
                break;
            }
            auto workspace = std::move(validated).Unwrap();
            auto subjectUpdate = startupSession.UpdateProjectSubject(workspace.projectName);
            if (subjectUpdate.IsErr()) {
                auto failure = std::move(subjectUpdate).TakeError();
                auto terminal = startupTransaction->Fail(failure);
                if (terminal.IsErr()) {
                    failure =
                        std::move(failure).WithRelated(std::move(terminal).TakeError().WithContext(
                            "Workspace subject startup terminalization failed"));
                    return Result<void>::Err(std::move(failure));
                }
                LogStartupPresentationDiagnostics(startupSession);
                auto failurePlan =
                    BuildWorkspaceFailurePlan(*plan.workspaceCandidate, std::move(failure),
                                              &EditorBootstrapValidationGate().id);
                if (failurePlan.IsErr()) {
                    return Result<void>::Err(std::move(failurePlan).TakeError());
                }
                plan = std::move(failurePlan).Unwrap();
                break;
            }
            auto validationComplete = bootstrapWriter.CompleteGate();
            if (validationComplete.IsErr()) {
                cancelled = FinalizePendingStartupAbort(
                    startupTransaction, "user requested exit after workspace validation");
                if (cancelled.IsErr()) {
                    return Result<void>::Err(std::move(cancelled).TakeError());
                }
                if (cancelled.Unwrap()) {
                    LogStartupPresentationDiagnostics(startupSession);
                    return Result<void>::Ok();
                }
                return Result<void>::Err(std::move(validationComplete).TakeError());
            }
            LogStartupPresentationDiagnostics(startupSession);
            auto runResult = operations.runEditor(EditorLaunchDesc{
                .projectPath = std::move(workspace.projectPath),
                .expectedProjectId = workspace.projectId,
                .engineResourceRoot = desc.engineResourceRoot,
                .startupTransaction = startupTransaction,
                .consoleVisualReview = desc.consoleVisualReview,
                .sceneVisualReview = desc.sceneVisualReview,
                .assetBrowserVisualReview = desc.assetBrowserVisualReview,
            });
            LogStartupPresentationDiagnostics(startupSession);
            if (runResult.IsErr()) {
                return Result<void>::Err(std::move(runResult).TakeError());
            }
            auto outcome = std::move(runResult).Unwrap();
            if (std::holds_alternative<EditorWorkspaceUserExit>(outcome)) {
                cancelled = FinalizePendingStartupAbort(
                    startupTransaction, "user requested exit before workspace startup completed");
                if (cancelled.IsErr()) {
                    return Result<void>::Err(std::move(cancelled).TakeError());
                }
                LogStartupPresentationDiagnostics(startupSession);
                return Result<void>::Ok();
            }

            auto startupFailure = std::move(std::get<EditorWorkspaceStartupFailed>(outcome));
            cancelled = FinalizePendingStartupAbort(
                startupTransaction, "user requested exit before workspace startup completed");
            if (cancelled.IsErr()) {
                return Result<void>::Err(std::move(cancelled).TakeError());
            }
            if (cancelled.Unwrap()) {
                LogStartupPresentationDiagnostics(startupSession);
                return Result<void>::Ok();
            }
            auto activeGate = startupTransaction->ActiveGateId();
            if (!activeGate.has_value() || *activeGate != startupFailure.gateId) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Workspace startup failure does not match the transaction's active gate",
                    ErrorSubsystem::Editor);
            }
            auto terminal = startupTransaction->Fail(startupFailure.failure);
            if (terminal.IsErr()) {
                auto failure = std::move(startupFailure.failure)
                                   .WithRelated(std::move(terminal).TakeError().WithContext(
                                       "Workspace startup terminalization failed"));
                return Result<void>::Err(std::move(failure));
            }
            LogStartupPresentationDiagnostics(startupSession);
            auto failurePlan = BuildWorkspaceFailurePlan(*plan.workspaceCandidate,
                                                         std::move(startupFailure.failure),
                                                         &startupFailure.gateId);
            if (failurePlan.IsErr()) {
                return Result<void>::Err(std::move(failurePlan).TakeError());
            }
            plan = std::move(failurePlan).Unwrap();
            break;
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
    const std::filesystem::path startupResourceRoot = *resolvedDesc.engineResourceRoot;

    EditorSettingsSession settingsSession;
    DUCT_TRY_ASSIGN(auto settingsReport, settingsSession.Load());
    switch (settingsReport.status) {
    case EditorSettingsLoadStatus::Loaded:
        break;
    case EditorSettingsLoadStatus::DefaultsNoPath:
        DUCT_LOG_INFO(kLogCategory, "No editor settings path: %s", settingsReport.message.c_str());
        break;
    case EditorSettingsLoadStatus::DefaultsLoadFailed:
        DUCT_LOG_WARN(kLogCategory, "Editor settings load failed; using defaults: %s",
                      settingsReport.message.c_str());
        break;
    }

    auto run = detail::RunEditorBootstrapCoordinator(
        resolvedDesc,
        detail::EditorBootstrapOperations{
            .runProjectManager =
                [&settingsSession](const EditorProjectManagerLaunchDesc& launchDesc) {
                    auto resolved = launchDesc;
                    resolved.settings = &settingsSession;
                    return RunProjectManager(resolved);
                },
            .runEditor =
                [&settingsSession](const EditorLaunchDesc& launchDesc) {
                    auto resolved = launchDesc;
                    resolved.settings = &settingsSession;
                    return RunEditor(resolved);
                },
            .createStartupSession =
                [startupResourceRoot](std::vector<app::StartupGateSpec> productPlan,
                                      EditorStartupLaunchSource launchSource) {
                    auto visualSpec = BuildEditorStartupVisualSpec(startupResourceRoot);
                    if (visualSpec.IsErr()) {
                        return Result<EditorStartupSession>::Err(std::move(visualSpec).TakeError());
                    }
                    return EditorStartupSession::Create(
                        std::move(productPlan), std::move(visualSpec).Unwrap(), launchSource);
                },
        });
    auto persisted = settingsSession.Persist();
    if (run.IsErr()) {
        auto failure = std::move(run).TakeError();
        if (persisted.IsErr()) {
            failure = std::move(failure).WithRelated(
                std::move(persisted).TakeError().WithContext("Editor settings persistence"));
        }
        return Result<void>::Err(std::move(failure));
    }
    if (persisted.IsErr()) {
        return Result<void>::Err(std::move(persisted).TakeError());
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
