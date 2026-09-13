#include "project_manager_product_session.h"

#include "editor-app/app/bootstrap/editor_app.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"

#include <cstddef>
#include <filesystem>
#include <sstream>
#include <type_traits>
#include <utility>

namespace duct::editor::project_manager {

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

auto DecideDialogBegin(bool hasPending) noexcept -> DialogBeginDecision {
    return hasPending ? DialogBeginDecision::Busy : DialogBeginDecision::Start;
}

auto ApplyProjectManagerWorkspaceLaunchRecovery(Controller& controller,
                                                ProjectManagerWorkspaceLaunchRecovery recovery)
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

auto ProductSession::Create(std::filesystem::path indexPath,
                            std::optional<ProjectManagerWorkspaceLaunchRecovery> workspaceRecovery)
    -> Result<ProductSession> {
    ProductSession session;
    auto initialized = session.controller_.Initialize(Desc{.indexPath = std::move(indexPath)});
    if (initialized.IsErr()) {
        return Result<ProductSession>::Err(std::move(initialized).TakeError());
    }
    std::optional<Error> recoveryUpdateFailure;
    if (workspaceRecovery.has_value()) {
        auto applied = ApplyProjectManagerWorkspaceLaunchRecovery(session.controller_,
                                                                  std::move(*workspaceRecovery));
        if (applied.IsErr()) {
            recoveryUpdateFailure = std::move(applied).TakeError();
        }
    }
    DUCT_TRY(session.content_.Rebuild(session.controller_));
    if (session.controller_.IndexState() == IndexState::IndexError) {
        session.feedbackTitle_ = "Recent Projects List Is Unavailable";
        session.feedbackSummary_ = "Duct couldn't read the recent projects list.";
        session.feedbackDetail_ = session.controller_.LastError();
        if (!session.feedbackDetail_.empty()) {
            session.feedbackDetail_ += "\n";
        }
        session.feedbackDetail_ += session.controller_.IndexPath().string();
        session.feedbackRecovery_ = RecoveryAction::ResetRecentProjects;
    } else if (recoveryUpdateFailure.has_value()) {
        session.RecordFailure("Recent Project State Not Updated", *recoveryUpdateFailure);
    }
    return Result<ProductSession>::Ok(std::move(session));
}

auto ProductSession::ContentView() -> project_manager::ContentView {
    auto content = content_.View();
    const bool workspaceLaunchAvailable = controller_.IndexState() != IndexState::IndexError;
    content.capabilities.openProject = workspaceLaunchAvailable;
    content.capabilities.createProject = workspaceLaunchAvailable;
    content.scanInProgress = scanPhase_ == ScanPhase::Scanning;
    return content;
}

auto ProductSession::IndexState() const noexcept -> project_manager::IndexState {
    return controller_.IndexState();
}

auto ProductSession::OperationFeedbackView() const
    -> std::optional<project_manager::OperationFeedbackView> {
    if (feedbackSummary_.empty()) {
        return std::nullopt;
    }
    return project_manager::OperationFeedbackView{
        .title = feedbackTitle_,
        .summary = feedbackSummary_,
        .detail = feedbackDetail_,
        .recovery = feedbackRecovery_,
    };
}

auto ProductSession::HandleFinalizedIntent(ExternalIntent intent, const ActionContext& context)
    -> Result<ProductEffect> {
    return std::visit(
        [this, &context](auto&& action) -> Result<ProductEffect> {
            using Action = std::remove_cvref_t<decltype(action)>;
            if constexpr (std::is_same_v<Action, DismissOperationFeedback>) {
                ClearFeedback();
                return Result<ProductEffect>::Ok(std::monostate{});
            } else if constexpr (std::is_same_v<Action, RequestResetRecentIndex> ||
                                 std::is_same_v<Action, RequestImportProject> ||
                                 std::is_same_v<Action, RequestScanFolder> ||
                                 std::is_same_v<Action, RequestCancelScan> ||
                                 std::is_same_v<Action, BrowseProjectLocation> ||
                                 std::is_same_v<Action, OpenProject> ||
                                 std::is_same_v<Action, CreateProject> ||
                                 std::is_same_v<Action, OpenProjectFolder> ||
                                 std::is_same_v<Action, RemoveProject>) {
                return HandleIntent(std::forward<decltype(action)>(action), context);
            } else {
                RecordUnavailable();
                return Result<ProductEffect>::Ok(std::monostate{});
            }
        },
        std::move(intent));
}

void ProductSession::RecordOperationFailure(std::string title, const Error& error) {
    RecordFailure(std::move(title), error);
}

auto ProductSession::RebuildContent() -> Result<ProductEffect> {
    DUCT_TRY(content_.Rebuild(controller_));
    return Result<ProductEffect>::Ok(ContentChanged{});
}

void ProductSession::RecordFailure(std::string title, const Error& error) {
    RecordFailure(std::move(title), std::string(error.Message()), error);
}

void ProductSession::RecordFailure(std::string title, std::string summary, const Error& error) {
    DUCT_LOG_ERROR_OBJECT(kLogCategory, error);
    feedbackTitle_ = std::move(title);
    feedbackSummary_ = std::move(summary);
    feedbackDetail_ = FormatUserErrorDetail(error);
    feedbackRecovery_ = RecoveryAction::None;
}

void ProductSession::RecordFeedback(std::string title, std::string summary, std::string detail) {
    feedbackTitle_ = std::move(title);
    feedbackSummary_ = std::move(summary);
    feedbackDetail_ = std::move(detail);
    feedbackRecovery_ = RecoveryAction::None;
}

void ProductSession::RecordIndexRecoveryRequired() {
    RecordFeedback("Reset Recent List Required",
                   "Reset the unreadable recent projects list before using this action.",
                   controller_.LastError());
    feedbackRecovery_ = RecoveryAction::ResetRecentProjects;
}

void ProductSession::ClearFeedback() {
    feedbackTitle_.clear();
    feedbackSummary_.clear();
    feedbackDetail_.clear();
    feedbackRecovery_ = RecoveryAction::None;
}

void ProductSession::RecordUnavailable() {
    feedbackTitle_ = "Action Unavailable";
    feedbackSummary_ = "This Project Manager action is not available yet.";
    feedbackDetail_ =
        "The request was not executed because this action is not supported by the current "
        "Project Manager workflow.";
    feedbackRecovery_ = RecoveryAction::None;
}

} // namespace duct::editor::project_manager
