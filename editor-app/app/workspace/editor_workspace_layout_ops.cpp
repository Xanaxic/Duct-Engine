#include "editor_workspace_layout_ops.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

template <typename Value>
[[nodiscard]] auto InvalidLayoutOperation(std::string message) -> Result<Value> {
    return Result<Value>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

enum class WorkspaceNodeAttachmentKind : std::uint8_t {
    FloatingRoot,
    FirstChild,
    SecondChild,
};

struct WorkspaceNodeAttachment {
    WorkspaceNodeAttachmentKind kind = WorkspaceNodeAttachmentKind::FloatingRoot;
    EditorWorkspaceNodeId parent;
    std::size_t floatingRootIndex = 0;
};

[[nodiscard]] auto FindUniqueWorkspaceNodeAttachment(const EditorWorkspaceLayout& layout,
                                                     EditorWorkspaceNodeId node)
    -> Result<WorkspaceNodeAttachment> {
    if (layout.primaryRoot == node) {
        return InvalidLayoutOperation<WorkspaceNodeAttachment>(
            "Pane tab split source cannot be the workspace primary root");
    }

    std::optional<WorkspaceNodeAttachment> attachment;
    bool hasMultipleAttachments = false;
    const auto record = [&](WorkspaceNodeAttachment candidate) {
        if (attachment.has_value()) {
            hasMultipleAttachments = true;
            return;
        }
        attachment = candidate;
    };

    for (std::size_t index = 0; index < layout.floatingRoots.size(); ++index) {
        if (layout.floatingRoots[index] != node) {
            continue;
        }
        record({.kind = WorkspaceNodeAttachmentKind::FloatingRoot, .floatingRootIndex = index});
    }
    for (const auto& candidate : layout.nodes.Nodes()) {
        const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&candidate.content);
        if (split == nullptr) {
            continue;
        }
        if (split->first == node) {
            record({.kind = WorkspaceNodeAttachmentKind::FirstChild, .parent = candidate.id});
        }
        if (split->second == node) {
            record({.kind = WorkspaceNodeAttachmentKind::SecondChild, .parent = candidate.id});
        }
    }
    if (!attachment.has_value() || hasMultipleAttachments) {
        return InvalidLayoutOperation<WorkspaceNodeAttachment>(
            "Workspace split source must have exactly one tree attachment");
    }
    return Result<WorkspaceNodeAttachment>::Ok(*attachment);
}

[[nodiscard]] constexpr auto SplitAxisIsKnown(EditorWorkspaceSplitAxis axis) noexcept -> bool {
    return axis == EditorWorkspaceSplitAxis::LeftRight ||
           axis == EditorWorkspaceSplitAxis::TopBottom;
}

[[nodiscard]] constexpr auto SplitPlacementIsKnown(EditorWorkspaceSplitPlacement placement) noexcept
    -> bool {
    return placement == EditorWorkspaceSplitPlacement::Before ||
           placement == EditorWorkspaceSplitPlacement::After;
}

[[nodiscard]] auto ResolvePaneGroupActivePaneAfterRemoval(const EditorWorkspacePaneGroup& group,
                                                          std::size_t removedIndex)
    -> EditorPaneStableKey {
    if (group.activePane != group.tabs[removedIndex]) {
        return group.activePane;
    }
    if (removedIndex + 1U < group.tabs.size()) {
        return group.tabs[removedIndex + 1U];
    }
    return group.tabs[removedIndex - 1U];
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

auto TransferEditorWorkspacePaneTab(EditorWorkspaceLayout& layout,
                                    EditorWorkspaceNodeId sourceGroup,
                                    EditorWorkspaceNodeId destinationGroup,
                                    const EditorPaneStableKey& pane, std::size_t destinationIndex)
    -> Result<void> {
    if (sourceGroup == destinationGroup) {
        return InvalidLayoutOperation<void>(
            "Pane tab transfer requires different source and destination groups");
    }

    auto sourceNodeResult = layout.nodes.ResolveNode(sourceGroup);
    if (sourceNodeResult.IsErr()) {
        return Result<void>::Err(std::move(sourceNodeResult).TakeError());
    }
    auto destinationNodeResult = layout.nodes.ResolveNode(destinationGroup);
    if (destinationNodeResult.IsErr()) {
        return Result<void>::Err(std::move(destinationNodeResult).TakeError());
    }
    auto* source = std::get_if<EditorWorkspacePaneGroup>(&sourceNodeResult.Unwrap().get().content);
    if (source == nullptr) {
        return InvalidLayoutOperation<void>(
            "Pane tab transfer source must be a workspace pane group");
    }
    auto* destination =
        std::get_if<EditorWorkspacePaneGroup>(&destinationNodeResult.Unwrap().get().content);
    if (destination == nullptr) {
        return InvalidLayoutOperation<void>(
            "Pane tab transfer destination must be a workspace pane group");
    }
    const auto sourcePane = std::ranges::find(source->tabs, pane);
    if (sourcePane == source->tabs.end()) {
        return InvalidLayoutOperation<void>(
            "Pane tab transfer requires a pane contained by the source group");
    }
    if (source->tabs.size() <= 1U) {
        return InvalidLayoutOperation<void>("Pane tab transfer cannot empty the source group");
    }
    if (destinationIndex > destination->tabs.size()) {
        return InvalidLayoutOperation<void>(
            "Pane tab transfer destination index is outside the insertion range");
    }
    if (std::ranges::find(destination->tabs, pane) != destination->tabs.end()) {
        return InvalidLayoutOperation<void>(
            "Pane tab transfer destination already contains the pane");
    }

    const auto sourceIndex = static_cast<std::size_t>(sourcePane - source->tabs.begin());
    auto nextSourceTabs = source->tabs;
    auto nextDestinationTabs = destination->tabs;
    auto nextSourceActivePane = ResolvePaneGroupActivePaneAfterRemoval(*source, sourceIndex);
    auto nextDestinationActivePane = pane;
    nextSourceTabs.erase(nextSourceTabs.begin() + sourceIndex);
    nextDestinationTabs.insert(nextDestinationTabs.begin() + destinationIndex, pane);

    source->tabs.swap(nextSourceTabs);
    destination->tabs.swap(nextDestinationTabs);
    std::swap(source->activePane, nextSourceActivePane);
    std::swap(destination->activePane, nextDestinationActivePane);
    return Result<void>::Ok();
}

auto SplitEditorWorkspacePaneTab(EditorWorkspaceLayout& layout, EditorWorkspaceNodeId sourceGroup,
                                 const EditorPaneStableKey& pane, EditorWorkspaceSplitAxis axis,
                                 EditorWorkspaceSplitPlacement placement, float firstChildRatio)
    -> Result<void> {
    if (!SplitAxisIsKnown(axis)) {
        return InvalidLayoutOperation<void>("Pane tab split axis is invalid");
    }
    if (!SplitPlacementIsKnown(placement)) {
        return InvalidLayoutOperation<void>("Pane tab split placement is invalid");
    }
    if (!std::isfinite(firstChildRatio) || firstChildRatio <= 0.0F || firstChildRatio >= 1.0F) {
        return InvalidLayoutOperation<void>(
            "Pane tab split ratio must be finite and strictly between zero and one");
    }

    auto sourceNodeResult = layout.nodes.ResolveNode(sourceGroup);
    if (sourceNodeResult.IsErr()) {
        return Result<void>::Err(std::move(sourceNodeResult).TakeError());
    }
    const auto* source =
        std::get_if<EditorWorkspacePaneGroup>(&sourceNodeResult.Unwrap().get().content);
    if (source == nullptr) {
        return InvalidLayoutOperation<void>("Pane tab split source must be a workspace pane group");
    }
    const auto sourcePane = std::ranges::find(source->tabs, pane);
    if (sourcePane == source->tabs.end()) {
        return InvalidLayoutOperation<void>(
            "Pane tab split requires a pane contained by the source group");
    }
    if (source->tabs.size() <= 1U) {
        return InvalidLayoutOperation<void>("Pane tab split cannot empty the source group");
    }
    auto attachmentResult = FindUniqueWorkspaceNodeAttachment(layout, sourceGroup);
    if (attachmentResult.IsErr()) {
        return Result<void>::Err(std::move(attachmentResult).TakeError());
    }
    const auto attachment = attachmentResult.Unwrap();
    const auto sourceIndex = static_cast<std::size_t>(sourcePane - source->tabs.begin());
    const auto nextSourceActivePane = ResolvePaneGroupActivePaneAfterRemoval(*source, sourceIndex);

    auto candidate = layout;
    auto candidateSourceResult = candidate.nodes.ResolveNode(sourceGroup);
    if (candidateSourceResult.IsErr()) {
        return Result<void>::Err(std::move(candidateSourceResult).TakeError());
    }
    auto* candidateSource =
        std::get_if<EditorWorkspacePaneGroup>(&candidateSourceResult.Unwrap().get().content);
    if (candidateSource == nullptr) {
        return InvalidLayoutOperation<void>(
            "Pane tab split source changed while preparing the candidate layout");
    }
    candidateSource->activePane = nextSourceActivePane;
    candidateSource->tabs.erase(candidateSource->tabs.begin() + sourceIndex);

    auto detachedGroupResult =
        candidate.nodes.AddNode(EditorWorkspacePaneGroup{.tabs = {pane}, .activePane = pane});
    if (detachedGroupResult.IsErr()) {
        return Result<void>::Err(std::move(detachedGroupResult).TakeError());
    }
    const auto detachedGroup = detachedGroupResult.Unwrap();
    const bool insertBefore = placement == EditorWorkspaceSplitPlacement::Before;
    auto splitResult = candidate.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = axis,
        .first = insertBefore ? detachedGroup : sourceGroup,
        .second = insertBefore ? sourceGroup : detachedGroup,
        .ratio = firstChildRatio,
    });
    if (splitResult.IsErr()) {
        return Result<void>::Err(std::move(splitResult).TakeError());
    }
    const auto split = splitResult.Unwrap();

    switch (attachment.kind) {
    case WorkspaceNodeAttachmentKind::FloatingRoot:
        candidate.floatingRoots[attachment.floatingRootIndex] = split;
        break;
    case WorkspaceNodeAttachmentKind::FirstChild:
    case WorkspaceNodeAttachmentKind::SecondChild: {
        auto parentResult = candidate.nodes.ResolveNode(attachment.parent);
        if (parentResult.IsErr()) {
            return Result<void>::Err(std::move(parentResult).TakeError());
        }
        auto* parent =
            std::get_if<EditorWorkspaceBinarySplit>(&parentResult.Unwrap().get().content);
        if (parent == nullptr) {
            return InvalidLayoutOperation<void>(
                "Pane tab split parent must remain a workspace binary split");
        }
        if (attachment.kind == WorkspaceNodeAttachmentKind::FirstChild) {
            parent->first = split;
        } else {
            parent->second = split;
        }
        break;
    }
    }

    layout = std::move(candidate);
    return Result<void>::Ok();
}

} // namespace duct::editor
