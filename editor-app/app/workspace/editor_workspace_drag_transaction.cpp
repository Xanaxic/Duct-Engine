#include "editor_workspace_drag_transaction.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

template <typename T> [[nodiscard]] auto InvalidState(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto ContainsHost(const EditorWorkspaceRuntimeState& state, EditorWorkspaceHostId id)
    -> bool {
    return std::ranges::any_of(state.hosts, [id](const auto& host) { return host.id == id; });
}

} // namespace

auto EditorWorkspaceMoveTransaction::Begin(EditorWorkspaceMoveRequest request) -> Result<void> {
    if (state_ != EditorWorkspaceMoveTransactionState::Idle) {
        return InvalidState<void>("Workspace move transaction has already started");
    }
    if (!request.workspace.IsValid() || !request.sourceHost.IsValid() ||
        !request.targetHost.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Workspace move transaction identifiers must be valid",
                                 ErrorSubsystem::Editor);
    }
    request_ = std::move(request);
    state_ = EditorWorkspaceMoveTransactionState::Dragging;
    return Result<void>::Ok();
}

auto EditorWorkspaceMoveTransaction::PrepareTarget(const EditorWorkspaceRuntimeState& state)
    -> Result<std::vector<EditorWorkspaceHostEffect>> {
    if (state_ != EditorWorkspaceMoveTransactionState::Dragging || !request_.has_value()) {
        return InvalidState<std::vector<EditorWorkspaceHostEffect>>(
            "Workspace move target can only be prepared while dragging");
    }

    if (ContainsHost(state, request_->targetHost)) {
        state_ = EditorWorkspaceMoveTransactionState::TargetPrepared;
        return Result<std::vector<EditorWorkspaceHostEffect>>::Ok({});
    }
    if (!request_->createTargetHost.has_value()) {
        return InvalidState<std::vector<EditorWorkspaceHostEffect>>(
            "Workspace move target host does not exist and has no creation request");
    }
    const auto& newHost = *request_->createTargetHost;
    if (newHost.id != request_->targetHost || newHost.primary || !newHost.orderedTabs.empty() ||
        newHost.activeTab.has_value()) {
        return Result<std::vector<EditorWorkspaceHostEffect>>::Err(
            ErrorCode::InvalidData,
            "Workspace move target creation must describe the requested empty auxiliary host",
            ErrorSubsystem::Editor);
    }
    if (targetCreationRequested_) {
        return Result<std::vector<EditorWorkspaceHostEffect>>::Ok({});
    }

    targetCreationRequested_ = true;
    std::vector<EditorWorkspaceHostEffect> effects;
    effects.emplace_back(EditorCreateWorkspaceHostEffect{.host = newHost});
    return Result<std::vector<EditorWorkspaceHostEffect>>::Ok(std::move(effects));
}

auto EditorWorkspaceMoveTransaction::ConfirmTargetPrepared(const EditorWorkspaceRuntimeState& state)
    -> Result<void> {
    if (state_ != EditorWorkspaceMoveTransactionState::Dragging || !request_.has_value()) {
        return InvalidState<void>(
            "Workspace move target confirmation requires an active drag transaction");
    }
    if (!targetCreationRequested_) {
        return InvalidState<void>("Workspace move target creation was not requested");
    }
    if (!ContainsHost(state, request_->targetHost)) {
        return InvalidState<void>("Workspace move target host creation has not succeeded");
    }
    state_ = EditorWorkspaceMoveTransactionState::TargetPrepared;
    return Result<void>::Ok();
}

auto EditorWorkspaceMoveTransaction::Commit(const EditorWorkspaceRuntimeState& state)
    -> Result<EditorWorkspaceHostReduction> {
    if (state_ != EditorWorkspaceMoveTransactionState::TargetPrepared || !request_.has_value()) {
        return InvalidState<EditorWorkspaceHostReduction>(
            "Workspace move can only commit after its target is prepared");
    }

    auto reduced = ReduceEditorWorkspaceHostAction(state, *request_);
    if (reduced.IsErr()) {
        return reduced;
    }
    state_ = EditorWorkspaceMoveTransactionState::Committed;
    return reduced;
}

auto EditorWorkspaceMoveTransaction::Cancel() -> Result<void> {
    if (state_ != EditorWorkspaceMoveTransactionState::Dragging &&
        state_ != EditorWorkspaceMoveTransactionState::TargetPrepared) {
        return InvalidState<void>("Only an active workspace move transaction can be canceled");
    }
    state_ = EditorWorkspaceMoveTransactionState::Canceled;
    return Result<void>::Ok();
}

auto EditorWorkspaceMoveTransaction::MarkFailed() -> Result<void> {
    if (state_ != EditorWorkspaceMoveTransactionState::Dragging &&
        state_ != EditorWorkspaceMoveTransactionState::TargetPrepared) {
        return InvalidState<void>("Only an active workspace move transaction can fail");
    }
    state_ = EditorWorkspaceMoveTransactionState::Failed;
    return Result<void>::Ok();
}

} // namespace duct::editor
