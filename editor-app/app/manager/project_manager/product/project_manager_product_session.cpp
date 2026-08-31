#include "project_manager_product_session.h"

#include "editor-app/app/bootstrap/editor_app.h"

#include "engine/core/log/log.h"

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
            if constexpr (std::is_same_v<Action, ProjectManagerDismissOperationFeedback>) {
                ClearFeedback();
                return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
            } else if constexpr (std::is_same_v<Action, ProjectManagerRequestResetRecentIndex> ||
                                 std::is_same_v<Action, ProjectManagerRequestImportProject> ||
                                 std::is_same_v<Action, ProjectManagerRequestScanFolder> ||
                                 std::is_same_v<Action, ProjectManagerRequestCancelScan> ||
                                 std::is_same_v<Action, ProjectManagerBrowseProjectLocation> ||
                                 std::is_same_v<Action, ProjectManagerOpenProject> ||
                                 std::is_same_v<Action, ProjectManagerCreateProject> ||
                                 std::is_same_v<Action, ProjectManagerOpenProjectFolder> ||
                                 std::is_same_v<Action, ProjectManagerRemoveProject>) {
                return HandleIntent(std::forward<decltype(action)>(action), context);
            } else {
                RecordUnavailable();
                return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
            }
        },
        std::move(intent));
}

void ProjectManagerProductSession::RecordOperationFailure(std::string title, const Error& error) {
    RecordFailure(std::move(title), error);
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

void ProjectManagerProductSession::RecordUnavailable() {
    feedbackTitle_ = "Action Unavailable";
    feedbackSummary_ = "This Project Manager action is not available yet.";
    feedbackDetail_ =
        "The request was not executed because this action is not supported by the current "
        "Project Manager workflow.";
    feedbackRecovery_ = ProjectManagerRecoveryAction::None;
}

} // namespace duct::editor
