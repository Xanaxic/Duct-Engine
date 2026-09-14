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

namespace duct::editor::workspace {

namespace {

enum class NodeAttachmentKind : std::uint8_t {
    DetachedRoot,
    FloatingRoot,
    FirstChild,
    SecondChild,
};

struct NodeAttachment {
    NodeAttachmentKind kind = NodeAttachmentKind::FloatingRoot;
    NodeId parent{};
    std::size_t floatingRootIndex = 0;
};

enum class NodeVisitState : std::uint8_t {
    Unvisited,
    Visiting,
    Complete,
};

struct NodeNormalization {
    std::optional<NodeId> retainedNode;
    std::size_t viewportCount = 0;
};

struct NodeTraversalFrame {
    NodeId node;
    bool expanded = false;
};

struct CanonicalSplitRatios {
    float parent = 0.5F;
    float nested = 0.5F;
};

[[nodiscard]] auto ResolveNodeIndex(NodeId node, std::size_t nodeCount) -> Result<std::size_t> {
    if (!node.IsValid() || static_cast<std::size_t>(node.Value()) > nodeCount) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                        "Workspace normalization references an unknown node",
                                        ErrorSubsystem::Editor);
    }
    return Result<std::size_t>::Ok(static_cast<std::size_t>(node.Value() - 1U));
}

[[nodiscard]] auto CanonicalizeSplitRatios(float parentRatio, float nestedRatio)
    -> Result<CanonicalSplitRatios> {
    const double firstExtent = static_cast<double>(parentRatio) * static_cast<double>(nestedRatio);
    const double middleExtent =
        static_cast<double>(parentRatio) * (1.0 - static_cast<double>(nestedRatio));
    const double remainingExtent = 1.0 - firstExtent;
    const float canonicalParentRatio = static_cast<float>(firstExtent);
    const float canonicalNestedRatio = static_cast<float>(middleExtent / remainingExtent);
    if (!std::isfinite(canonicalParentRatio) || canonicalParentRatio <= 0.0F ||
        canonicalParentRatio >= 1.0F || !std::isfinite(canonicalNestedRatio) ||
        canonicalNestedRatio <= 0.0F || canonicalNestedRatio >= 1.0F) {
        return Result<CanonicalSplitRatios>::Err(
            ErrorCode::InvalidData,
            "Workspace normalization cannot preserve same-axis split extents",
            ErrorSubsystem::Editor);
    }
    return Result<CanonicalSplitRatios>::Ok(
        {.parent = canonicalParentRatio, .nested = canonicalNestedRatio});
}

[[nodiscard]] auto ResolveTreeNormalization(NodeId root, std::span<const Node> nodes,
                                            std::vector<NodeVisitState>& visitStates,
                                            std::vector<NodeNormalization>& normalizationByNode,
                                            std::unordered_set<std::string>& paneKeys)
    -> Result<NodeNormalization> {
    std::vector<NodeTraversalFrame> pending{{.node = root}};
    while (!pending.empty()) {
        const auto frame = pending.back();
        pending.pop_back();
        auto indexResult = ResolveNodeIndex(frame.node, nodes.size());
        if (indexResult.IsErr()) {
            return Result<NodeNormalization>::Err(std::move(indexResult).TakeError());
        }
        const auto index = indexResult.Unwrap();
        auto& visitState = visitStates[index];
        const auto& content = nodes[index].content;

        if (!frame.expanded) {
            if (visitState != NodeVisitState::Unvisited) {
                return Result<NodeNormalization>::Err(
                    ErrorCode::InvalidData,
                    "Workspace normalization requires every node to belong to one product tree",
                    ErrorSubsystem::Editor);
            }
            visitState = NodeVisitState::Visiting;
            pending.push_back({.node = frame.node, .expanded = true});

            if (const auto* group = std::get_if<PaneGroup>(&content)) {
                if (group->tabs.empty()) {
                    continue;
                }
                std::unordered_set<std::string> groupPaneKeys;
                bool activePaneFound = false;
                for (const auto& pane : group->tabs) {
                    if (!groupPaneKeys.insert(pane.value).second) {
                        return Result<NodeNormalization>::Err(
                            ErrorCode::InvalidData,
                            "Workspace normalization found a duplicate pane in one group",
                            ErrorSubsystem::Editor);
                    }
                    if (!paneKeys.insert(pane.value).second) {
                        return Result<NodeNormalization>::Err(
                            ErrorCode::InvalidData,
                            "Workspace normalization found a pane in more than one group",
                            ErrorSubsystem::Editor);
                    }
                    activePaneFound = activePaneFound || pane == group->activePane;
                }
                if (!activePaneFound) {
                    return Result<NodeNormalization>::Err(
                        ErrorCode::InvalidData,
                        "Workspace normalization requires an active pane in every retained group",
                        ErrorSubsystem::Editor);
                }
                continue;
            }

            const auto* split = std::get_if<BinarySplit>(&content);
            if (split == nullptr) {
                continue;
            }
            if (!IsSplitAxis(split->axis)) {
                return Result<NodeNormalization>::Err(
                    ErrorCode::InvalidData, "Workspace normalization found an invalid split axis",
                    ErrorSubsystem::Editor);
            }
            if (!std::isfinite(split->ratio) || split->ratio <= 0.0F || split->ratio >= 1.0F) {
                return Result<NodeNormalization>::Err(
                    ErrorCode::InvalidData, "Workspace normalization found an invalid split ratio",
                    ErrorSubsystem::Editor);
            }
            if (split->first == split->second) {
                return Result<NodeNormalization>::Err(
                    ErrorCode::InvalidData,
                    "Workspace normalization requires different split children",
                    ErrorSubsystem::Editor);
            }
            pending.push_back({.node = split->second});
            pending.push_back({.node = split->first});
            continue;
        }

        auto& normalization = normalizationByNode[index];
        if (std::holds_alternative<ViewportLeaf>(content)) {
            normalization.retainedNode = frame.node;
            normalization.viewportCount = 1U;
        } else if (const auto* group = std::get_if<PaneGroup>(&content)) {
            if (!group->tabs.empty()) {
                normalization.retainedNode = frame.node;
            }
        } else {
            const auto& split = std::get<BinarySplit>(content);
            auto firstIndexResult = ResolveNodeIndex(split.first, nodes.size());
            if (firstIndexResult.IsErr()) {
                return Result<NodeNormalization>::Err(std::move(firstIndexResult).TakeError());
            }
            auto secondIndexResult = ResolveNodeIndex(split.second, nodes.size());
            if (secondIndexResult.IsErr()) {
                return Result<NodeNormalization>::Err(std::move(secondIndexResult).TakeError());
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
        visitState = NodeVisitState::Complete;
    }

    return ResolveNodeIndex(root, nodes.size()).Map([&](auto rootIndex) {
        return normalizationByNode[rootIndex];
    });
}

[[nodiscard]] auto RemapNode(NodeId source, std::span<const NodeNormalization> normalizationByNode,
                             std::span<const NodeId> normalizedNodeIds) -> Result<NodeId> {
    auto sourceIndexResult = ResolveNodeIndex(source, normalizationByNode.size());
    if (sourceIndexResult.IsErr()) {
        return Result<NodeId>::Err(std::move(sourceIndexResult).TakeError());
    }
    const auto& retainedNode = normalizationByNode[sourceIndexResult.Unwrap()].retainedNode;
    if (!retainedNode.has_value()) {
        return Result<NodeId>::Err(ErrorCode::InvalidData,
                                   "Workspace normalization cannot map an empty subtree",
                                   ErrorSubsystem::Editor);
    }
    auto retainedNodeIndexResult = ResolveNodeIndex(*retainedNode, normalizedNodeIds.size());
    if (retainedNodeIndexResult.IsErr()) {
        return Result<NodeId>::Err(std::move(retainedNodeIndexResult).TakeError());
    }
    const auto normalized = normalizedNodeIds[retainedNodeIndexResult.Unwrap()];
    if (!normalized.IsValid()) {
        return Result<NodeId>::Err(ErrorCode::InvalidData,
                                   "Workspace normalization lost a retained node mapping",
                                   ErrorSubsystem::Editor);
    }
    return Result<NodeId>::Ok(normalized);
}

[[nodiscard]] auto FindUniqueNodeAttachment(const Layout& layout, NodeId node,
                                            NodeId excludedParent = {}) -> Result<NodeAttachment> {
    std::optional<NodeAttachment> attachment;
    bool hasMultipleAttachments = false;
    const auto record = [&](NodeAttachment candidate) {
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
        record({.kind = NodeAttachmentKind::FloatingRoot, .floatingRootIndex = index});
    }
    for (const auto& candidate : layout.nodes.Nodes()) {
        if (candidate.id == excludedParent) {
            continue;
        }
        const auto* split = std::get_if<BinarySplit>(&candidate.content);
        if (split == nullptr) {
            continue;
        }
        if (split->first == node) {
            record({.kind = NodeAttachmentKind::FirstChild, .parent = candidate.id});
        }
        if (split->second == node) {
            record({.kind = NodeAttachmentKind::SecondChild, .parent = candidate.id});
        }
    }
    if (!attachment.has_value()) {
        attachment = NodeAttachment{.kind = NodeAttachmentKind::DetachedRoot};
    }
    if (hasMultipleAttachments) {
        return Result<NodeAttachment>::Err(
            ErrorCode::InvalidData,
            "Workspace layout operation node must have exactly one tree attachment",
            ErrorSubsystem::Editor);
    }
    return Result<NodeAttachment>::Ok(*attachment);
}

[[nodiscard]] auto NextActivePane(const PaneGroup& group, std::size_t removedIndex)
    -> PaneStableKey {
    if (group.activePane != group.tabs[removedIndex]) {
        return group.activePane;
    }
    if (removedIndex + 1U < group.tabs.size()) {
        return group.tabs[removedIndex + 1U];
    }
    return group.tabs[removedIndex - 1U];
}

[[nodiscard]] auto PaneGroupContainsActivePane(const PaneGroup& group) -> bool {
    return std::ranges::find(group.tabs, group.activePane) != group.tabs.end();
}

} // namespace

auto NodeArena::ResolveNode(NodeId id) -> Result<std::reference_wrapper<Node>> {
    if (!id.IsValid() || static_cast<std::size_t>(id.Value()) > nodes_.size()) {
        return Result<std::reference_wrapper<Node>>::Err(
            ErrorCode::InvalidData, "Workspace layout operation references an unknown node",
            ErrorSubsystem::Editor);
    }
    return Result<std::reference_wrapper<Node>>::Ok(
        std::ref(nodes_[static_cast<std::size_t>(id.Value() - 1U)]));
}

NodeRemap::NodeRemap(std::vector<NodeId> normalizedNodeIds)
    : normalizedNodeIds_(std::move(normalizedNodeIds)) {}

auto NodeRemap::Resolve(NodeId sourceNodeId) const -> Result<NodeId> {
    if (!sourceNodeId.IsValid() ||
        static_cast<std::size_t>(sourceNodeId.Value()) > normalizedNodeIds_.size()) {
        return Result<NodeId>::Err(ErrorCode::InvalidData,
                                   "Workspace node remap references an unknown source node",
                                   ErrorSubsystem::Editor);
    }
    const auto normalizedNodeId =
        normalizedNodeIds_[static_cast<std::size_t>(sourceNodeId.Value() - 1U)];
    if (!normalizedNodeId.IsValid()) {
        return Result<NodeId>::Err(ErrorCode::InvalidData,
                                   "Workspace node remap source has no retained product node",
                                   ErrorSubsystem::Editor);
    }
    return Result<NodeId>::Ok(normalizedNodeId);
}

auto SubtreeContainsNode(const Layout& layout, NodeId root, NodeId candidate) -> Result<bool> {
    const std::size_t nodeCount = layout.nodes.Nodes().size();
    const auto nodeIsKnown = [nodeCount](NodeId node) {
        return node.IsValid() && static_cast<std::size_t>(node.Value()) <= nodeCount;
    };
    if (!nodeIsKnown(root) || !nodeIsKnown(candidate)) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "Workspace subtree query references an unknown node",
                                 ErrorSubsystem::Editor);
    }

    std::vector<bool> visited(nodeCount, false);
    std::vector<NodeId> pending{root};
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        if (!nodeIsKnown(current)) {
            return Result<bool>::Err(ErrorCode::InvalidData,
                                     "Workspace subtree query references an unknown node",
                                     ErrorSubsystem::Editor);
        }
        const std::size_t nodeIndex = static_cast<std::size_t>(current.Value() - 1U);
        if (visited[nodeIndex]) {
            return Result<bool>::Err(ErrorCode::InvalidData,
                                     "Workspace subtree query found a repeated node",
                                     ErrorSubsystem::Editor);
        }
        visited[nodeIndex] = true;
        if (current == candidate) {
            return Result<bool>::Ok(true);
        }
        if (const auto* split =
                std::get_if<BinarySplit>(&layout.nodes.Nodes()[nodeIndex].content)) {
            pending.push_back(split->second);
            pending.push_back(split->first);
        }
    }
    return Result<bool>::Ok(false);
}

auto NormalizeLayout(Layout& layout, std::span<const NodeId> productRoots,
                     std::span<const NodeId> discardedEmptyPaneTrees) -> Result<NodeRemap> {
    const auto sourceNodes = layout.nodes.Nodes();
    std::vector<NodeVisitState> visitStates(sourceNodes.size(), NodeVisitState::Unvisited);
    std::vector<NodeNormalization> normalizationByNode(sourceNodes.size());
    std::unordered_set<std::string> paneKeys;

    if (productRoots.empty()) {
        return Result<NodeRemap>::Err(ErrorCode::InvalidData,
                                      "Workspace normalization requires a main work area root",
                                      ErrorSubsystem::Editor);
    }
    for (std::size_t index = 0; index < productRoots.size(); ++index) {
        auto normalization = ResolveTreeNormalization(productRoots[index], sourceNodes, visitStates,
                                                      normalizationByNode, paneKeys);
        if (normalization.IsErr()) {
            return Result<NodeRemap>::Err(std::move(normalization).TakeError());
        }
        if (index == 0U && (!normalization.Unwrap().retainedNode.has_value() ||
                            normalization.Unwrap().viewportCount != 1U)) {
            return Result<NodeRemap>::Err(
                ErrorCode::InvalidData,
                "Workspace normalization requires one viewport in the main work area tree",
                ErrorSubsystem::Editor);
        }
        if (index != 0U && normalization.Unwrap().viewportCount != 0U) {
            return Result<NodeRemap>::Err(
                ErrorCode::InvalidData,
                "Workspace normalization cannot retain a viewport outside the main work area",
                ErrorSubsystem::Editor);
        }
    }

    for (const auto& floatingRoot : layout.floatingRoots) {
        auto floatingNormalization = ResolveTreeNormalization(
            floatingRoot.root, sourceNodes, visitStates, normalizationByNode, paneKeys);
        if (floatingNormalization.IsErr()) {
            return Result<NodeRemap>::Err(std::move(floatingNormalization).TakeError());
        }
        if (floatingNormalization.Unwrap().viewportCount != 0U) {
            return Result<NodeRemap>::Err(
                ErrorCode::InvalidData,
                "Workspace normalization cannot retain a viewport in a floating tree",
                ErrorSubsystem::Editor);
        }
    }
    for (const auto discardedRoot : discardedEmptyPaneTrees) {
        auto discardedNormalization = ResolveTreeNormalization(
            discardedRoot, sourceNodes, visitStates, normalizationByNode, paneKeys);
        if (discardedNormalization.IsErr()) {
            return Result<NodeRemap>::Err(std::move(discardedNormalization).TakeError());
        }
        if (discardedNormalization.Unwrap().retainedNode.has_value() ||
            discardedNormalization.Unwrap().viewportCount != 0U) {
            return Result<NodeRemap>::Err(
                ErrorCode::InvalidData,
                "Workspace normalization can only discard an explicitly emptied Pane tree",
                ErrorSubsystem::Editor);
        }
    }
    if (std::ranges::find(visitStates, NodeVisitState::Unvisited) != visitStates.end()) {
        return Result<NodeRemap>::Err(
            ErrorCode::InvalidData, "Workspace normalization cannot discard an orphan product node",
            ErrorSubsystem::Editor);
    }

    std::vector<NodeId> normalizedNodeIds(sourceNodes.size());
    std::uint32_t nextNodeId = 1U;
    for (std::size_t index = 0; index < sourceNodes.size(); ++index) {
        if (normalizationByNode[index].retainedNode == sourceNodes[index].id) {
            normalizedNodeIds[index] = NodeId{nextNodeId};
            ++nextNodeId;
        }
    }

    NodeArena normalizedNodes;
    for (std::size_t index = 0; index < sourceNodes.size(); ++index) {
        if (!normalizedNodeIds[index].IsValid()) {
            continue;
        }
        auto content = sourceNodes[index].content;
        if (auto* split = std::get_if<BinarySplit>(&content)) {
            auto first = RemapNode(split->first, normalizationByNode, normalizedNodeIds);
            if (first.IsErr()) {
                return Result<NodeRemap>::Err(std::move(first).TakeError());
            }
            auto second = RemapNode(split->second, normalizationByNode, normalizedNodeIds);
            if (second.IsErr()) {
                return Result<NodeRemap>::Err(std::move(second).TakeError());
            }
            split->first = first.Unwrap();
            split->second = second.Unwrap();
        }
        auto added = normalizedNodes.AddNode(std::move(content));
        if (added.IsErr()) {
            return Result<NodeRemap>::Err(std::move(added).TakeError());
        }
        if (added.Unwrap() != normalizedNodeIds[index]) {
            return Result<NodeRemap>::Err(
                ErrorCode::InvalidData,
                "Workspace normalization produced an inconsistent node mapping",
                ErrorSubsystem::Editor);
        }
    }

    std::vector<FloatingRoot> floatingRoots;
    floatingRoots.reserve(layout.floatingRoots.size());
    for (std::size_t index = 0; index < layout.floatingRoots.size(); ++index) {
        auto sourceRootIndex =
            ResolveNodeIndex(layout.floatingRoots[index].root, normalizationByNode.size());
        if (sourceRootIndex.IsErr()) {
            return Result<NodeRemap>::Err(std::move(sourceRootIndex).TakeError());
        }
        if (!normalizationByNode[sourceRootIndex.Unwrap()].retainedNode.has_value()) {
            continue;
        }
        auto root =
            RemapNode(layout.floatingRoots[index].root, normalizationByNode, normalizedNodeIds);
        if (root.IsErr()) {
            return Result<NodeRemap>::Err(std::move(root).TakeError());
        }
        floatingRoots.push_back({.windowId = layout.floatingRoots[index].windowId,
                                 .root = root.Unwrap(),
                                 .logicalRect = layout.floatingRoots[index].logicalRect});
    }

    std::vector<NodeId> preservedNormalizedRoots;
    preservedNormalizedRoots.reserve(productRoots.size());
    for (const auto sourceRoot : productRoots) {
        const auto sourceIndex = static_cast<std::size_t>(sourceRoot.Value() - 1U);
        if (!normalizationByNode[sourceIndex].retainedNode.has_value()) {
            continue;
        }
        DUCT_TRY_ASSIGN(const auto normalizedRoot,
                        RemapNode(sourceRoot, normalizationByNode, normalizedNodeIds));
        preservedNormalizedRoots.push_back(normalizedRoot);
    }

    // Each rotation removes one same-axis first-child edge and preserves leaf extents. Product
    // subtree boundaries are not rotated into their siblings because their exact membership is
    // part of the workspace contract, not merely equivalent geometry.
    bool splitRotated = false;
    do {
        splitRotated = false;
        for (auto& node : normalizedNodes.nodes_) {
            auto* split = std::get_if<BinarySplit>(&node.content);
            if (split == nullptr) {
                continue;
            }
            const auto nestedSplitNode = split->first;
            if (std::ranges::find(preservedNormalizedRoots, nestedSplitNode) !=
                preservedNormalizedRoots.end()) {
                continue;
            }
            auto nestedIndex = ResolveNodeIndex(nestedSplitNode, normalizedNodes.nodes_.size());
            if (nestedIndex.IsErr()) {
                return Result<NodeRemap>::Err(std::move(nestedIndex).TakeError());
            }
            auto* nestedSplit =
                std::get_if<BinarySplit>(&normalizedNodes.nodes_[nestedIndex.Unwrap()].content);
            if (nestedSplit == nullptr || nestedSplit->axis != split->axis) {
                continue;
            }

            auto ratios = CanonicalizeSplitRatios(split->ratio, nestedSplit->ratio);
            if (ratios.IsErr()) {
                return Result<NodeRemap>::Err(std::move(ratios).TakeError());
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

    std::vector<NodeId> remappedNodeIds(sourceNodes.size());
    for (std::size_t index = 0; index < sourceNodes.size(); ++index) {
        if (!normalizationByNode[index].retainedNode.has_value()) {
            continue;
        }
        auto remapped = RemapNode(sourceNodes[index].id, normalizationByNode, normalizedNodeIds);
        if (remapped.IsErr()) {
            return Result<NodeRemap>::Err(std::move(remapped).TakeError());
        }
        remappedNodeIds[index] = remapped.Unwrap();
    }

    layout = Layout{
        .floatingRoots = std::move(floatingRoots),
        .nodes = std::move(normalizedNodes),
    };
    return Result<NodeRemap>::Ok(NodeRemap(std::move(remappedNodeIds)));
}

auto ActivatePaneTab(Layout& layout, NodeId paneGroup, const PaneStableKey& pane) -> Result<void> {
    auto nodeResult = layout.nodes.ResolveNode(paneGroup);
    if (nodeResult.IsErr()) {
        return Result<void>::Err(std::move(nodeResult).TakeError());
    }
    auto* group = std::get_if<PaneGroup>(&nodeResult.Unwrap().get().content);
    if (group == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Pane tab activation target must be a workspace pane group",
                                 ErrorSubsystem::Editor);
    }
    if (std::ranges::find(group->tabs, pane) == group->tabs.end()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Pane tab activation requires a pane contained by the target group",
            ErrorSubsystem::Editor);
    }
    group->activePane = pane;
    return Result<void>::Ok();
}

auto RemovePaneTab(Layout& layout, NodeId paneGroup, const PaneStableKey& pane)
    -> Result<PaneTabRemoval> {
    auto sourceNodeResult = layout.nodes.ResolveNode(paneGroup);
    if (sourceNodeResult.IsErr()) {
        return Result<PaneTabRemoval>::Err(std::move(sourceNodeResult).TakeError());
    }
    auto* source = std::get_if<PaneGroup>(&sourceNodeResult.Unwrap().get().content);
    if (source == nullptr) {
        return Result<PaneTabRemoval>::Err(ErrorCode::InvalidData,
                                           "Pane removal source must be a workspace Pane group",
                                           ErrorSubsystem::Editor);
    }
    const auto sourcePane = std::ranges::find(source->tabs, pane);
    if (sourcePane == source->tabs.end()) {
        return Result<PaneTabRemoval>::Err(
            ErrorCode::InvalidData, "Pane removal requires a Pane contained by the source group",
            ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(auto attachment, FindUniqueNodeAttachment(layout, paneGroup));
    PaneTabRemoval removal{
        .sourceGroup = paneGroup,
        .sourceIndex = static_cast<std::size_t>(sourcePane - source->tabs.begin()),
    };
    if (attachment.kind == NodeAttachmentKind::FirstChild ||
        attachment.kind == NodeAttachmentKind::SecondChild) {
        auto parentNode = layout.nodes.ResolveNode(attachment.parent);
        if (parentNode.IsErr()) {
            return Result<PaneTabRemoval>::Err(std::move(parentNode).TakeError());
        }
        const auto* parent = std::get_if<BinarySplit>(&parentNode.Unwrap().get().content);
        if (parent == nullptr) {
            return Result<PaneTabRemoval>::Err(
                ErrorCode::InvalidData, "Pane removal parent must remain a workspace binary split",
                ErrorSubsystem::Editor);
        }
        const bool sourceIsFirst = attachment.kind == NodeAttachmentKind::FirstChild;
        removal.parentSplit = PaneTabParentSplit{
            .siblingNode = sourceIsFirst ? parent->second : parent->first,
            .axis = parent->axis,
            .placement = sourceIsFirst ? SplitPlacement::Before : SplitPlacement::After,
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
    return Result<PaneTabRemoval>::Ok(std::move(removal));
}

auto ExtractPaneTab(Layout& layout, NodeId sourceGroup, const PaneStableKey& pane)
    -> Result<NodeId> {
    DUCT_TRY_ASSIGN(auto ignored, RemovePaneTab(layout, sourceGroup, pane));
    (void)ignored;
    return layout.nodes.AddNode(PaneGroup{.tabs = {pane}, .activePane = pane});
}

auto ExtractPaneGroup(Layout& layout, NodeId sourceGroup) -> Result<NodeId> {
    DUCT_TRY_ASSIGN(auto sourceNode, layout.nodes.ResolveNode(sourceGroup));
    auto* source = std::get_if<PaneGroup>(&sourceNode.get().content);
    if (source == nullptr || source->tabs.empty() || !PaneGroupContainsActivePane(*source)) {
        return Result<NodeId>::Err(ErrorCode::InvalidData,
                                   "Pane group extraction requires a valid source group",
                                   ErrorSubsystem::Editor);
    }
    auto extracted = *source;
    source->tabs.clear();
    source->activePane = {};
    return layout.nodes.AddNode(std::move(extracted));
}

auto InsertPaneTab(Layout& layout, NodeId paneGroup, const PaneStableKey& pane,
                   std::size_t destinationIndex) -> Result<void> {
    auto targetNode = layout.nodes.ResolveNode(paneGroup);
    if (targetNode.IsErr()) {
        return Result<void>::Err(std::move(targetNode).TakeError());
    }
    auto* target = std::get_if<PaneGroup>(&targetNode.Unwrap().get().content);
    if (target == nullptr || !PaneGroupContainsActivePane(*target)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Pane insertion target must be a valid workspace Pane group",
                                 ErrorSubsystem::Editor);
    }
    if (destinationIndex > target->tabs.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Pane insertion index is outside the target group",
                                 ErrorSubsystem::Editor);
    }
    if (std::ranges::find(target->tabs, pane) != target->tabs.end()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Pane insertion target already contains the requested Pane",
                                 ErrorSubsystem::Editor);
    }
    target->tabs.insert(target->tabs.begin() + static_cast<std::ptrdiff_t>(destinationIndex), pane);
    target->activePane = pane;
    return Result<void>::Ok();
}

auto SplitPane(Layout& layout, const PaneStableKey& pane, NodeId targetNode, SplitAxis axis,
               SplitPlacement placement, float firstChildRatio) -> Result<PaneSplit> {
    if (!IsSplitAxis(axis) || !IsSplitPlacement(placement) || !std::isfinite(firstChildRatio) ||
        firstChildRatio <= 0.0F || firstChildRatio >= 1.0F) {
        return Result<PaneSplit>::Err(ErrorCode::InvalidData,
                                      "Pane split requires a valid axis, placement, and ratio",
                                      ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto attachment, FindUniqueNodeAttachment(layout, targetNode));
    DUCT_TRY_ASSIGN(auto paneGroup,
                    layout.nodes.AddNode(PaneGroup{.tabs = {pane}, .activePane = pane}));
    const bool insertBefore = placement == SplitPlacement::Before;
    DUCT_TRY_ASSIGN(auto split, layout.nodes.AddNode(BinarySplit{
                                    .axis = axis,
                                    .first = insertBefore ? paneGroup : targetNode,
                                    .second = insertBefore ? targetNode : paneGroup,
                                    .ratio = firstChildRatio,
                                }));

    switch (attachment.kind) {
    case NodeAttachmentKind::DetachedRoot:
        break;
    case NodeAttachmentKind::FloatingRoot:
        layout.floatingRoots[attachment.floatingRootIndex].root = split;
        break;
    case NodeAttachmentKind::FirstChild:
    case NodeAttachmentKind::SecondChild: {
        auto parentNode = layout.nodes.ResolveNode(attachment.parent);
        if (parentNode.IsErr()) {
            return Result<PaneSplit>::Err(std::move(parentNode).TakeError());
        }
        auto* parent = std::get_if<BinarySplit>(&parentNode.Unwrap().get().content);
        if (parent == nullptr) {
            return Result<PaneSplit>::Err(ErrorCode::InvalidData,
                                          "Pane split parent must remain a workspace binary split",
                                          ErrorSubsystem::Editor);
        }
        if (attachment.kind == NodeAttachmentKind::FirstChild) {
            parent->first = split;
        } else {
            parent->second = split;
        }
        break;
    }
    }
    return Result<PaneSplit>::Ok({.paneGroup = paneGroup, .split = split});
}

auto ClearPaneTree(Layout& layout, NodeId root) -> Result<void> {
    std::unordered_set<std::uint32_t> visited;
    std::vector<NodeId> pending{root};
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        if (!visited.insert(current.Value()).second) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Pane tree cleanup requires one unshared product subtree",
                                     ErrorSubsystem::Editor);
        }
        auto node = layout.nodes.ResolveNode(current);
        if (node.IsErr()) {
            return Result<void>::Err(std::move(node).TakeError());
        }
        if (auto* group = std::get_if<PaneGroup>(&node.Unwrap().get().content)) {
            group->tabs.clear();
            group->activePane = {};
            continue;
        }
        auto* split = std::get_if<BinarySplit>(&node.Unwrap().get().content);
        if (split == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Pane tree cleanup cannot include the Viewport",
                                     ErrorSubsystem::Editor);
        }
        pending.push_back(split->second);
        pending.push_back(split->first);
    }
    return Result<void>::Ok();
}

auto MovePaneTab(Layout& layout, NodeId paneGroup, const PaneStableKey& pane,
                 std::size_t destinationIndex) -> Result<void> {
    auto nodeResult = layout.nodes.ResolveNode(paneGroup);
    if (nodeResult.IsErr()) {
        return Result<void>::Err(std::move(nodeResult).TakeError());
    }
    auto* group = std::get_if<PaneGroup>(&nodeResult.Unwrap().get().content);
    if (group == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Pane tab movement target must be a workspace pane group",
                                 ErrorSubsystem::Editor);
    }
    if (destinationIndex >= group->tabs.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Pane tab destination index is outside the target group",
                                 ErrorSubsystem::Editor);
    }
    const auto source = std::ranges::find(group->tabs, pane);
    if (source == group->tabs.end()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Pane tab movement requires a pane contained by the target group",
                                 ErrorSubsystem::Editor);
    }

    const auto sourceIndex = static_cast<std::size_t>(source - group->tabs.begin());
    if (sourceIndex < destinationIndex) {
        std::rotate(source, source + 1, group->tabs.begin() + destinationIndex + 1U);
    } else if (sourceIndex > destinationIndex) {
        std::rotate(group->tabs.begin() + destinationIndex, source, source + 1);
    }
    return Result<void>::Ok();
}

auto TransferPaneTab(Layout& layout, NodeId sourceGroup, NodeId destinationGroup,
                     const PaneStableKey& pane, std::size_t destinationIndex) -> Result<void> {
    if (sourceGroup == destinationGroup) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Pane tab transfer requires different source and destination groups",
            ErrorSubsystem::Editor);
    }

    auto sourceNodeResult = layout.nodes.ResolveNode(sourceGroup);
    if (sourceNodeResult.IsErr()) {
        return Result<void>::Err(std::move(sourceNodeResult).TakeError());
    }
    auto destinationNodeResult = layout.nodes.ResolveNode(destinationGroup);
    if (destinationNodeResult.IsErr()) {
        return Result<void>::Err(std::move(destinationNodeResult).TakeError());
    }
    auto* source = std::get_if<PaneGroup>(&sourceNodeResult.Unwrap().get().content);
    if (source == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Pane tab transfer source must be a workspace pane group",
                                 ErrorSubsystem::Editor);
    }
    auto* destination = std::get_if<PaneGroup>(&destinationNodeResult.Unwrap().get().content);
    if (destination == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Pane tab transfer destination must be a workspace pane group",
                                 ErrorSubsystem::Editor);
    }
    if (!PaneGroupContainsActivePane(*source)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Pane tab transfer source active pane must belong to its group",
                                 ErrorSubsystem::Editor);
    }
    if (!PaneGroupContainsActivePane(*destination)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Pane tab transfer destination active pane must belong to its group",
            ErrorSubsystem::Editor);
    }
    const auto sourcePane = std::ranges::find(source->tabs, pane);
    if (sourcePane == source->tabs.end()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Pane tab transfer requires a pane contained by the source group",
                                 ErrorSubsystem::Editor);
    }
    if (destinationIndex > destination->tabs.size()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Pane tab transfer destination index is outside the insertion range",
            ErrorSubsystem::Editor);
    }
    if (std::ranges::find(destination->tabs, pane) != destination->tabs.end()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Pane tab transfer destination already contains the pane",
                                 ErrorSubsystem::Editor);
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

auto MergePaneGroups(Layout& layout, NodeId sourceGroup, NodeId destinationGroup,
                     std::size_t destinationIndex) -> Result<void> {
    if (sourceGroup == destinationGroup) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Pane group merge requires different source and destination groups",
            ErrorSubsystem::Editor);
    }

    auto sourceNodeResult = layout.nodes.ResolveNode(sourceGroup);
    if (sourceNodeResult.IsErr()) {
        return Result<void>::Err(std::move(sourceNodeResult).TakeError());
    }
    auto destinationNodeResult = layout.nodes.ResolveNode(destinationGroup);
    if (destinationNodeResult.IsErr()) {
        return Result<void>::Err(std::move(destinationNodeResult).TakeError());
    }
    auto* source = std::get_if<PaneGroup>(&sourceNodeResult.Unwrap().get().content);
    if (source == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Pane group merge source must be a workspace pane group",
                                 ErrorSubsystem::Editor);
    }
    auto* destination = std::get_if<PaneGroup>(&destinationNodeResult.Unwrap().get().content);
    if (destination == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Pane group merge destination must be a workspace pane group",
                                 ErrorSubsystem::Editor);
    }
    if (!PaneGroupContainsActivePane(*source)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Pane group merge source active pane must belong to its group",
                                 ErrorSubsystem::Editor);
    }
    if (!PaneGroupContainsActivePane(*destination)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Pane group merge destination active pane must belong to its group",
            ErrorSubsystem::Editor);
    }
    if (destinationIndex > destination->tabs.size()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Pane group merge destination index is outside the insertion range",
            ErrorSubsystem::Editor);
    }
    for (const auto& pane : source->tabs) {
        if (std::ranges::find(destination->tabs, pane) != destination->tabs.end()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Pane group merge destination already contains a source pane",
                                     ErrorSubsystem::Editor);
        }
    }

    destination->tabs.insert(destination->tabs.begin() + destinationIndex, source->tabs.begin(),
                             source->tabs.end());
    destination->activePane = source->activePane;
    source->tabs.clear();
    return Result<void>::Ok();
}

auto SetSplitRatio(Layout& layout, NodeId splitNode, float ratio) -> Result<void> {
    if (!std::isfinite(ratio) || ratio <= 0.0F || ratio >= 1.0F) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Workspace split ratio must be finite and strictly between zero and one",
            ErrorSubsystem::Editor);
    }
    auto node = layout.nodes.ResolveNode(splitNode);
    if (node.IsErr()) {
        return Result<void>::Err(std::move(node).TakeError());
    }
    auto* split = std::get_if<BinarySplit>(&node.Unwrap().get().content);
    if (split == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Workspace split ratio target must identify a binary split",
                                 ErrorSubsystem::Editor);
    }
    split->ratio = ratio;
    return Result<void>::Ok();
}

auto SplitPaneTab(Layout& layout, NodeId sourceGroup, const PaneStableKey& pane, NodeId targetNode,
                  SplitAxis axis, SplitPlacement placement, float firstChildRatio)
    -> Result<PaneTabSplit> {
    if (!IsSplitAxis(axis)) {
        return Result<PaneTabSplit>::Err(ErrorCode::InvalidData, "Pane tab split axis is invalid",
                                         ErrorSubsystem::Editor);
    }
    if (!IsSplitPlacement(placement)) {
        return Result<PaneTabSplit>::Err(
            ErrorCode::InvalidData, "Pane tab split placement is invalid", ErrorSubsystem::Editor);
    }
    if (!std::isfinite(firstChildRatio) || firstChildRatio <= 0.0F || firstChildRatio >= 1.0F) {
        return Result<PaneTabSplit>::Err(
            ErrorCode::InvalidData,
            "Pane tab split ratio must be finite and strictly between zero and one",
            ErrorSubsystem::Editor);
    }

    auto sourceNodeResult = layout.nodes.ResolveNode(sourceGroup);
    if (sourceNodeResult.IsErr()) {
        return Result<PaneTabSplit>::Err(std::move(sourceNodeResult).TakeError());
    }
    auto* source = std::get_if<PaneGroup>(&sourceNodeResult.Unwrap().get().content);
    if (source == nullptr) {
        return Result<PaneTabSplit>::Err(ErrorCode::InvalidData,
                                         "Pane tab split source must be a workspace pane group",
                                         ErrorSubsystem::Editor);
    }
    const auto sourcePane = std::ranges::find(source->tabs, pane);
    if (sourcePane == source->tabs.end()) {
        return Result<PaneTabSplit>::Err(
            ErrorCode::InvalidData, "Pane tab split requires a pane contained by the source group",
            ErrorSubsystem::Editor);
    }
    if (sourceGroup == targetNode && source->tabs.size() <= 1U) {
        return Result<PaneTabSplit>::Err(
            ErrorCode::InvalidData,
            "Pane tab split cannot replace its only source pane with itself",
            ErrorSubsystem::Editor);
    }
    auto sourceAttachment = FindUniqueNodeAttachment(layout, sourceGroup);
    if (sourceAttachment.IsErr()) {
        return Result<PaneTabSplit>::Err(std::move(sourceAttachment).TakeError());
    }
    auto attachmentResult = FindUniqueNodeAttachment(layout, targetNode);
    if (attachmentResult.IsErr()) {
        return Result<PaneTabSplit>::Err(std::move(attachmentResult).TakeError());
    }
    const auto attachment = attachmentResult.Unwrap();
    const auto sourceIndex = static_cast<std::size_t>(sourcePane - source->tabs.begin());
    const bool sourceWillBeEmpty = source->tabs.size() == 1U;
    const auto nextSourceActivePane =
        sourceWillBeEmpty ? PaneStableKey{} : NextActivePane(*source, sourceIndex);

    source->activePane = nextSourceActivePane;
    source->tabs.erase(source->tabs.begin() + sourceIndex);

    auto detachedGroupResult = layout.nodes.AddNode(PaneGroup{.tabs = {pane}, .activePane = pane});
    if (detachedGroupResult.IsErr()) {
        return Result<PaneTabSplit>::Err(std::move(detachedGroupResult).TakeError());
    }
    const auto detachedGroup = detachedGroupResult.Unwrap();
    const bool insertBefore = placement == SplitPlacement::Before;
    auto splitResult = layout.nodes.AddNode(BinarySplit{
        .axis = axis,
        .first = insertBefore ? detachedGroup : targetNode,
        .second = insertBefore ? targetNode : detachedGroup,
        .ratio = firstChildRatio,
    });
    if (splitResult.IsErr()) {
        return Result<PaneTabSplit>::Err(std::move(splitResult).TakeError());
    }
    const auto split = splitResult.Unwrap();

    switch (attachment.kind) {
    case NodeAttachmentKind::DetachedRoot:
        break;
    case NodeAttachmentKind::FloatingRoot:
        layout.floatingRoots[attachment.floatingRootIndex].root = split;
        break;
    case NodeAttachmentKind::FirstChild:
    case NodeAttachmentKind::SecondChild: {
        auto parentResult = layout.nodes.ResolveNode(attachment.parent);
        if (parentResult.IsErr()) {
            return Result<PaneTabSplit>::Err(std::move(parentResult).TakeError());
        }
        auto* parent = std::get_if<BinarySplit>(&parentResult.Unwrap().get().content);
        if (parent == nullptr) {
            return Result<PaneTabSplit>::Err(
                ErrorCode::InvalidData,
                "Pane tab split parent must remain a workspace binary split",
                ErrorSubsystem::Editor);
        }
        if (attachment.kind == NodeAttachmentKind::FirstChild) {
            parent->first = split;
        } else {
            parent->second = split;
        }
        break;
    }
    }

    return Result<PaneTabSplit>::Ok({
        .paneGroup = detachedGroup,
        .split = split,
    });
}

auto SplitPaneGroup(Layout& layout, NodeId sourceGroup, NodeId targetNode, SplitAxis axis,
                    SplitPlacement placement, float firstChildRatio) -> Result<PaneSplit> {
    if (!IsSplitAxis(axis) || !IsSplitPlacement(placement) || !std::isfinite(firstChildRatio) ||
        firstChildRatio <= 0.0F || firstChildRatio >= 1.0F) {
        return Result<PaneSplit>::Err(
            ErrorCode::InvalidData, "Pane group split requires a valid axis, placement, and ratio",
            ErrorSubsystem::Editor);
    }
    if (sourceGroup == targetNode) {
        return Result<PaneSplit>::Err(ErrorCode::InvalidData,
                                      "Pane group split cannot target its own group",
                                      ErrorSubsystem::Editor);
    }
    auto sourceNode = layout.nodes.ResolveNode(sourceGroup);
    if (sourceNode.IsErr()) {
        return Result<PaneSplit>::Err(std::move(sourceNode).TakeError());
    }
    const auto* source = std::get_if<PaneGroup>(&sourceNode.Unwrap().get().content);
    if (source == nullptr || source->tabs.size() < 2U || !PaneGroupContainsActivePane(*source)) {
        return Result<PaneSplit>::Err(
            ErrorCode::InvalidData, "Pane group split source must be a group with two or more tabs",
            ErrorSubsystem::Editor);
    }

    const auto setAttachment = [&](const NodeAttachment& attachment, NodeId node) -> Result<void> {
        switch (attachment.kind) {
        case NodeAttachmentKind::DetachedRoot:
            return Result<void>::Ok();
        case NodeAttachmentKind::FloatingRoot:
            layout.floatingRoots[attachment.floatingRootIndex].root = node;
            return Result<void>::Ok();
        case NodeAttachmentKind::FirstChild:
        case NodeAttachmentKind::SecondChild: {
            DUCT_TRY_ASSIGN(auto attachmentParent, layout.nodes.ResolveNode(attachment.parent));
            auto* parentSplit = std::get_if<BinarySplit>(&attachmentParent.get().content);
            if (parentSplit == nullptr) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Workspace node attachment parent must remain a binary split",
                    ErrorSubsystem::Editor);
            }
            if (attachment.kind == NodeAttachmentKind::FirstChild) {
                parentSplit->first = node;
            } else {
                parentSplit->second = node;
            }
            return Result<void>::Ok();
        }
        }
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Workspace node attachment kind is invalid",
                                 ErrorSubsystem::Editor);
    };
    DUCT_TRY_ASSIGN(auto sourceAttachment, FindUniqueNodeAttachment(layout, sourceGroup));
    const bool sourceWasFloatingRoot = sourceAttachment.kind == NodeAttachmentKind::FloatingRoot;
    if (sourceWasFloatingRoot) {
        layout.floatingRoots.erase(layout.floatingRoots.begin() +
                                   static_cast<std::ptrdiff_t>(sourceAttachment.floatingRootIndex));
        sourceAttachment = {.kind = NodeAttachmentKind::DetachedRoot};
    }
    if (sourceAttachment.kind == NodeAttachmentKind::DetachedRoot) {
        DUCT_TRY_ASSIGN(auto targetAttachment, FindUniqueNodeAttachment(layout, targetNode));
        const bool insertBefore = placement == SplitPlacement::Before;
        DUCT_TRY_ASSIGN(auto split, layout.nodes.AddNode(BinarySplit{
                                        .axis = axis,
                                        .first = insertBefore ? sourceGroup : targetNode,
                                        .second = insertBefore ? targetNode : sourceGroup,
                                        .ratio = firstChildRatio,
                                    }));
        DUCT_TRY(setAttachment(targetAttachment, split));
        std::optional<RootChange> occupiedRoot;
        if (targetAttachment.kind == NodeAttachmentKind::DetachedRoot) {
            occupiedRoot = RootChange{.previousRoot = targetNode, .replacementRoot = split};
        }
        const std::optional<RootChange> vacatedRoot =
            sourceWasFloatingRoot ? std::nullopt
                                  : std::optional{RootChange{.previousRoot = sourceGroup}};
        return Result<PaneSplit>::Ok({
            .paneGroup = sourceGroup,
            .split = split,
            .vacatedRoot = vacatedRoot,
            .occupiedRoot = occupiedRoot,
        });
    }
    DUCT_TRY_ASSIGN(auto parentNode, layout.nodes.ResolveNode(sourceAttachment.parent));
    auto* parent = std::get_if<BinarySplit>(&parentNode.get().content);
    if (parent == nullptr) {
        return Result<PaneSplit>::Err(ErrorCode::InvalidData,
                                      "Pane group detach parent must remain a binary split",
                                      ErrorSubsystem::Editor);
    }
    const NodeId sibling =
        sourceAttachment.kind == NodeAttachmentKind::FirstChild ? parent->second : parent->first;
    DUCT_TRY_ASSIGN(auto parentAttachment,
                    FindUniqueNodeAttachment(layout, sourceAttachment.parent));
    DUCT_TRY(setAttachment(parentAttachment, sibling));
    DUCT_TRY_ASSIGN(auto targetAttachment,
                    FindUniqueNodeAttachment(layout, targetNode, sourceAttachment.parent));
    const bool insertBefore = placement == SplitPlacement::Before;
    parent->axis = axis;
    parent->first = insertBefore ? sourceGroup : targetNode;
    parent->second = insertBefore ? targetNode : sourceGroup;
    parent->ratio = firstChildRatio;
    DUCT_TRY(setAttachment(targetAttachment, sourceAttachment.parent));
    std::optional<RootChange> vacatedRoot;
    if (parentAttachment.kind == NodeAttachmentKind::DetachedRoot) {
        vacatedRoot =
            RootChange{.previousRoot = sourceAttachment.parent, .replacementRoot = sibling};
    }
    std::optional<RootChange> occupiedRoot;
    if (targetAttachment.kind == NodeAttachmentKind::DetachedRoot) {
        occupiedRoot =
            RootChange{.previousRoot = targetNode, .replacementRoot = sourceAttachment.parent};
    }
    return Result<PaneSplit>::Ok({
        .paneGroup = sourceGroup,
        .split = sourceAttachment.parent,
        .vacatedRoot = vacatedRoot,
        .occupiedRoot = occupiedRoot,
    });
}

auto FindNode(const Layout& layout, NodeId nodeId) -> const Node* {
    const auto found = std::ranges::find(layout.nodes.Nodes(), nodeId, &Node::id);
    return found == layout.nodes.Nodes().end() ? nullptr : &*found;
}

auto FindParentSplit(const Layout& layout, NodeId child) -> std::optional<NodeId> {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* split = std::get_if<BinarySplit>(&node.content);
        if (split != nullptr && (split->first == child || split->second == child)) {
            return node.id;
        }
    }
    return std::nullopt;
}

} // namespace duct::editor::workspace
