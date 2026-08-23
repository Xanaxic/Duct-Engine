#include "editor_workspace_layout_ops.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <functional>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

template <typename Value>
[[nodiscard]] auto InvalidLayoutOperation(std::string message) -> Result<Value> {
    return Result<Value>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

} // namespace

auto EditorWorkspaceNodeArena::ResolveNode(EditorWorkspaceNodeId id)
    -> Result<std::reference_wrapper<EditorWorkspaceNode>> {
    if (!id.IsValid() || static_cast<std::size_t>(id.Value()) > nodes_.size()) {
        return InvalidLayoutOperation<std::reference_wrapper<EditorWorkspaceNode>>(
            "Workspace layout operation references an unknown node");
    }
    return Result<std::reference_wrapper<EditorWorkspaceNode>>::Ok(
        std::ref(nodes_[static_cast<std::size_t>(id.Value() - 1U)]));
}

auto ActivateEditorWorkspacePaneTab(EditorWorkspaceLayout& layout, EditorWorkspaceNodeId paneGroup,
                                    const EditorPaneStableKey& pane) -> Result<void> {
    auto nodeResult = layout.nodes.ResolveNode(paneGroup);
    if (nodeResult.IsErr()) {
        return Result<void>::Err(std::move(nodeResult).TakeError());
    }
    auto* group = std::get_if<EditorWorkspacePaneGroup>(&nodeResult.Unwrap().get().content);
    if (group == nullptr) {
        return InvalidLayoutOperation<void>(
            "Pane tab activation target must be a workspace pane group");
    }
    if (std::ranges::find(group->tabs, pane) == group->tabs.end()) {
        return InvalidLayoutOperation<void>(
            "Pane tab activation requires a pane contained by the target group");
    }
    group->activePane = pane;
    return Result<void>::Ok();
}

auto MoveEditorWorkspacePaneTab(EditorWorkspaceLayout& layout, EditorWorkspaceNodeId paneGroup,
                                const EditorPaneStableKey& pane, std::size_t destinationIndex)
    -> Result<void> {
    auto nodeResult = layout.nodes.ResolveNode(paneGroup);
    if (nodeResult.IsErr()) {
        return Result<void>::Err(std::move(nodeResult).TakeError());
    }
    auto* group = std::get_if<EditorWorkspacePaneGroup>(&nodeResult.Unwrap().get().content);
    if (group == nullptr) {
        return InvalidLayoutOperation<void>(
            "Pane tab movement target must be a workspace pane group");
    }
    if (destinationIndex >= group->tabs.size()) {
        return InvalidLayoutOperation<void>(
            "Pane tab destination index is outside the target group");
    }
    const auto source = std::ranges::find(group->tabs, pane);
    if (source == group->tabs.end()) {
        return InvalidLayoutOperation<void>(
            "Pane tab movement requires a pane contained by the target group");
    }

    const auto sourceIndex = static_cast<std::size_t>(source - group->tabs.begin());
    if (sourceIndex < destinationIndex) {
        std::rotate(source, source + 1, group->tabs.begin() + destinationIndex + 1U);
    } else if (sourceIndex > destinationIndex) {
        std::rotate(group->tabs.begin() + destinationIndex, source, source + 1);
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
