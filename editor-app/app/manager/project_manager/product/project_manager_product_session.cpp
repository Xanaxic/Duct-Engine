#include "project_manager_product_session.h"

#include <utility>

namespace duct::editor {

auto ProjectManagerProductSession::Create(std::filesystem::path indexPath)
    -> Result<ProjectManagerProductSession> {
    ProjectManagerProductSession session;
    auto initialized =
        session.controller_.Initialize(ProjectManagerDesc{.indexPath = std::move(indexPath)});
    if (initialized.IsErr()) {
        return Result<ProjectManagerProductSession>::Err(std::move(initialized).TakeError());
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
    }
    return Result<ProjectManagerProductSession>::Ok(std::move(session));
}

auto ProjectManagerProductSession::ContentView() -> ProjectManagerContentView {
    return content_.View();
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
