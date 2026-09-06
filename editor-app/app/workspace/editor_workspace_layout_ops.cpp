#include "editor_workspace_layout_ops.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

template <typename Value>
[[nodiscard]] auto InvalidLayoutOperation(std::string message) -> Result<Value> {
    return Result<Value>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

enum class WorkspaceNodeAttachmentKind : std::uint8_t {
    DetachedRoot,
    FloatingRoot,
    FirstChild,
    SecondChild,
};

struct WorkspaceNodeAttachment {
    WorkspaceNodeAttachmentKind kind = WorkspaceNodeAttachmentKind::FloatingRoot;
    EditorWorkspaceNodeId parent{};
    std::size_t floatingRootIndex = 0;
};

enum class WorkspaceNodeVisitState : std::uint8_t {
    Unvisited,
    Visiting,
    Complete,
};

struct WorkspaceNodeNormalization {
    std::optional<EditorWorkspaceNodeId> retainedNode;
    std::size_t viewportCount = 0;
};

struct WorkspaceNodeTraversalFrame {
    EditorWorkspaceNodeId node;
    bool expanded = false;
};

struct CanonicalWorkspaceSplitRatios {
    float parent = 0.5F;
    float nested = 0.5F;
};

[[nodiscard]] auto ResolveWorkspaceNodeIndex(EditorWorkspaceNodeId node, std::size_t nodeCount)
    -> Result<std::size_t> {
    if (!node.IsValid() || static_cast<std::size_t>(node.Value()) > nodeCount) {
        return InvalidLayoutOperation<std::size_t>(
            "Workspace normalization references an unknown node");
    }
    return Result<std::size_t>::Ok(static_cast<std::size_t>(node.Value() - 1U));
}

[[nodiscard]] auto CanonicalizeSplitRatios(float parentRatio, float nestedRatio)
    -> Result<CanonicalWorkspaceSplitRatios> {
    const double firstExtent = static_cast<double>(parentRatio) * static_cast<double>(nestedRatio);
    const double middleExtent =
        static_cast<double>(parentRatio) * (1.0 - static_cast<double>(nestedRatio));
    const double remainingExtent = 1.0 - firstExtent;
    const float canonicalParentRatio = static_cast<float>(firstExtent);
    const float canonicalNestedRatio = static_cast<float>(middleExtent / remainingExtent);
    if (!std::isfinite(canonicalParentRatio) || canonicalParentRatio <= 0.0F ||
        canonicalParentRatio >= 1.0F || !std::isfinite(canonicalNestedRatio) ||
        canonicalNestedRatio <= 0.0F || canonicalNestedRatio >= 1.0F) {
        return InvalidLayoutOperation<CanonicalWorkspaceSplitRatios>(
            "Workspace normalization cannot preserve same-axis split extents");
    }
    return Result<CanonicalWorkspaceSplitRatios>::Ok(
        {.parent = canonicalParentRatio, .nested = canonicalNestedRatio});
}

[[nodiscard]] auto ResolveWorkspaceTreeNormalization(
    EditorWorkspaceNodeId root, std::span<const EditorWorkspaceNode> nodes,
    std::vector<WorkspaceNodeVisitState>& visitStates,
    std::vector<WorkspaceNodeNormalization>& normalizationByNode,
    std::unordered_set<std::string>& paneKeys) -> Result<WorkspaceNodeNormalization> {
    std::vector<WorkspaceNodeTraversalFrame> pending{{.node = root}};
    while (!pending.empty()) {
        const auto frame = pending.back();
        pending.pop_back();
        auto indexResult = ResolveWorkspaceNodeIndex(frame.node, nodes.size());
        if (indexResult.IsErr()) {
            return Result<WorkspaceNodeNormalization>::Err(std::move(indexResult).TakeError());
        }
        const auto index = indexResult.Unwrap();
        auto& visitState = visitStates[index];
        const auto& content = nodes[index].content;

        if (!frame.expanded) {
            if (visitState != WorkspaceNodeVisitState::Unvisited) {
                return InvalidLayoutOperation<WorkspaceNodeNormalization>(
                    "Workspace normalization requires every node to belong to one product tree");
            }
            visitState = WorkspaceNodeVisitState::Visiting;
            pending.push_back({.node = frame.node, .expanded = true});

            if (const auto* group = std::get_if<EditorWorkspacePaneGroup>(&content)) {
                if (group->tabs.empty()) {
                    continue;
                }
                std::unordered_set<std::string> groupPaneKeys;
                bool activePaneFound = false;
                for (const auto& pane : group->tabs) {
                    if (!groupPaneKeys.insert(pane.value).second) {
                        return InvalidLayoutOperation<WorkspaceNodeNormalization>(
                            "Workspace normalization found a duplicate pane in one group");
                    }
                    if (!paneKeys.insert(pane.value).second) {
                        return InvalidLayoutOperation<WorkspaceNodeNormalization>(
                            "Workspace normalization found a pane in more than one group");
                    }
                    activePaneFound = activePaneFound || pane == group->activePane;
                }
                if (!activePaneFound) {
                    return InvalidLayoutOperation<WorkspaceNodeNormalization>(
                        "Workspace normalization requires an active pane in every retained group");
                }
                continue;
            }

            const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&content);
            if (split == nullptr) {
                continue;
            }
            if (!IsSplitAxis(split->axis)) {
                return InvalidLayoutOperation<WorkspaceNodeNormalization>(
                    "Workspace normalization found an invalid split axis");
            }
            if (!std::isfinite(split->ratio) || split->ratio <= 0.0F || split->ratio >= 1.0F) {
                return InvalidLayoutOperation<WorkspaceNodeNormalization>(
                    "Workspace normalization found an invalid split ratio");
            }
            if (split->first == split->second) {
                return InvalidLayoutOperation<WorkspaceNodeNormalization>(
                    "Workspace normalization requires different split children");
            }
            pending.push_back({.node = split->second});
            pending.push_back({.node = split->first});
            continue;
        }

        auto& normalization = normalizationByNode[index];
        if (std::holds_alternative<EditorWorkspaceViewportLeaf>(content)) {
            normalization.retainedNode = frame.node;
            normalization.viewportCount = 1U;
        } else if (const auto* group = std::get_if<EditorWorkspacePaneGroup>(&content)) {
            if (!group->tabs.empty()) {
                normalization.retainedNode = frame.node;
            }
        } else {
            const auto& split = std::get<EditorWorkspaceBinarySplit>(content);
            auto firstIndexResult = ResolveWorkspaceNodeIndex(split.first, nodes.size());
            if (firstIndexResult.IsErr()) {
                return Result<WorkspaceNodeNormalization>::Err(
                    std::move(firstIndexResult).TakeError());
            }
            auto secondIndexResult = ResolveWorkspaceNodeIndex(split.second, nodes.size());
            if (secondIndexResult.IsErr()) {
                return Result<WorkspaceNodeNormalization>::Err(
                    std::move(secondIndexResult).TakeError());
            }
            const auto& first = normalizationByNode[firstIndexResult.Unwrap()];
            const auto& second = normalizationByNode[secondIndexResult.Unwrap()];
            normalization.viewportCount = first.viewportCount + second.viewportCount;
            if (first.retainedNode.has_value() && second.retainedNode.has_value()) {
                normalization.retainedNode = frame.node;
            } else if (first.retainedNode.has_value()) {
                normalization.retainedNode = first.retainedNode;
            } else {
                normalization.retainedNode = second.retainedNode;
            }
        }
        visitState = WorkspaceNodeVisitState::Complete;
    }

    auto rootIndexResult = ResolveWorkspaceNodeIndex(root, nodes.size());
    if (rootIndexResult.IsErr()) {
        return Result<WorkspaceNodeNormalization>::Err(std::move(rootIndexResult).TakeError());
    }
    return Result<WorkspaceNodeNormalization>::Ok(normalizationByNode[rootIndexResult.Unwrap()]);
}

[[nodiscard]] auto RemapWorkspaceNode(
    EditorWorkspaceNodeId source, std::span<const WorkspaceNodeNormalization> normalizationByNode,
    std::span<const EditorWorkspaceNodeId> normalizedNodeIds) -> Result<EditorWorkspaceNodeId> {
    auto sourceIndexResult = ResolveWorkspaceNodeIndex(source, normalizationByNode.size());
    if (sourceIndexResult.IsErr()) {
        return Result<EditorWorkspaceNodeId>::Err(std::move(sourceIndexResult).TakeError());
    }
    const auto& retainedNode = normalizationByNode[sourceIndexResult.Unwrap()].retainedNode;
    if (!retainedNode.has_value()) {
        return InvalidLayoutOperation<EditorWorkspaceNodeId>(
            "Workspace normalization cannot map an empty subtree");
    }
    auto retainedNodeIndexResult =
        ResolveWorkspaceNodeIndex(*retainedNode, normalizedNodeIds.size());
    if (retainedNodeIndexResult.IsErr()) {
        return Result<EditorWorkspaceNodeId>::Err(std::move(retainedNodeIndexResult).TakeError());
    }
    const auto normalized = normalizedNodeIds[retainedNodeIndexResult.Unwrap()];
    if (!normalized.IsValid()) {
        return InvalidLayoutOperation<EditorWorkspaceNodeId>(
            "Workspace normalization lost a retained node mapping");
    }
    return Result<EditorWorkspaceNodeId>::Ok(normalized);
}

[[nodiscard]] auto FindUniqueWorkspaceNodeAttachment(const EditorWorkspaceLayout& layout,
                                                     EditorWorkspaceNodeId node,
                                                     EditorWorkspaceNodeId excludedParent = {})
    -> Result<WorkspaceNodeAttachment> {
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
        if (layout.floatingRoots[index].root != node) {
            continue;
        }
        record({.kind = WorkspaceNodeAttachmentKind::FloatingRoot, .floatingRootIndex = index});
    }
    for (const auto& candidate : layout.nodes.Nodes()) {
        if (candidate.id == excludedParent) {
            continue;
        }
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
    if (!attachment.has_value()) {
        attachment = WorkspaceNodeAttachment{.kind = WorkspaceNodeAttachmentKind::DetachedRoot};
    }
    if (hasMultipleAttachments) {
        return InvalidLayoutOperation<WorkspaceNodeAttachment>(
            "Workspace layout operation node must have exactly one tree attachment");
    }
    return Result<WorkspaceNodeAttachment>::Ok(*attachment);
}

[[nodiscard]] auto NextActivePane(const EditorWorkspacePaneGroup& group, std::size_t removedIndex)
    -> EditorPaneStableKey {
    if (group.activePane != group.tabs[removedIndex]) {
        return group.activePane;
    }
    if (removedIndex + 1U < group.tabs.size()) {
        return group.tabs[removedIndex + 1U];
    }
    return group.tabs[removedIndex - 1U];
}

[[nodiscard]] auto PaneGroupContainsActivePane(const EditorWorkspacePaneGroup& group) -> bool {
    return std::ranges::find(group.tabs, group.activePane) != group.tabs.end();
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

EditorWorkspaceNodeRemap::EditorWorkspaceNodeRemap(
    std::vector<EditorWorkspaceNodeId> normalizedNodeIds)
    : normalizedNodeIds_(std::move(normalizedNodeIds)) {}

auto EditorWorkspaceNodeRemap::Resolve(EditorWorkspaceNodeId sourceNodeId) const
    -> Result<EditorWorkspaceNodeId> {
    if (!sourceNodeId.IsValid() ||
        static_cast<std::size_t>(sourceNodeId.Value()) > normalizedNodeIds_.size()) {
        return InvalidLayoutOperation<EditorWorkspaceNodeId>(
            "Workspace node remap references an unknown source node");
    }
    const auto normalizedNodeId =
        normalizedNodeIds_[static_cast<std::size_t>(sourceNodeId.Value() - 1U)];
    if (!normalizedNodeId.IsValid()) {
        return InvalidLayoutOperation<EditorWorkspaceNodeId>(
            "Workspace node remap source has no retained product node");
    }
    return Result<EditorWorkspaceNodeId>::Ok(normalizedNodeId);
}

auto EditorWorkspaceSubtreeContainsNode(const EditorWorkspaceLayout& layout,
                                        EditorWorkspaceNodeId root, EditorWorkspaceNodeId candidate)
    -> Result<bool> {
    const std::size_t nodeCount = layout.nodes.Nodes().size();
    const auto nodeIsKnown = [nodeCount](EditorWorkspaceNodeId node) {
        return node.IsValid() && static_cast<std::size_t>(node.Value()) <= nodeCount;
    };
    if (!nodeIsKnown(root) || !nodeIsKnown(candidate)) {
        return InvalidLayoutOperation<bool>("Workspace subtree query references an unknown node");
    }

    std::vector<bool> visited(nodeCount, false);
    std::vector<EditorWorkspaceNodeId> pending{root};
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        if (!nodeIsKnown(current)) {
            return InvalidLayoutOperation<bool>(
                "Workspace subtree query references an unknown node");
        }
        const std::size_t nodeIndex = static_cast<std::size_t>(current.Value() - 1U);
        if (visited[nodeIndex]) {
            return InvalidLayoutOperation<bool>("Workspace subtree query found a repeated node");
        }
        visited[nodeIndex] = true;
        if (current == candidate) {
            return Result<bool>::Ok(true);
        }
        if (const auto* split =
                std::get_if<EditorWorkspaceBinarySplit>(&layout.nodes.Nodes()[nodeIndex].content)) {
            pending.push_back(split->second);
            pending.push_back(split->first);
        }
    }
    return Result<bool>::Ok(false);
}

auto NormalizeEditorWorkspaceLayout(EditorWorkspaceLayout& layout,
                                    std::span<const EditorWorkspaceNodeId> productRoots,
                                    std::span<const EditorWorkspaceNodeId> discardedEmptyPaneTrees)
    -> Result<EditorWorkspaceNodeRemap> {
    const auto sourceNodes = layout.nodes.Nodes();
    std::vector<WorkspaceNodeVisitState> visitStates(sourceNodes.size(),
                                                     WorkspaceNodeVisitState::Unvisited);
    std::vector<WorkspaceNodeNormalization> normalizationByNode(sourceNodes.size());
    std::unordered_set<std::string> paneKeys;

    if (productRoots.empty()) {
        return InvalidLayoutOperation<EditorWorkspaceNodeRemap>(
            "Workspace normalization requires a main work area root");
    }
    for (std::size_t index = 0; index < productRoots.size(); ++index) {
        auto normalization = ResolveWorkspaceTreeNormalization(
            productRoots[index], sourceNodes, visitStates, normalizationByNode, paneKeys);
        if (normalization.IsErr()) {
            return Result<EditorWorkspaceNodeRemap>::Err(std::move(normalization).TakeError());
        }
        if (index == 0U && (!normalization.Unwrap().retainedNode.has_value() ||
                            normalization.Unwrap().viewportCount != 1U)) {
            return InvalidLayoutOperation<EditorWorkspaceNodeRemap>(
                "Workspace normalization requires one viewport in the main work area tree");
        }
        if (index != 0U && normalization.Unwrap().viewportCount != 0U) {
            return InvalidLayoutOperation<EditorWorkspaceNodeRemap>(
                "Workspace normalization cannot retain a viewport outside the main work area");
        }
    }

    for (const auto& floatingRoot : layout.floatingRoots) {
        auto floatingNormalization = ResolveWorkspaceTreeNormalization(
            floatingRoot.root, sourceNodes, visitStates, normalizationByNode, paneKeys);
        if (floatingNormalization.IsErr()) {
            return Result<EditorWorkspaceNodeRemap>::Err(
                std::move(floatingNormalization).TakeError());
        }
        if (floatingNormalization.Unwrap().viewportCount != 0U) {
            return InvalidLayoutOperation<EditorWorkspaceNodeRemap>(
                "Workspace normalization cannot retain a viewport in a floating tree");
        }
    }
    for (const auto discardedRoot : discardedEmptyPaneTrees) {
        auto discardedNormalization = ResolveWorkspaceTreeNormalization(
            discardedRoot, sourceNodes, visitStates, normalizationByNode, paneKeys);
        if (discardedNormalization.IsErr()) {
            return Result<EditorWorkspaceNodeRemap>::Err(
                std::move(discardedNormalization).TakeError());
        }
        if (discardedNormalization.Unwrap().retainedNode.has_value() ||
            discardedNormalization.Unwrap().viewportCount != 0U) {
            return InvalidLayoutOperation<EditorWorkspaceNodeRemap>(
                "Workspace normalization can only discard an explicitly emptied Pane tree");
        }
    }
    if (std::ranges::find(visitStates, WorkspaceNodeVisitState::Unvisited) != visitStates.end()) {
        return InvalidLayoutOperation<EditorWorkspaceNodeRemap>(
            "Workspace normalization cannot discard an orphan product node");
    }

    std::vector<EditorWorkspaceNodeId> normalizedNodeIds(sourceNodes.size());
    std::uint32_t nextNodeId = 1U;
    for (std::size_t index = 0; index < sourceNodes.size(); ++index) {
        if (normalizationByNode[index].retainedNode == sourceNodes[index].id) {
            normalizedNodeIds[index] = EditorWorkspaceNodeId{nextNodeId};
            ++nextNodeId;
        }
    }

    EditorWorkspaceNodeArena normalizedNodes;
    for (std::size_t index = 0; index < sourceNodes.size(); ++index) {
        if (!normalizedNodeIds[index].IsValid()) {
            continue;
        }
        auto content = sourceNodes[index].content;
        if (auto* split = std::get_if<EditorWorkspaceBinarySplit>(&content)) {
            auto first = RemapWorkspaceNode(split->first, normalizationByNode, normalizedNodeIds);
            if (first.IsErr()) {
                return Result<EditorWorkspaceNodeRemap>::Err(std::move(first).TakeError());
            }
            auto second = RemapWorkspaceNode(split->second, normalizationByNode, normalizedNodeIds);
            if (second.IsErr()) {
                return Result<EditorWorkspaceNodeRemap>::Err(std::move(second).TakeError());
            }
            split->first = first.Unwrap();
            split->second = second.Unwrap();
        }
        auto added = normalizedNodes.AddNode(std::move(content));
        if (added.IsErr()) {
            return Result<EditorWorkspaceNodeRemap>::Err(std::move(added).TakeError());
        }
        if (added.Unwrap() != normalizedNodeIds[index]) {
            return InvalidLayoutOperation<EditorWorkspaceNodeRemap>(
                "Workspace normalization produced an inconsistent node mapping");
        }
    }

    std::vector<EditorWorkspaceFloatingRoot> floatingRoots;
    floatingRoots.reserve(layout.floatingRoots.size());
    for (std::size_t index = 0; index < layout.floatingRoots.size(); ++index) {
        auto sourceRootIndex =
            ResolveWorkspaceNodeIndex(layout.floatingRoots[index].root, normalizationByNode.size());
        if (sourceRootIndex.IsErr()) {
            return Result<EditorWorkspaceNodeRemap>::Err(std::move(sourceRootIndex).TakeError());
        }
        if (!normalizationByNode[sourceRootIndex.Unwrap()].retainedNode.has_value()) {
            continue;
        }
        auto root = RemapWorkspaceNode(layout.floatingRoots[index].root, normalizationByNode,
                                       normalizedNodeIds);
        if (root.IsErr()) {
            return Result<EditorWorkspaceNodeRemap>::Err(std::move(root).TakeError());
        }
        floatingRoots.push_back({.windowId = layout.floatingRoots[index].windowId,
                                 .root = root.Unwrap(),
                                 .logicalRect = layout.floatingRoots[index].logicalRect});
    }

    std::vector<EditorWorkspaceNodeId> preservedNormalizedRoots;
    preservedNormalizedRoots.reserve(productRoots.size());
    for (const auto sourceRoot : productRoots) {
        const auto sourceIndex = static_cast<std::size_t>(sourceRoot.Value() - 1U);
        if (!normalizationByNode[sourceIndex].retainedNode.has_value()) {
            continue;
        }
        DUCT_TRY_ASSIGN(const auto normalizedRoot,
                        RemapWorkspaceNode(sourceRoot, normalizationByNode, normalizedNodeIds));
        preservedNormalizedRoots.push_back(normalizedRoot);
    }

    // Each rotation removes one same-axis first-child edge and preserves leaf extents. Product
    // subtree boundaries are not rotated into their siblings because their exact membership is
    // part of the workspace contract, not merely equivalent geometry.
    bool splitRotated = false;
    do {
        splitRotated = false;
        for (auto& node : normalizedNodes.nodes_) {
            auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node.content);
            if (split == nullptr) {
                continue;
            }
            const auto nestedSplitNode = split->first;
            if (std::ranges::find(preservedNormalizedRoots, nestedSplitNode) !=
                preservedNormalizedRoots.end()) {
                continue;
            }
            auto nestedIndex =
                ResolveWorkspaceNodeIndex(nestedSplitNode, normalizedNodes.nodes_.size());
            if (nestedIndex.IsErr()) {
                return Result<EditorWorkspaceNodeRemap>::Err(std::move(nestedIndex).TakeError());
            }
            auto* nestedSplit = std::get_if<EditorWorkspaceBinarySplit>(
                &normalizedNodes.nodes_[nestedIndex.Unwrap()].content);
            if (nestedSplit == nullptr || nestedSplit->axis != split->axis) {
                continue;
            }

            auto ratios = CanonicalizeSplitRatios(split->ratio, nestedSplit->ratio);
            if (ratios.IsErr()) {
                return Result<EditorWorkspaceNodeRemap>::Err(std::move(ratios).TakeError());
            }
            const auto canonicalRatios = ratios.Unwrap();
            const auto first = nestedSplit->first;
            const auto middle = nestedSplit->second;
            const auto trailing = split->second;
            split->first = first;
            split->second = nestedSplitNode;
            split->ratio = canonicalRatios.parent;
            nestedSplit->first = middle;
            nestedSplit->second = trailing;
            nestedSplit->ratio = canonicalRatios.nested;
            splitRotated = true;
        }
    } while (splitRotated);

    std::vector<EditorWorkspaceNodeId> remappedNodeIds(sourceNodes.size());
    for (std::size_t index = 0; index < sourceNodes.size(); ++index) {
        if (!normalizationByNode[index].retainedNode.has_value()) {
            continue;
        }
        auto remapped =
            RemapWorkspaceNode(sourceNodes[index].id, normalizationByNode, normalizedNodeIds);
        if (remapped.IsErr()) {
            return Result<EditorWorkspaceNodeRemap>::Err(std::move(remapped).TakeError());
        }
        remappedNodeIds[index] = remapped.Unwrap();
    }

    layout = EditorWorkspaceLayout{
        .floatingRoots = std::move(floatingRoots),
        .nodes = std::move(normalizedNodes),
    };
    return Result<EditorWorkspaceNodeRemap>::Ok(
        EditorWorkspaceNodeRemap(std::move(remappedNodeIds)));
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

auto RemoveEditorWorkspacePaneTab(EditorWorkspaceLayout& layout, EditorWorkspaceNodeId paneGroup,
                                  const EditorPaneStableKey& pane)
    -> Result<EditorWorkspacePaneTabRemoval> {
    auto sourceNodeResult = layout.nodes.ResolveNode(paneGroup);
    if (sourceNodeResult.IsErr()) {
        return Result<EditorWorkspacePaneTabRemoval>::Err(std::move(sourceNodeResult).TakeError());
    }
    auto* source = std::get_if<EditorWorkspacePaneGroup>(&sourceNodeResult.Unwrap().get().content);
    if (source == nullptr) {
        return InvalidLayoutOperation<EditorWorkspacePaneTabRemoval>(
            "Pane removal source must be a workspace Pane group");
    }
    const auto sourcePane = std::ranges::find(source->tabs, pane);
    if (sourcePane == source->tabs.end()) {
        return InvalidLayoutOperation<EditorWorkspacePaneTabRemoval>(
            "Pane removal requires a Pane contained by the source group");
    }

    DUCT_TRY_ASSIGN(auto attachment, FindUniqueWorkspaceNodeAttachment(layout, paneGroup));
    EditorWorkspacePaneTabRemoval removal{
        .sourceGroup = paneGroup,
        .sourceIndex = static_cast<std::size_t>(sourcePane - source->tabs.begin()),
    };
    if (attachment.kind == WorkspaceNodeAttachmentKind::FirstChild ||
        attachment.kind == WorkspaceNodeAttachmentKind::SecondChild) {
        auto parentNode = layout.nodes.ResolveNode(attachment.parent);
        if (parentNode.IsErr()) {
            return Result<EditorWorkspacePaneTabRemoval>::Err(std::move(parentNode).TakeError());
        }
        const auto* parent =
            std::get_if<EditorWorkspaceBinarySplit>(&parentNode.Unwrap().get().content);
        if (parent == nullptr) {
            return InvalidLayoutOperation<EditorWorkspacePaneTabRemoval>(
                "Pane removal parent must remain a workspace binary split");
        }
        const bool sourceIsFirst = attachment.kind == WorkspaceNodeAttachmentKind::FirstChild;
        removal.parentSplit = EditorWorkspacePaneTabParentSplit{
            .siblingNode = sourceIsFirst ? parent->second : parent->first,
            .axis = parent->axis,
            .placement = sourceIsFirst ? EditorWorkspaceSplitPlacement::Before
                                       : EditorWorkspaceSplitPlacement::After,
            .firstChildRatio = parent->ratio,
        };
    }

    if (source->tabs.size() == 1U) {
        source->tabs.clear();
        source->activePane = {};
    } else {
        source->activePane = NextActivePane(*source, removal.sourceIndex);
        source->tabs.erase(source->tabs.begin() + static_cast<std::ptrdiff_t>(removal.sourceIndex));
    }
    return Result<EditorWorkspacePaneTabRemoval>::Ok(std::move(removal));
}

auto ExtractEditorWorkspacePaneTab(EditorWorkspaceLayout& layout, EditorWorkspaceNodeId sourceGroup,
                                   const EditorPaneStableKey& pane)
    -> Result<EditorWorkspaceNodeId> {
    DUCT_TRY_ASSIGN(auto ignored, RemoveEditorWorkspacePaneTab(layout, sourceGroup, pane));
    (void)ignored;
    return layout.nodes.AddNode(EditorWorkspacePaneGroup{.tabs = {pane}, .activePane = pane});
}

auto ExtractEditorWorkspacePaneGroup(EditorWorkspaceLayout& layout,
                                     EditorWorkspaceNodeId sourceGroup)
    -> Result<EditorWorkspaceNodeId> {
    DUCT_TRY_ASSIGN(auto sourceNode, layout.nodes.ResolveNode(sourceGroup));
    auto* source = std::get_if<EditorWorkspacePaneGroup>(&sourceNode.get().content);
    if (source == nullptr || source->tabs.empty() || !PaneGroupContainsActivePane(*source)) {
        return InvalidLayoutOperation<EditorWorkspaceNodeId>(
            "Pane group extraction requires a valid source group");
    }
    auto extracted = *source;
    source->tabs.clear();
    source->activePane = {};
    return layout.nodes.AddNode(std::move(extracted));
}

auto InsertEditorWorkspacePaneTab(EditorWorkspaceLayout& layout, EditorWorkspaceNodeId paneGroup,
                                  const EditorPaneStableKey& pane, std::size_t destinationIndex)
    -> Result<void> {
    auto targetNode = layout.nodes.ResolveNode(paneGroup);
    if (targetNode.IsErr()) {
        return Result<void>::Err(std::move(targetNode).TakeError());
    }
    auto* target = std::get_if<EditorWorkspacePaneGroup>(&targetNode.Unwrap().get().content);
    if (target == nullptr || !PaneGroupContainsActivePane(*target)) {
        return InvalidLayoutOperation<void>(
            "Pane insertion target must be a valid workspace Pane group");
    }
    if (destinationIndex > target->tabs.size()) {
        return InvalidLayoutOperation<void>("Pane insertion index is outside the target group");
    }
    if (std::ranges::find(target->tabs, pane) != target->tabs.end()) {
        return InvalidLayoutOperation<void>(
            "Pane insertion target already contains the requested Pane");
    }
    target->tabs.insert(target->tabs.begin() + static_cast<std::ptrdiff_t>(destinationIndex), pane);
    target->activePane = pane;
    return Result<void>::Ok();
}

auto SplitEditorWorkspacePane(EditorWorkspaceLayout& layout, const EditorPaneStableKey& pane,
                              EditorWorkspaceNodeId targetNode, EditorWorkspaceSplitAxis axis,
                              EditorWorkspaceSplitPlacement placement, float firstChildRatio)
    -> Result<EditorWorkspacePaneSplit> {
    if (!IsSplitAxis(axis) || !IsSplitPlacement(placement) || !std::isfinite(firstChildRatio) ||
        firstChildRatio <= 0.0F || firstChildRatio >= 1.0F) {
        return InvalidLayoutOperation<EditorWorkspacePaneSplit>(
            "Pane split requires a valid axis, placement, and ratio");
    }
    DUCT_TRY_ASSIGN(auto attachment, FindUniqueWorkspaceNodeAttachment(layout, targetNode));
    DUCT_TRY_ASSIGN(auto paneGroup, layout.nodes.AddNode(EditorWorkspacePaneGroup{
                                        .tabs = {pane}, .activePane = pane}));
    const bool insertBefore = placement == EditorWorkspaceSplitPlacement::Before;
    DUCT_TRY_ASSIGN(auto split, layout.nodes.AddNode(EditorWorkspaceBinarySplit{
                                    .axis = axis,
                                    .first = insertBefore ? paneGroup : targetNode,
                                    .second = insertBefore ? targetNode : paneGroup,
                                    .ratio = firstChildRatio,
                                }));

    switch (attachment.kind) {
    case WorkspaceNodeAttachmentKind::DetachedRoot:
        break;
    case WorkspaceNodeAttachmentKind::FloatingRoot:
        layout.floatingRoots[attachment.floatingRootIndex].root = split;
        break;
    case WorkspaceNodeAttachmentKind::FirstChild:
    case WorkspaceNodeAttachmentKind::SecondChild: {
        auto parentNode = layout.nodes.ResolveNode(attachment.parent);
        if (parentNode.IsErr()) {
            return Result<EditorWorkspacePaneSplit>::Err(std::move(parentNode).TakeError());
        }
        auto* parent = std::get_if<EditorWorkspaceBinarySplit>(&parentNode.Unwrap().get().content);
        if (parent == nullptr) {
            return InvalidLayoutOperation<EditorWorkspacePaneSplit>(
                "Pane split parent must remain a workspace binary split");
        }
        if (attachment.kind == WorkspaceNodeAttachmentKind::FirstChild) {
            parent->first = split;
        } else {
            parent->second = split;
        }
        break;
    }
    }
    return Result<EditorWorkspacePaneSplit>::Ok({.paneGroup = paneGroup, .split = split});
}

auto ClearEditorWorkspacePaneTree(EditorWorkspaceLayout& layout, EditorWorkspaceNodeId root)
    -> Result<void> {
    std::unordered_set<std::uint32_t> visited;
    std::vector<EditorWorkspaceNodeId> pending{root};
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        if (!visited.insert(current.Value()).second) {
            return InvalidLayoutOperation<void>(
                "Pane tree cleanup requires one unshared product subtree");
        }
        auto node = layout.nodes.ResolveNode(current);
        if (node.IsErr()) {
            return Result<void>::Err(std::move(node).TakeError());
        }
        if (auto* group = std::get_if<EditorWorkspacePaneGroup>(&node.Unwrap().get().content)) {
            group->tabs.clear();
            group->activePane = {};
            continue;
        }
        auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node.Unwrap().get().content);
        if (split == nullptr) {
            return InvalidLayoutOperation<void>("Pane tree cleanup cannot include the Viewport");
        }
        pending.push_back(split->second);
        pending.push_back(split->first);
    }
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
    if (!PaneGroupContainsActivePane(*source)) {
        return InvalidLayoutOperation<void>(
            "Pane tab transfer source active pane must belong to its group");
    }
    if (!PaneGroupContainsActivePane(*destination)) {
        return InvalidLayoutOperation<void>(
            "Pane tab transfer destination active pane must belong to its group");
    }
    const auto sourcePane = std::ranges::find(source->tabs, pane);
    if (sourcePane == source->tabs.end()) {
        return InvalidLayoutOperation<void>(
            "Pane tab transfer requires a pane contained by the source group");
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
    if (source->tabs.size() > 1U) {
        source->activePane = NextActivePane(*source, sourceIndex);
    }
    source->tabs.erase(source->tabs.begin() + sourceIndex);
    destination->tabs.insert(destination->tabs.begin() + destinationIndex, pane);
    destination->activePane = pane;
    return Result<void>::Ok();
}

auto MergeEditorWorkspacePaneGroups(EditorWorkspaceLayout& layout,
                                    EditorWorkspaceNodeId sourceGroup,
                                    EditorWorkspaceNodeId destinationGroup,
                                    std::size_t destinationIndex) -> Result<void> {
    if (sourceGroup == destinationGroup) {
        return InvalidLayoutOperation<void>(
            "Pane group merge requires different source and destination groups");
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
            "Pane group merge source must be a workspace pane group");
    }
    auto* destination =
        std::get_if<EditorWorkspacePaneGroup>(&destinationNodeResult.Unwrap().get().content);
    if (destination == nullptr) {
        return InvalidLayoutOperation<void>(
            "Pane group merge destination must be a workspace pane group");
    }
    if (!PaneGroupContainsActivePane(*source)) {
        return InvalidLayoutOperation<void>(
            "Pane group merge source active pane must belong to its group");
    }
    if (!PaneGroupContainsActivePane(*destination)) {
        return InvalidLayoutOperation<void>(
            "Pane group merge destination active pane must belong to its group");
    }
    if (destinationIndex > destination->tabs.size()) {
        return InvalidLayoutOperation<void>(
            "Pane group merge destination index is outside the insertion range");
    }
    for (const auto& pane : source->tabs) {
        if (std::ranges::find(destination->tabs, pane) != destination->tabs.end()) {
            return InvalidLayoutOperation<void>(
                "Pane group merge destination already contains a source pane");
        }
    }

    destination->tabs.insert(destination->tabs.begin() + destinationIndex, source->tabs.begin(),
                             source->tabs.end());
    destination->activePane = source->activePane;
    source->tabs.clear();
    return Result<void>::Ok();
}

auto SetEditorWorkspaceSplitRatio(EditorWorkspaceLayout& layout, EditorWorkspaceNodeId splitNode,
                                  float ratio) -> Result<void> {
    if (!std::isfinite(ratio) || ratio <= 0.0F || ratio >= 1.0F) {
        return InvalidLayoutOperation<void>(
            "Workspace split ratio must be finite and strictly between zero and one");
    }
    auto node = layout.nodes.ResolveNode(splitNode);
    if (node.IsErr()) {
        return Result<void>::Err(std::move(node).TakeError());
    }
    auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node.Unwrap().get().content);
    if (split == nullptr) {
        return InvalidLayoutOperation<void>(
            "Workspace split ratio target must identify a binary split");
    }
    split->ratio = ratio;
    return Result<void>::Ok();
}

auto SplitEditorWorkspacePaneTab(EditorWorkspaceLayout& layout, EditorWorkspaceNodeId sourceGroup,
                                 const EditorPaneStableKey& pane, EditorWorkspaceNodeId targetNode,
                                 EditorWorkspaceSplitAxis axis,
                                 EditorWorkspaceSplitPlacement placement, float firstChildRatio)
    -> Result<EditorWorkspacePaneTabSplit> {
    if (!IsSplitAxis(axis)) {
        return InvalidLayoutOperation<EditorWorkspacePaneTabSplit>(
            "Pane tab split axis is invalid");
    }
    if (!IsSplitPlacement(placement)) {
        return InvalidLayoutOperation<EditorWorkspacePaneTabSplit>(
            "Pane tab split placement is invalid");
    }
    if (!std::isfinite(firstChildRatio) || firstChildRatio <= 0.0F || firstChildRatio >= 1.0F) {
        return InvalidLayoutOperation<EditorWorkspacePaneTabSplit>(
            "Pane tab split ratio must be finite and strictly between zero and one");
    }

    auto sourceNodeResult = layout.nodes.ResolveNode(sourceGroup);
    if (sourceNodeResult.IsErr()) {
        return Result<EditorWorkspacePaneTabSplit>::Err(std::move(sourceNodeResult).TakeError());
    }
    auto* source = std::get_if<EditorWorkspacePaneGroup>(&sourceNodeResult.Unwrap().get().content);
    if (source == nullptr) {
        return InvalidLayoutOperation<EditorWorkspacePaneTabSplit>(
            "Pane tab split source must be a workspace pane group");
    }
    const auto sourcePane = std::ranges::find(source->tabs, pane);
    if (sourcePane == source->tabs.end()) {
        return InvalidLayoutOperation<EditorWorkspacePaneTabSplit>(
            "Pane tab split requires a pane contained by the source group");
    }
    if (sourceGroup == targetNode && source->tabs.size() <= 1U) {
        return InvalidLayoutOperation<EditorWorkspacePaneTabSplit>(
            "Pane tab split cannot replace its only source pane with itself");
    }
    auto sourceAttachment = FindUniqueWorkspaceNodeAttachment(layout, sourceGroup);
    if (sourceAttachment.IsErr()) {
        return Result<EditorWorkspacePaneTabSplit>::Err(std::move(sourceAttachment).TakeError());
    }
    auto attachmentResult = FindUniqueWorkspaceNodeAttachment(layout, targetNode);
    if (attachmentResult.IsErr()) {
        return Result<EditorWorkspacePaneTabSplit>::Err(std::move(attachmentResult).TakeError());
    }
    const auto attachment = attachmentResult.Unwrap();
    const auto sourceIndex = static_cast<std::size_t>(sourcePane - source->tabs.begin());
    const bool sourceWillBeEmpty = source->tabs.size() == 1U;
    const auto nextSourceActivePane =
        sourceWillBeEmpty ? EditorPaneStableKey{} : NextActivePane(*source, sourceIndex);

    source->activePane = nextSourceActivePane;
    source->tabs.erase(source->tabs.begin() + sourceIndex);

    auto detachedGroupResult =
        layout.nodes.AddNode(EditorWorkspacePaneGroup{.tabs = {pane}, .activePane = pane});
    if (detachedGroupResult.IsErr()) {
        return Result<EditorWorkspacePaneTabSplit>::Err(std::move(detachedGroupResult).TakeError());
    }
    const auto detachedGroup = detachedGroupResult.Unwrap();
    const bool insertBefore = placement == EditorWorkspaceSplitPlacement::Before;
    auto splitResult = layout.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = axis,
        .first = insertBefore ? detachedGroup : targetNode,
        .second = insertBefore ? targetNode : detachedGroup,
        .ratio = firstChildRatio,
    });
    if (splitResult.IsErr()) {
        return Result<EditorWorkspacePaneTabSplit>::Err(std::move(splitResult).TakeError());
    }
    const auto split = splitResult.Unwrap();

    switch (attachment.kind) {
    case WorkspaceNodeAttachmentKind::DetachedRoot:
        break;
    case WorkspaceNodeAttachmentKind::FloatingRoot:
        layout.floatingRoots[attachment.floatingRootIndex].root = split;
        break;
    case WorkspaceNodeAttachmentKind::FirstChild:
    case WorkspaceNodeAttachmentKind::SecondChild: {
        auto parentResult = layout.nodes.ResolveNode(attachment.parent);
        if (parentResult.IsErr()) {
            return Result<EditorWorkspacePaneTabSplit>::Err(std::move(parentResult).TakeError());
        }
        auto* parent =
            std::get_if<EditorWorkspaceBinarySplit>(&parentResult.Unwrap().get().content);
        if (parent == nullptr) {
            return InvalidLayoutOperation<EditorWorkspacePaneTabSplit>(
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

    return Result<EditorWorkspacePaneTabSplit>::Ok({
        .paneGroup = detachedGroup,
        .split = split,
    });
}

auto SplitEditorWorkspacePaneGroup(EditorWorkspaceLayout& layout, EditorWorkspaceNodeId sourceGroup,
                                   EditorWorkspaceNodeId targetNode, EditorWorkspaceSplitAxis axis,
                                   EditorWorkspaceSplitPlacement placement, float firstChildRatio)
    -> Result<EditorWorkspacePaneSplit> {
    if (!IsSplitAxis(axis) || !IsSplitPlacement(placement) || !std::isfinite(firstChildRatio) ||
        firstChildRatio <= 0.0F || firstChildRatio >= 1.0F) {
        return InvalidLayoutOperation<EditorWorkspacePaneSplit>(
            "Pane group split requires a valid axis, placement, and ratio");
    }
    if (sourceGroup == targetNode) {
        return InvalidLayoutOperation<EditorWorkspacePaneSplit>(
            "Pane group split cannot target its own group");
    }
    auto sourceNode = layout.nodes.ResolveNode(sourceGroup);
    if (sourceNode.IsErr()) {
        return Result<EditorWorkspacePaneSplit>::Err(std::move(sourceNode).TakeError());
    }
    const auto* source = std::get_if<EditorWorkspacePaneGroup>(&sourceNode.Unwrap().get().content);
    if (source == nullptr || source->tabs.size() < 2U || !PaneGroupContainsActivePane(*source)) {
        return InvalidLayoutOperation<EditorWorkspacePaneSplit>(
            "Pane group split source must be a group with two or more tabs");
    }

    const auto setAttachment = [&](const WorkspaceNodeAttachment& attachment,
                                   EditorWorkspaceNodeId node) -> Result<void> {
        switch (attachment.kind) {
        case WorkspaceNodeAttachmentKind::DetachedRoot:
            return Result<void>::Ok();
        case WorkspaceNodeAttachmentKind::FloatingRoot:
            layout.floatingRoots[attachment.floatingRootIndex].root = node;
            return Result<void>::Ok();
        case WorkspaceNodeAttachmentKind::FirstChild:
        case WorkspaceNodeAttachmentKind::SecondChild: {
            DUCT_TRY_ASSIGN(auto attachmentParent, layout.nodes.ResolveNode(attachment.parent));
            auto* parentSplit =
                std::get_if<EditorWorkspaceBinarySplit>(&attachmentParent.get().content);
            if (parentSplit == nullptr) {
                return InvalidLayoutOperation<void>(
                    "Workspace node attachment parent must remain a binary split");
            }
            if (attachment.kind == WorkspaceNodeAttachmentKind::FirstChild) {
                parentSplit->first = node;
            } else {
                parentSplit->second = node;
            }
            return Result<void>::Ok();
        }
        }
        return InvalidLayoutOperation<void>("Workspace node attachment kind is invalid");
    };
    DUCT_TRY_ASSIGN(auto sourceAttachment, FindUniqueWorkspaceNodeAttachment(layout, sourceGroup));
    const bool sourceWasFloatingRoot =
        sourceAttachment.kind == WorkspaceNodeAttachmentKind::FloatingRoot;
    if (sourceWasFloatingRoot) {
        layout.floatingRoots.erase(layout.floatingRoots.begin() +
                                   static_cast<std::ptrdiff_t>(sourceAttachment.floatingRootIndex));
        sourceAttachment = {.kind = WorkspaceNodeAttachmentKind::DetachedRoot};
    }
    if (sourceAttachment.kind == WorkspaceNodeAttachmentKind::DetachedRoot) {
        DUCT_TRY_ASSIGN(auto targetAttachment,
                        FindUniqueWorkspaceNodeAttachment(layout, targetNode));
        const bool insertBefore = placement == EditorWorkspaceSplitPlacement::Before;
        DUCT_TRY_ASSIGN(auto split, layout.nodes.AddNode(EditorWorkspaceBinarySplit{
                                        .axis = axis,
                                        .first = insertBefore ? sourceGroup : targetNode,
                                        .second = insertBefore ? targetNode : sourceGroup,
                                        .ratio = firstChildRatio,
                                    }));
        DUCT_TRY(setAttachment(targetAttachment, split));
        std::optional<EditorWorkspaceRootChange> occupiedRoot;
        if (targetAttachment.kind == WorkspaceNodeAttachmentKind::DetachedRoot) {
            occupiedRoot =
                EditorWorkspaceRootChange{.previousRoot = targetNode, .replacementRoot = split};
        }
        const std::optional<EditorWorkspaceRootChange> vacatedRoot =
            sourceWasFloatingRoot
                ? std::nullopt
                : std::optional{EditorWorkspaceRootChange{.previousRoot = sourceGroup}};
        return Result<EditorWorkspacePaneSplit>::Ok({
            .paneGroup = sourceGroup,
            .split = split,
            .vacatedRoot = vacatedRoot,
            .occupiedRoot = occupiedRoot,
        });
    }
    DUCT_TRY_ASSIGN(auto parentNode, layout.nodes.ResolveNode(sourceAttachment.parent));
    auto* parent = std::get_if<EditorWorkspaceBinarySplit>(&parentNode.get().content);
    if (parent == nullptr) {
        return InvalidLayoutOperation<EditorWorkspacePaneSplit>(
            "Pane group detach parent must remain a binary split");
    }
    const EditorWorkspaceNodeId sibling =
        sourceAttachment.kind == WorkspaceNodeAttachmentKind::FirstChild ? parent->second
                                                                         : parent->first;
    DUCT_TRY_ASSIGN(auto parentAttachment,
                    FindUniqueWorkspaceNodeAttachment(layout, sourceAttachment.parent));
    DUCT_TRY(setAttachment(parentAttachment, sibling));
    DUCT_TRY_ASSIGN(auto targetAttachment,
                    FindUniqueWorkspaceNodeAttachment(layout, targetNode, sourceAttachment.parent));
    const bool insertBefore = placement == EditorWorkspaceSplitPlacement::Before;
    parent->axis = axis;
    parent->first = insertBefore ? sourceGroup : targetNode;
    parent->second = insertBefore ? targetNode : sourceGroup;
    parent->ratio = firstChildRatio;
    DUCT_TRY(setAttachment(targetAttachment, sourceAttachment.parent));
    std::optional<EditorWorkspaceRootChange> vacatedRoot;
    if (parentAttachment.kind == WorkspaceNodeAttachmentKind::DetachedRoot) {
        vacatedRoot = EditorWorkspaceRootChange{.previousRoot = sourceAttachment.parent,
                                                .replacementRoot = sibling};
    }
    std::optional<EditorWorkspaceRootChange> occupiedRoot;
    if (targetAttachment.kind == WorkspaceNodeAttachmentKind::DetachedRoot) {
        occupiedRoot = EditorWorkspaceRootChange{.previousRoot = targetNode,
                                                 .replacementRoot = sourceAttachment.parent};
    }
    return Result<EditorWorkspacePaneSplit>::Ok({
        .paneGroup = sourceGroup,
        .split = sourceAttachment.parent,
        .vacatedRoot = vacatedRoot,
        .occupiedRoot = occupiedRoot,
    });
}

} // namespace duct::editor
