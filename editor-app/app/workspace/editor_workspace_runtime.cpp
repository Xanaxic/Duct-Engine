#include "editor_workspace_runtime.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <string>
#include <unordered_set>
#include <utility>

namespace duct::editor {

namespace {

template <typename T> [[nodiscard]] auto InvalidData(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

template <typename T> [[nodiscard]] auto InvalidState(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto FindHost(EditorWorkspaceRuntimeState& state, EditorWorkspaceHostId id)
    -> EditorWorkspaceHostState* {
    const auto found = std::find_if(state.hosts.begin(), state.hosts.end(),
                                    [id](const auto& host) { return host.id == id; });
    return found == state.hosts.end() ? nullptr : &*found;
}

[[nodiscard]] auto FindHost(const EditorWorkspaceRuntimeState& state, EditorWorkspaceHostId id)
    -> const EditorWorkspaceHostState* {
    const auto found = std::find_if(state.hosts.begin(), state.hosts.end(),
                                    [id](const auto& host) { return host.id == id; });
    return found == state.hosts.end() ? nullptr : &*found;
}

[[nodiscard]] auto PrimaryHost(EditorWorkspaceRuntimeState& state) -> EditorWorkspaceHostState* {
    const auto found = std::find_if(state.hosts.begin(), state.hosts.end(),
                                    [](const auto& host) { return host.primary; });
    return found == state.hosts.end() ? nullptr : &*found;
}

[[nodiscard]] auto WorkspaceHost(const EditorWorkspaceRuntimeState& state,
                                 EditorWorkspaceInstanceId workspace)
    -> const EditorWorkspaceHostState* {
    const auto found = std::find_if(state.hosts.begin(), state.hosts.end(), [&](const auto& host) {
        return std::ranges::find(host.orderedTabs, workspace) != host.orderedTabs.end();
    });
    return found == state.hosts.end() ? nullptr : &*found;
}

void AppendEffects(std::vector<EditorWorkspaceHostEffect>& target,
                   std::vector<EditorWorkspaceHostEffect> source) {
    target.insert(target.end(), std::make_move_iterator(source.begin()),
                  std::make_move_iterator(source.end()));
}

} // namespace

auto EditorWorkspaceRuntime::Create(EditorWorkspaceRuntimeState initialState)
    -> Result<EditorWorkspaceRuntime> {
    auto valid = ValidateEditorWorkspaceRuntimeState(initialState);
    if (valid.IsErr()) {
        return Result<EditorWorkspaceRuntime>::Err(std::move(valid).TakeError());
    }
    return Result<EditorWorkspaceRuntime>::Ok(EditorWorkspaceRuntime(std::move(initialState)));
}

auto EditorWorkspaceRuntime::Activate(EditorWorkspaceHostId host,
                                      EditorWorkspaceInstanceId workspace)
    -> Result<EditorWorkspaceRuntimeMutation> {
    if (dragState_ != EditorWorkspaceDragSessionState::Idle) {
        return InvalidState<EditorWorkspaceRuntimeMutation>(
            "Workspace activation is blocked during a drag transaction");
    }
    auto* target = FindHost(state_, host);
    if (target == nullptr || !workspace.IsValid() ||
        std::ranges::find(target->orderedTabs, workspace) == target->orderedTabs.end()) {
        return InvalidData<EditorWorkspaceRuntimeMutation>(
            "Workspace activation requires a member of the requested host");
    }
    target->activeTab = workspace;
    return Result<EditorWorkspaceRuntimeMutation>::Ok({
        .effects = {EditorFocusWorkspaceHostEffect{.host = target->id,
                                                   .windowHost = target->windowHost},
                    EditorPersistWorkspaceLayoutEffect{}},
    });
}

auto EditorWorkspaceRuntime::BeginDrag(EditorWorkspaceDragPayload payload) -> Result<void> {
    if (dragState_ != EditorWorkspaceDragSessionState::Idle) {
        return InvalidState<void>("A workspace drag session is already active");
    }
    const auto* source = FindHost(state_, payload.sourceHost);
    if (!payload.workspace.IsValid() || source == nullptr ||
        std::ranges::find(source->orderedTabs, payload.workspace) == source->orderedTabs.end()) {
        return InvalidData<void>("Workspace drag payload does not identify a source member");
    }
    dragPayload_ = payload;
    dragState_ = EditorWorkspaceDragSessionState::Dragging;
    return Result<void>::Ok();
}

auto EditorWorkspaceRuntime::DropOnExistingHost(EditorWorkspaceHostId targetHost,
                                                std::size_t targetIndex)
    -> Result<EditorWorkspaceRuntimeMutation> {
    if (dragState_ != EditorWorkspaceDragSessionState::Dragging || !dragPayload_.has_value() ||
        FindHost(state_, targetHost) == nullptr) {
        return InvalidState<EditorWorkspaceRuntimeMutation>(
            "Workspace drop requires an active drag and existing target host");
    }
    auto begun = transaction_.Begin(EditorWorkspaceMoveRequest{
        .workspace = dragPayload_->workspace,
        .sourceHost = dragPayload_->sourceHost,
        .targetHost = targetHost,
        .targetIndex = targetIndex,
    });
    if (begun.IsErr()) {
        return Result<EditorWorkspaceRuntimeMutation>::Err(std::move(begun).TakeError());
    }
    auto prepared = transaction_.PrepareTarget(state_);
    if (prepared.IsErr()) {
        transaction_ = EditorWorkspaceMoveTransaction{};
        return Result<EditorWorkspaceRuntimeMutation>::Err(std::move(prepared).TakeError());
    }
    if (!prepared.Unwrap().empty()) {
        transaction_ = EditorWorkspaceMoveTransaction{};
        return InvalidState<EditorWorkspaceRuntimeMutation>(
            "Existing workspace target unexpectedly requested host creation");
    }
    auto committed = transaction_.Commit(state_);
    if (committed.IsErr()) {
        transaction_ = EditorWorkspaceMoveTransaction{};
        return Result<EditorWorkspaceRuntimeMutation>::Err(std::move(committed).TakeError());
    }
    auto reduction = std::move(committed).Unwrap();
    state_ = std::move(reduction.next);
    EditorWorkspaceRuntimeMutation mutation{.effects = std::move(reduction.effects)};
    ResetDrag();
    return Result<EditorWorkspaceRuntimeMutation>::Ok(std::move(mutation));
}

auto EditorWorkspaceRuntime::PrepareNewHost(EditorWorkspaceHostState newHost,
                                            std::size_t targetIndex)
    -> Result<EditorWorkspaceRuntimeMutation> {
    if (dragState_ != EditorWorkspaceDragSessionState::Dragging || !dragPayload_.has_value()) {
        return InvalidState<EditorWorkspaceRuntimeMutation>(
            "Workspace detach requires an active drag session");
    }
    EditorWorkspaceRuntimeState candidate = state_;
    candidate.hosts.push_back(newHost);
    auto validTarget = ValidateEditorWorkspaceRuntimeState(candidate);
    if (validTarget.IsErr() || targetIndex != 0) {
        return InvalidData<EditorWorkspaceRuntimeMutation>(
            "Workspace detach requires a unique empty auxiliary target at index zero");
    }
    auto begun = transaction_.Begin(EditorWorkspaceMoveRequest{
        .workspace = dragPayload_->workspace,
        .sourceHost = dragPayload_->sourceHost,
        .targetHost = newHost.id,
        .targetIndex = targetIndex,
        .createTargetHost = newHost,
    });
    if (begun.IsErr()) {
        return Result<EditorWorkspaceRuntimeMutation>::Err(std::move(begun).TakeError());
    }
    auto prepared = transaction_.PrepareTarget(state_);
    if (prepared.IsErr()) {
        transaction_ = EditorWorkspaceMoveTransaction{};
        return Result<EditorWorkspaceRuntimeMutation>::Err(std::move(prepared).TakeError());
    }
    if (prepared.Unwrap().size() != 1 ||
        !std::holds_alternative<EditorCreateWorkspaceHostEffect>(prepared.Unwrap().front())) {
        transaction_ = EditorWorkspaceMoveTransaction{};
        return InvalidState<EditorWorkspaceRuntimeMutation>(
            "Workspace detach did not produce exactly one host creation effect");
    }
    preparedHost_ = std::move(newHost);
    preparedTargetIndex_ = targetIndex;
    dragState_ = EditorWorkspaceDragSessionState::AwaitingTargetHostCreation;
    return Result<EditorWorkspaceRuntimeMutation>::Ok({.effects = std::move(prepared).Unwrap()});
}

auto EditorWorkspaceRuntime::ConfirmPreparedHostCreated()
    -> Result<EditorWorkspaceRuntimeMutation> {
    if (dragState_ != EditorWorkspaceDragSessionState::AwaitingTargetHostCreation ||
        !dragPayload_.has_value() || !preparedHost_.has_value() ||
        !preparedTargetIndex_.has_value()) {
        return InvalidState<EditorWorkspaceRuntimeMutation>(
            "Workspace host creation confirmation has no prepared detach");
    }
    EditorWorkspaceRuntimeState candidate = state_;
    candidate.hosts.push_back(*preparedHost_);
    auto candidateValid = ValidateEditorWorkspaceRuntimeState(candidate);
    if (candidateValid.IsErr()) {
        return Result<EditorWorkspaceRuntimeMutation>::Err(std::move(candidateValid).TakeError());
    }
    auto confirmed = transaction_.ConfirmTargetPrepared(candidate);
    if (confirmed.IsErr()) {
        return Result<EditorWorkspaceRuntimeMutation>::Err(std::move(confirmed).TakeError());
    }
    auto committed = transaction_.Commit(candidate);
    if (committed.IsErr()) {
        return Result<EditorWorkspaceRuntimeMutation>::Err(std::move(committed).TakeError());
    }
    auto reduction = std::move(committed).Unwrap();
    state_ = std::move(reduction.next);
    EditorWorkspaceRuntimeMutation mutation{.effects = std::move(reduction.effects)};
    ResetDrag();
    return Result<EditorWorkspaceRuntimeMutation>::Ok(std::move(mutation));
}

auto EditorWorkspaceRuntime::RejectPreparedHostCreation() -> Result<void> {
    if (dragState_ != EditorWorkspaceDragSessionState::AwaitingTargetHostCreation) {
        return InvalidState<void>("No prepared workspace host creation can be rejected");
    }
    auto failed = transaction_.MarkFailed();
    if (failed.IsErr()) {
        return failed;
    }
    ResetDrag();
    return Result<void>::Ok();
}

auto EditorWorkspaceRuntime::AbortPreparedHostAfterCreation()
    -> Result<EditorWorkspaceRuntimeMutation> {
    if (dragState_ != EditorWorkspaceDragSessionState::AwaitingTargetHostCreation ||
        !preparedHost_.has_value()) {
        return InvalidState<EditorWorkspaceRuntimeMutation>(
            "No prepared workspace host can be aborted after creation");
    }
    const auto host = *preparedHost_;
    auto canceled = transaction_.Cancel();
    if (canceled.IsErr()) {
        return Result<EditorWorkspaceRuntimeMutation>::Err(std::move(canceled).TakeError());
    }
    ResetDrag();
    return Result<EditorWorkspaceRuntimeMutation>::Ok({
        .effects = {EditorDestroyWorkspaceHostEffect{.host = host.id,
                                                     .windowHost = host.windowHost}},
    });
}

auto EditorWorkspaceRuntime::CancelDrag() -> Result<void> {
    if (dragState_ != EditorWorkspaceDragSessionState::Dragging) {
        return InvalidState<void>("Only an unprepared workspace drag can be canceled directly");
    }
    ResetDrag();
    return Result<void>::Ok();
}

auto EditorWorkspaceRuntime::CloseAuxiliaryHost(EditorWorkspaceHostId host)
    -> Result<EditorWorkspaceRuntimeMutation> {
    if (dragState_ != EditorWorkspaceDragSessionState::Idle) {
        return InvalidState<EditorWorkspaceRuntimeMutation>(
            "Workspace host close is blocked during a drag transaction");
    }
    auto reduced =
        ReduceEditorWorkspaceHostAction(state_, EditorCloseWorkspaceHostRequest{.host = host});
    if (reduced.IsErr()) {
        return Result<EditorWorkspaceRuntimeMutation>::Err(std::move(reduced).TakeError());
    }
    auto reduction = std::move(reduced).Unwrap();
    state_ = std::move(reduction.next);
    return Result<EditorWorkspaceRuntimeMutation>::Ok({.effects = std::move(reduction.effects)});
}

auto EditorWorkspaceRuntime::ReturnWorkspaceToPrimary(EditorWorkspaceInstanceId workspace)
    -> Result<EditorWorkspaceRuntimeMutation> {
    if (dragState_ != EditorWorkspaceDragSessionState::Idle) {
        return InvalidState<EditorWorkspaceRuntimeMutation>(
            "Workspace return is blocked during a drag transaction");
    }
    const auto* source = WorkspaceHost(state_, workspace);
    auto* primary = PrimaryHost(state_);
    if (!workspace.IsValid() || source == nullptr || primary == nullptr) {
        return InvalidData<EditorWorkspaceRuntimeMutation>(
            "Workspace return requires an existing workspace and primary host");
    }
    if (source->primary) {
        return Activate(primary->id, workspace);
    }
    const auto sourceId = source->id;
    const auto primaryId = primary->id;
    auto begun = BeginDrag({.workspace = workspace, .sourceHost = sourceId});
    if (begun.IsErr()) {
        return Result<EditorWorkspaceRuntimeMutation>::Err(std::move(begun).TakeError());
    }
    auto dropped = DropOnExistingHost(primaryId, primary->orderedTabs.size());
    if (dropped.IsErr() && dragState_ == EditorWorkspaceDragSessionState::Dragging) {
        ResetDrag();
    }
    return dropped;
}

auto EditorWorkspaceRuntime::ReturnAllWorkspacesToPrimary()
    -> Result<EditorWorkspaceRuntimeMutation> {
    if (dragState_ != EditorWorkspaceDragSessionState::Idle) {
        return InvalidState<EditorWorkspaceRuntimeMutation>(
            "Workspace return-all is blocked during a drag transaction");
    }
    EditorWorkspaceRuntimeState candidate = state_;
    std::vector<EditorWorkspaceHostId> auxiliary;
    for (const auto& host : candidate.hosts) {
        if (!host.primary) {
            auxiliary.push_back(host.id);
        }
    }
    EditorWorkspaceRuntimeMutation mutation{};
    for (const auto host : auxiliary) {
        auto reduced = ReduceEditorWorkspaceHostAction(
            candidate, EditorCloseWorkspaceHostRequest{.host = host});
        if (reduced.IsErr()) {
            return Result<EditorWorkspaceRuntimeMutation>::Err(std::move(reduced).TakeError());
        }
        auto reduction = std::move(reduced).Unwrap();
        candidate = std::move(reduction.next);
        AppendEffects(mutation.effects, std::move(reduction.effects));
    }
    state_ = std::move(candidate);
    return Result<EditorWorkspaceRuntimeMutation>::Ok(std::move(mutation));
}

auto EditorWorkspaceRuntime::RestoreWorkspacesToPrimary(
    std::span<const EditorWorkspaceInstanceId> orderedWorkspaces)
    -> Result<EditorWorkspaceRuntimeMutation> {
    if (dragState_ != EditorWorkspaceDragSessionState::Idle || orderedWorkspaces.empty()) {
        return InvalidState<EditorWorkspaceRuntimeMutation>(
            "Workspace restore requires idle runtime and a non-empty ordered set");
    }
    std::unordered_set<EditorWorkspaceInstanceId> unique;
    for (const auto workspace : orderedWorkspaces) {
        if (!workspace.IsValid() || !unique.insert(workspace).second) {
            return InvalidData<EditorWorkspaceRuntimeMutation>(
                "Workspace restore order requires unique valid identities");
        }
    }
    EditorWorkspaceRuntimeState candidate = state_;
    auto* initialPrimary = PrimaryHost(candidate);
    if (initialPrimary == nullptr) {
        return InvalidState<EditorWorkspaceRuntimeMutation>(
            "Workspace restore requires the primary host");
    }
    const auto restoredActive =
        initialPrimary->orderedTabs.empty()
            ? std::optional<EditorWorkspaceInstanceId>{orderedWorkspaces.front()}
            : initialPrimary->activeTab;
    EditorWorkspaceRuntimeMutation mutation{};
    for (const auto workspace : orderedWorkspaces) {
        const auto* source = WorkspaceHost(candidate, workspace);
        auto* primary = PrimaryHost(candidate);
        if (primary == nullptr) {
            return InvalidState<EditorWorkspaceRuntimeMutation>(
                "Workspace restore lost the primary host");
        }
        if (source == nullptr) {
            const bool wasEmpty = primary->orderedTabs.empty();
            primary->orderedTabs.push_back(workspace);
            if (wasEmpty) {
                primary->activeTab = workspace;
            }
            continue;
        }
        if (source->primary) {
            continue;
        }
        const auto sourceId = source->id;
        const auto primaryId = primary->id;
        auto reduced = ReduceEditorWorkspaceHostAction(
            candidate, EditorWorkspaceMoveRequest{.workspace = workspace,
                                                  .sourceHost = sourceId,
                                                  .targetHost = primaryId,
                                                  .targetIndex = primary->orderedTabs.size()});
        if (reduced.IsErr()) {
            return Result<EditorWorkspaceRuntimeMutation>::Err(std::move(reduced).TakeError());
        }
        auto reduction = std::move(reduced).Unwrap();
        candidate = std::move(reduction.next);
        AppendEffects(mutation.effects, std::move(reduction.effects));
    }
    auto* primary = PrimaryHost(candidate);
    primary->activeTab = restoredActive;
    auto valid = ValidateEditorWorkspaceRuntimeState(candidate);
    if (valid.IsErr()) {
        return Result<EditorWorkspaceRuntimeMutation>::Err(std::move(valid).TakeError());
    }
    mutation.effects.emplace_back(EditorFocusWorkspaceHostEffect{
        .host = primary->id,
        .windowHost = primary->windowHost,
    });
    mutation.effects.emplace_back(EditorPersistWorkspaceLayoutEffect{});
    state_ = std::move(candidate);
    return Result<EditorWorkspaceRuntimeMutation>::Ok(std::move(mutation));
}

void EditorWorkspaceRuntime::ResetDrag() noexcept {
    dragState_ = EditorWorkspaceDragSessionState::Idle;
    dragPayload_.reset();
    preparedHost_.reset();
    preparedTargetIndex_.reset();
    transaction_ = EditorWorkspaceMoveTransaction{};
}

} // namespace duct::editor
