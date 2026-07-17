#include "project_manager_product_session.h"

#include "editor-app/app/bootstrap/editor_app.h"
#include "editor-app/app/manager/project_manager_dialogs.h"

#include "engine/core/identity/project_id.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"
#include "engine/jobs/job_system.h"
#include "engine/platform/file_manager.h"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <sstream>
#include <type_traits>
#include <utility>

namespace duct::editor {

namespace {

constexpr log::Category kLogCategory{"ProjectManager"};

void AppendUserErrorDetail(std::ostringstream& stream, const Error& error, std::size_t indent) {
    const std::string padding(indent, ' ');
    stream << padding << '[' << ErrorSubsystemName(error.Subsystem()) << '/'
           << ErrorCodeName(error.Code()) << "] " << error.Message();
    if (const auto nativeCode = error.NativeCode(); nativeCode.has_value()) {
        stream << " [native=" << NativeErrorDomainName(nativeCode->domain) << ':'
               << nativeCode->value << ']';
    }
    for (const Error& related : error.RelatedErrors()) {
        stream << '\n' << padding << "  related:\n";
        AppendUserErrorDetail(stream, related, indent + 4);
    }
}

[[nodiscard]] auto FormatUserErrorDetail(const Error& error) -> std::string {
    std::ostringstream stream;
    AppendUserErrorDetail(stream, error, 0);
    return stream.str();
}

} // namespace

auto DecideProjectManagerDialogBegin(bool hasPending) noexcept
    -> ProjectManagerDialogBeginDecision {
    return hasPending ? ProjectManagerDialogBeginDecision::Busy
                      : ProjectManagerDialogBeginDecision::Start;
}

auto detail::ApplyProjectManagerWorkspaceLaunchRecovery(
    ProjectManagerController& controller, ProjectManagerWorkspaceLaunchRecovery recovery)
    -> Result<void> {
    auto valid = ValidateProjectManagerWorkspaceLaunchRecovery(recovery);
    if (valid.IsErr()) {
        return valid;
    }

    auto failure = std::move(recovery.failure);
    auto recorded = controller.RecordRecentOpenFailure(recovery.projectId, failure);
    if (recorded.IsErr()) {
        failure = std::move(failure).WithRelated(
            std::move(recorded).TakeError().WithContext("Recent project state update failed"));
        return Result<void>::Err(std::move(failure));
    }
    return Result<void>::Ok();
}

auto ProjectManagerProductSession::Create(
    std::filesystem::path indexPath,
    std::optional<ProjectManagerWorkspaceLaunchRecovery> workspaceRecovery)
    -> Result<ProjectManagerProductSession> {
    ProjectManagerProductSession session;
    auto initialized =
        session.controller_.Initialize(ProjectManagerDesc{.indexPath = std::move(indexPath)});
    if (initialized.IsErr()) {
        return Result<ProjectManagerProductSession>::Err(std::move(initialized).TakeError());
    }
    std::optional<Error> recoveryUpdateFailure;
    if (workspaceRecovery.has_value()) {
        auto applied = detail::ApplyProjectManagerWorkspaceLaunchRecovery(
            session.controller_, std::move(*workspaceRecovery));
        if (applied.IsErr()) {
            recoveryUpdateFailure = std::move(applied).TakeError();
        }
    }
    auto rebuilt = session.content_.Rebuild(session.controller_);
    if (rebuilt.IsErr()) {
        return Result<ProjectManagerProductSession>::Err(std::move(rebuilt).TakeError());
    }
    if (session.controller_.IndexState() == ProjectManagerIndexState::IndexError) {
        session.feedbackTitle_ = "Recent Projects List Is Unavailable";
        session.feedbackSummary_ = "Duct couldn't read the recent projects list.";
        session.feedbackDetail_ = session.controller_.LastError();
        if (!session.feedbackDetail_.empty()) {
            session.feedbackDetail_ += "\n";
        }
        session.feedbackDetail_ += session.controller_.IndexPath().string();
        session.feedbackRecovery_ = ProjectManagerRecoveryAction::ResetRecentProjects;
    } else if (recoveryUpdateFailure.has_value()) {
        session.RecordFailure("Recent Project State Not Updated", *recoveryUpdateFailure);
    }
    return Result<ProjectManagerProductSession>::Ok(std::move(session));
}

auto ProjectManagerProductSession::ContentView() -> ProjectManagerContentView {
    auto content = content_.View();
    const bool workspaceLaunchAvailable =
        controller_.IndexState() != ProjectManagerIndexState::IndexError;
    content.capabilities.openProject = workspaceLaunchAvailable;
    content.capabilities.createProject = workspaceLaunchAvailable;
    content.scanInProgress = scanPhase_ == ProjectManagerScanPhase::Scanning;
    return content;
}

auto ProjectManagerProductSession::IndexState() const noexcept -> ProjectManagerIndexState {
    return controller_.IndexState();
}

auto ProjectManagerProductSession::OperationFeedbackView() const
    -> std::optional<ProjectManagerOperationFeedbackView> {
    if (feedbackSummary_.empty()) {
        return std::nullopt;
    }
    return ProjectManagerOperationFeedbackView{
        .title = feedbackTitle_,
        .summary = feedbackSummary_,
        .detail = feedbackDetail_,
        .recovery = feedbackRecovery_,
    };
}

auto ProjectManagerProductSession::HandleFinalizedIntent(ProjectManagerExternalIntent intent,
                                                         const ProjectManagerActionContext& context)
    -> Result<ProjectManagerProductEffect> {
    return std::visit(
        [this, &context](auto&& action) -> Result<ProjectManagerProductEffect> {
            using Action = std::remove_cvref_t<decltype(action)>;
            if constexpr (std::is_same_v<Action, ProjectManagerRequestResetRecentIndex>) {
                InvalidateProjectScan();
                auto reset = controller_.ResetRecentIndex();
                if (reset.IsErr()) {
                    RecordFailure("Reset Recent List Failed", reset.GetError());
                    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
                }
                ClearFeedback();
                return RebuildContent();
            } else if constexpr (std::is_same_v<Action, ProjectManagerRequestImportProject>) {
                if (controller_.IndexState() == ProjectManagerIndexState::IndexError) {
                    RecordIndexRecoveryRequired();
                    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
                }
                return BeginNativeDialog(ProjectManagerPendingDialogKind::ImportProject, context);
            } else if constexpr (std::is_same_v<Action, ProjectManagerRequestScanFolder>) {
                if (controller_.IndexState() == ProjectManagerIndexState::IndexError) {
                    RecordIndexRecoveryRequired();
                    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
                }
                return BeginNativeDialog(ProjectManagerPendingDialogKind::ScanFolder, context);
            } else if constexpr (std::is_same_v<Action, ProjectManagerRequestCancelScan>) {
                return CancelProjectScan();
            } else if constexpr (std::is_same_v<Action, ProjectManagerBrowseProjectLocation>) {
                const auto kind = action.target == ProjectManagerBrowseTarget::DefaultLocation
                                      ? ProjectManagerPendingDialogKind::BrowseDefaultLocation
                                      : ProjectManagerPendingDialogKind::BrowseNewProjectLocation;
                return BeginNativeDialog(kind, context);
            } else if constexpr (std::is_same_v<Action, ProjectManagerOpenProject>) {
                if (context.workspaceTransition == nullptr) {
                    return Result<ProjectManagerProductEffect>::Err(
                        ErrorCode::InvalidData,
                        "Open project requires a validated workspace transition",
                        ErrorSubsystem::Editor);
                }
                InvalidateProjectScan();
                if (controller_.IndexState() == ProjectManagerIndexState::IndexError) {
                    RecordIndexRecoveryRequired();
                    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
                }
                auto projectId = core::ParseProjectId(action.projectId);
                if (projectId.IsErr()) {
                    RecordFailure("Open Project Failed", projectId.GetError());
                    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
                }
                const auto& entries = controller_.Index().entries;
                const auto entry =
                    std::find_if(entries.begin(), entries.end(), [&](const auto& item) {
                        return item.projectId == projectId.Unwrap();
                    });
                if (entry == entries.end()) {
                    RecordFailure("Open Project Failed",
                                  Error(ErrorCode::FileNotFound,
                                        "ProjectId is not present in Recent Projects",
                                        ErrorSubsystem::Editor));
                    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
                }
                const auto projectPath = entry->projectFilePath;
                auto opened = controller_.OpenProjectPath(projectPath);
                if (opened.IsErr()) {
                    auto openError = std::move(opened).TakeError();
                    auto recorded =
                        controller_.RecordRecentOpenFailure(projectId.Unwrap(), openError);
                    if (recorded.IsErr()) {
                        openError = std::move(openError).WithRelated(
                            std::move(recorded).TakeError().WithContext(
                                "Recent project failure state update failed"));
                    }
                    RecordFailure("Open Project Failed", openError);
                    return RebuildContent();
                }
                auto result = std::move(opened).Unwrap();
                LogProjectManagerIndexWarning("Open project", result.indexWarning);
                auto requested = context.workspaceTransition->RequestWorkspace(
                    ProjectManagerWorkspaceLaunchRequest{
                        .projectId = result.project.id,
                        .canonicalProjectPath = result.project.projectPath,
                        .origin = ProjectManagerWorkspaceLaunchOrigin::RecentProjectOpen,
                    });
                if (requested.IsErr()) {
                    return Result<ProjectManagerProductEffect>::Err(
                        std::move(requested).TakeError());
                }
                ClearFeedback();
                return Result<ProjectManagerProductEffect>::Ok(
                    ProjectManagerWorkspaceLaunchRequested{});
            } else if constexpr (std::is_same_v<Action, ProjectManagerCreateProject>) {
                if (context.workspaceTransition == nullptr) {
                    return Result<ProjectManagerProductEffect>::Err(
                        ErrorCode::InvalidData,
                        "Create project requires a validated workspace transition",
                        ErrorSubsystem::Editor);
                }
                InvalidateProjectScan();
                if (controller_.IndexState() == ProjectManagerIndexState::IndexError) {
                    RecordIndexRecoveryRequired();
                    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
                }
                if (action.templateId != "empty-project") {
                    RecordUnavailable(ProjectManagerExternalIntent{std::move(action)});
                    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
                }
                auto parentLocation = io::PathFromUtf8(action.parentLocation);
                if (parentLocation.IsErr()) {
                    RecordFailure("Create Project Failed", parentLocation.GetError());
                    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
                }
                auto created = controller_.CreateProject(std::move(action.projectName),
                                                         std::move(parentLocation).Unwrap());
                if (created.IsErr()) {
                    const auto& error = created.GetError();
                    if (error.Code() == ErrorCode::AlreadyExists) {
                        RecordFailure(
                            "Create Project Failed",
                            "That project folder already exists. Choose another name or location.",
                            error);
                    } else {
                        RecordFailure("Create Project Failed", error);
                    }
                    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
                }
                auto result = std::move(created).Unwrap();
                LogProjectManagerIndexWarning("Create project", result.indexWarning);
                auto requested = context.workspaceTransition->RequestWorkspace(
                    ProjectManagerWorkspaceLaunchRequest{
                        .projectId = result.project.id,
                        .canonicalProjectPath = result.project.projectPath,
                        .origin = ProjectManagerWorkspaceLaunchOrigin::ProjectCreation,
                    });
                if (requested.IsErr()) {
                    return Result<ProjectManagerProductEffect>::Err(
                        std::move(requested).TakeError());
                }
                ClearFeedback();
                return Result<ProjectManagerProductEffect>::Ok(
                    ProjectManagerWorkspaceLaunchRequested{});
            } else if constexpr (std::is_same_v<Action, ProjectManagerOpenProjectFolder>) {
                auto projectId = core::ParseProjectId(action.projectId);
                if (projectId.IsErr()) {
                    RecordFailure("Reveal Project Folder Failed", projectId.GetError());
                    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
                }
                auto projectRoot = controller_.ProjectRootForReveal(projectId.Unwrap());
                if (projectRoot.IsErr()) {
                    RecordFailure("Reveal Project Folder Failed", projectRoot.GetError());
                    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
                }
                auto revealed = platform::RevealPathInFileManager(projectRoot.Unwrap());
                if (revealed.IsErr()) {
                    RecordFailure("Reveal Project Folder Failed", revealed.GetError());
                    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
                }
                ClearFeedback();
                return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
            } else if constexpr (std::is_same_v<Action, ProjectManagerRemoveProject>) {
                InvalidateProjectScan();
                if (controller_.IndexState() == ProjectManagerIndexState::IndexError) {
                    RecordIndexRecoveryRequired();
                    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
                }
                auto projectId = core::ParseProjectId(action.projectId);
                if (projectId.IsErr()) {
                    RecordFailure("Remove Project Failed", projectId.GetError());
                    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
                }
                auto removed = controller_.RemoveRecent(projectId.Unwrap());
                if (removed.IsErr()) {
                    RecordFailure("Remove Project Failed", removed.GetError());
                    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
                }
                ClearFeedback();
                return RebuildContent();
            } else {
                RecordUnavailable(
                    ProjectManagerExternalIntent{std::forward<decltype(action)>(action)});
                return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
            }
        },
        std::move(intent));
}

auto ProjectManagerProductSession::BeginNativeDialog(ProjectManagerPendingDialogKind kind,
                                                     const ProjectManagerActionContext& context)
    -> Result<ProjectManagerProductEffect> {
    if (DecideProjectManagerDialogBegin(pendingDialog_.has_value()) ==
        ProjectManagerDialogBeginDecision::Busy) {
        RecordFeedback("Dialog Already Open", "Finish or cancel the current dialog first.", {});
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    if (context.ownerWindow == nullptr) {
        return Result<ProjectManagerProductEffect>::Err(
            ErrorCode::InvalidData, "ProjectManager native dialog requires an owner window",
            ErrorSubsystem::Editor);
    }

    const std::string_view initialLocationText =
        kind == ProjectManagerPendingDialogKind::BrowseNewProjectLocation
            ? context.newProjectLocation
            : context.defaultLocation;
    auto initialLocation = io::PathFromUtf8(initialLocationText);
    if (initialLocation.IsErr()) {
        RecordFailure("Project Dialog Failed", initialLocation.GetError());
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    const std::filesystem::path initialDirectory = std::move(initialLocation).Unwrap();
    Result<platform::NativeDialogOperation> operation = [&]() {
        switch (kind) {
        case ProjectManagerPendingDialogKind::ImportProject:
            return platform::BeginOpenFileDialog(
                BuildImportProjectDialogDesc(context.ownerWindow, initialDirectory));
        case ProjectManagerPendingDialogKind::ScanFolder:
            return platform::BeginSelectFolderDialog(
                BuildScanProjectFolderDialogDesc(context.ownerWindow, initialDirectory));
        case ProjectManagerPendingDialogKind::BrowseDefaultLocation:
            return platform::BeginSelectFolderDialog(
                BuildBrowseProjectLocationDialogDesc(context.ownerWindow, initialDirectory));
        case ProjectManagerPendingDialogKind::BrowseNewProjectLocation:
            return platform::BeginSelectFolderDialog(
                BuildBrowseProjectLocationDialogDesc(context.ownerWindow, initialDirectory));
        }
        return Result<platform::NativeDialogOperation>::Err(
            ErrorCode::InvalidData, "ProjectManager native dialog kind is invalid",
            ErrorSubsystem::Editor);
    }();
    if (operation.IsErr()) {
        RecordFailure("Project Dialog Failed", operation.GetError());
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    ClearFeedback();
    pendingDialog_ = PendingDialog{.kind = kind, .operation = std::move(operation).Unwrap()};
    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
}

auto ProjectManagerProductSession::HandleDialogResult(ProjectManagerPendingDialogKind kind,
                                                      platform::NativeDialogOperationResult result)
    -> Result<ProjectManagerProductEffect> {
    if (result.status == platform::NativeDialogOperationStatus::Pending) {
        if (result.path.has_value()) {
            return Result<ProjectManagerProductEffect>::Err(
                ErrorCode::InvalidData, "Pending ProjectManager dialog cannot contain a path",
                ErrorSubsystem::Editor);
        }
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    if (!result.path.has_value()) {
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    if (result.path->empty()) {
        return Result<ProjectManagerProductEffect>::Err(
            ErrorCode::InvalidPath, "Completed ProjectManager dialog selected an empty path",
            ErrorSubsystem::Editor);
    }
    return CompleteSelectedDialog(kind, std::move(*result.path));
}

auto ProjectManagerProductSession::AdvancePendingNativeDialog()
    -> Result<ProjectManagerProductEffect> {
    if (!pendingDialog_.has_value()) {
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    auto polled = pendingDialog_->operation.Poll();
    if (polled.IsErr()) {
        const auto error = polled.GetError();
        pendingDialog_.reset();
        RecordFailure("Project Dialog Failed", error);
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    if (polled.Unwrap().status == platform::NativeDialogOperationStatus::Pending) {
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    const auto kind = pendingDialog_->kind;
    pendingDialog_.reset();
    return HandleDialogResult(kind, std::move(polled).Unwrap());
}

auto ProjectManagerProductSession::HasPendingNativeDialog() const noexcept -> bool {
    return pendingDialog_.has_value();
}

bool ProjectManagerProductSession::HasActiveProjectScan() const noexcept {
    return scanPhase_ == ProjectManagerScanPhase::Scanning;
}

auto ProjectManagerProductSession::CancelProjectScan() -> Result<ProjectManagerProductEffect> {
    if (!HasActiveProjectScan()) {
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    InvalidateProjectScan();
    content_.SetLastScanSummary("Folder scan cancelled.");
    ClearFeedback();
    return Result<ProjectManagerProductEffect>::Ok(ProjectManagerContentChanged{});
}

void ProjectManagerProductSession::RequestProjectScanCancellation() noexcept {
    if (HasActiveProjectScan()) {
        InvalidateProjectScan();
    }
}

auto ProjectManagerProductSession::AdvanceProjectScan(jobs::JobSystem& jobs)
    -> Result<ProjectManagerProductEffect> {
    ProjectManagerProductEffect effect = std::monostate{};
    if (scanOperation_.IsRunning()) {
        const auto completedGeneration = runningScanGeneration_;
        auto completed = scanOperation_.Poll(jobs);
        if (completed.IsErr()) {
            runningScanGeneration_ = 0;
            if (completedGeneration == currentScanGeneration_) {
                scanPhase_ = ProjectManagerScanPhase::Failed;
                RecordFailure("Folder Scan Failed", completed.GetError());
                effect = ProjectManagerContentChanged{};
            } else {
                DUCT_LOG_ERROR_OBJECT(kLogCategory, completed.GetError());
            }
        } else if (completed.Unwrap().has_value()) {
            runningScanGeneration_ = 0;
            auto result = std::move(*completed.Unwrap());
            if (result.generation == currentScanGeneration_) {
                auto finalized = CompleteProjectScan(std::move(result));
                if (finalized.IsErr()) {
                    return finalized;
                }
                effect = std::move(finalized).Unwrap();
            }
        }
    }

    if (!scanOperation_.IsRunning() && pendingScan_.has_value()) {
        auto started = StartQueuedProjectScan(jobs);
        if (started.IsErr()) {
            return started;
        }
        if (!std::holds_alternative<std::monostate>(started.Unwrap())) {
            effect = std::move(started).Unwrap();
        }
    }
    return Result<ProjectManagerProductEffect>::Ok(std::move(effect));
}

void ProjectManagerProductSession::RecordOperationFailure(std::string title, const Error& error) {
    RecordFailure(std::move(title), error);
}

auto ProjectManagerProductSession::CompleteSelectedDialog(ProjectManagerPendingDialogKind kind,
                                                          std::filesystem::path path)
    -> Result<ProjectManagerProductEffect> {
    switch (kind) {
    case ProjectManagerPendingDialogKind::ImportProject: {
        InvalidateProjectScan();
        auto imported = controller_.ImportProjectPath(path);
        if (imported.IsErr()) {
            RecordFailure("Import Project Failed", imported.GetError());
            return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
        }
        const auto result = std::move(imported).Unwrap();
        LogProjectManagerIndexWarning("Import project", result.indexWarning);
        if (result.indexWarning.empty()) {
            ClearFeedback();
        } else {
            RecordFeedback("Project Was Not Added to Recent Projects",
                           "The selected project is valid, but Duct could not add it to Recent "
                           "Projects.",
                           result.indexWarning);
        }
        return RebuildContent();
    }
    case ProjectManagerPendingDialogKind::ScanFolder: {
        return QueueProjectScan(std::move(path));
    }
    case ProjectManagerPendingDialogKind::BrowseDefaultLocation:
        return Result<ProjectManagerProductEffect>::Ok(ProjectManagerLocationSelected{
            .target = ProjectManagerBrowseTarget::DefaultLocation,
            .path = std::move(path),
        });
    case ProjectManagerPendingDialogKind::BrowseNewProjectLocation:
        return Result<ProjectManagerProductEffect>::Ok(ProjectManagerLocationSelected{
            .target = ProjectManagerBrowseTarget::NewProjectLocation,
            .path = std::move(path),
        });
    }
    return Result<ProjectManagerProductEffect>::Err(ErrorCode::InvalidData,
                                                    "ProjectManager native dialog kind is invalid",
                                                    ErrorSubsystem::Editor);
}

auto ProjectManagerProductSession::QueueProjectScan(std::filesystem::path path)
    -> Result<ProjectManagerProductEffect> {
    scanOperation_.Cancel();
    const auto generation = NextScanGeneration();
    currentScanGeneration_ = generation;
    pendingScan_ = PendingScan{.generation = generation, .rootFolder = std::move(path)};
    scanPhase_ = ProjectManagerScanPhase::Scanning;
    content_.SetLastScanSummary("Scanning project folders...");
    ClearFeedback();
    return Result<ProjectManagerProductEffect>::Ok(ProjectManagerContentChanged{});
}

auto ProjectManagerProductSession::StartQueuedProjectScan(jobs::JobSystem& jobs)
    -> Result<ProjectManagerProductEffect> {
    if (!pendingScan_.has_value() || scanOperation_.IsRunning()) {
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    auto pending = std::move(*pendingScan_);
    pendingScan_.reset();
    auto request =
        controller_.PrepareProjectFolderScan(std::move(pending.rootFolder), pending.generation);
    if (request.IsErr()) {
        if (pending.generation == currentScanGeneration_) {
            scanPhase_ = ProjectManagerScanPhase::Failed;
            RecordFailure("Folder Scan Failed", request.GetError());
            return Result<ProjectManagerProductEffect>::Ok(ProjectManagerContentChanged{});
        }
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    auto started = scanOperation_.Start(jobs, std::move(request).Unwrap());
    if (started.IsErr()) {
        if (pending.generation == currentScanGeneration_) {
            scanPhase_ = ProjectManagerScanPhase::Failed;
            RecordFailure("Folder Scan Failed", started.GetError());
            return Result<ProjectManagerProductEffect>::Ok(ProjectManagerContentChanged{});
        }
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    runningScanGeneration_ = pending.generation;
    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
}

auto ProjectManagerProductSession::CompleteProjectScan(ProjectManagerScanWorkerResult result)
    -> Result<ProjectManagerProductEffect> {
    if (result.cancelled) {
        scanPhase_ = ProjectManagerScanPhase::Cancelled;
        content_.SetLastScanSummary("Folder scan cancelled.");
        ClearFeedback();
        return Result<ProjectManagerProductEffect>::Ok(ProjectManagerContentChanged{});
    }
    auto committed = controller_.CommitProjectFolderScan(std::move(result));
    if (committed.IsErr()) {
        scanPhase_ = ProjectManagerScanPhase::Failed;
        RecordFailure("Folder Scan Failed", committed.GetError());
        return Result<ProjectManagerProductEffect>::Ok(ProjectManagerContentChanged{});
    }

    scanPhase_ = ProjectManagerScanPhase::Completed;
    const auto report = std::move(committed).Unwrap();
    LogProjectManagerIndexWarning("Scan project folder", report.indexWarning);
    std::ostringstream summary;
    summary << report.importedProjects << " imported, " << report.failedProjects << " failed from "
            << report.scannedProjectFiles << " project files.";
    const std::string summaryText = summary.str();
    content_.SetLastScanSummary(summaryText);
    std::string detail = report.indexWarning;
    for (const auto& diagnostic : report.diagnostics) {
        if (!detail.empty()) {
            detail += '\n';
        }
        detail += diagnostic.projectPath.string();
        detail += ": ";
        detail += diagnostic.error.Message();
    }
    if (report.failedProjects == 0 && report.indexWarning.empty()) {
        ClearFeedback();
    } else {
        RecordFeedback("Folder Scan Completed with Issues", summaryText, std::move(detail));
    }
    return RebuildContent();
}

void ProjectManagerProductSession::InvalidateProjectScan() noexcept {
    scanOperation_.Cancel();
    pendingScan_.reset();
    currentScanGeneration_ = NextScanGeneration();
    scanPhase_ = ProjectManagerScanPhase::Cancelled;
}

auto ProjectManagerProductSession::NextScanGeneration() noexcept -> std::uint64_t {
    const auto generation = nextScanGeneration_;
    ++nextScanGeneration_;
    if (nextScanGeneration_ == 0) {
        nextScanGeneration_ = 1;
    }
    return generation == 0 ? NextScanGeneration() : generation;
}

auto ProjectManagerProductSession::RebuildContent() -> Result<ProjectManagerProductEffect> {
    auto rebuilt = content_.Rebuild(controller_);
    if (rebuilt.IsErr()) {
        return Result<ProjectManagerProductEffect>::Err(std::move(rebuilt).TakeError());
    }
    return Result<ProjectManagerProductEffect>::Ok(ProjectManagerContentChanged{});
}

void ProjectManagerProductSession::RecordFailure(std::string title, const Error& error) {
    RecordFailure(std::move(title), std::string(error.Message()), error);
}

void ProjectManagerProductSession::RecordFailure(std::string title, std::string summary,
                                                 const Error& error) {
    DUCT_LOG_ERROR_OBJECT(kLogCategory, error);
    feedbackTitle_ = std::move(title);
    feedbackSummary_ = std::move(summary);
    feedbackDetail_ = FormatUserErrorDetail(error);
    feedbackRecovery_ = ProjectManagerRecoveryAction::None;
}

void ProjectManagerProductSession::RecordFeedback(std::string title, std::string summary,
                                                  std::string detail) {
    feedbackTitle_ = std::move(title);
    feedbackSummary_ = std::move(summary);
    feedbackDetail_ = std::move(detail);
    feedbackRecovery_ = ProjectManagerRecoveryAction::None;
}

void ProjectManagerProductSession::RecordIndexRecoveryRequired() {
    RecordFeedback("Reset Recent List Required",
                   "Reset the unreadable recent projects list before using this action.",
                   controller_.LastError());
    feedbackRecovery_ = ProjectManagerRecoveryAction::ResetRecentProjects;
}

void ProjectManagerProductSession::ClearFeedback() {
    feedbackTitle_.clear();
    feedbackSummary_.clear();
    feedbackDetail_.clear();
    feedbackRecovery_ = ProjectManagerRecoveryAction::None;
}

void ProjectManagerProductSession::RecordUnavailable(ProjectManagerExternalIntent intent) {
    lastUnavailableIntent_ = std::move(intent);
    feedbackTitle_ = "Action Unavailable";
    feedbackSummary_ = "This Project Manager action is not available yet.";
    feedbackDetail_ =
        "The request was not executed because this action is not supported by the current "
        "Project Manager workflow.";
    feedbackRecovery_ = ProjectManagerRecoveryAction::None;
}

} // namespace duct::editor
