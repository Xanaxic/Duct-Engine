#include "engine/ui/dgui/dgui_dock_topology.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace duct::dgui {

namespace {

using NodeMap = std::unordered_map<DockSemanticNodeId, const DockSemanticNode*>;

[[nodiscard]] auto FindNode(DockTopologySnapshot& snapshot, DockSemanticNodeId id)
    -> DockSemanticNode* {
    const auto found = std::find_if(snapshot.nodes.begin(), snapshot.nodes.end(),
                                    [id](const auto& node) { return node.id == id; });
    return found != snapshot.nodes.end() ? &*found : nullptr;
}

[[nodiscard]] auto FindNode(const DockTopologySnapshot& snapshot, DockSemanticNodeId id)
    -> const DockSemanticNode* {
    const auto found = std::find_if(snapshot.nodes.begin(), snapshot.nodes.end(),
                                    [id](const auto& node) { return node.id == id; });
    return found != snapshot.nodes.end() ? &*found : nullptr;
}

[[nodiscard]] auto FindParent(const DockTopologySnapshot& snapshot, DockSemanticNodeId child)
    -> std::optional<DockSemanticNodeId> {
    for (const auto& node : snapshot.nodes) {
        const auto* split = std::get_if<DockSplitNode>(&node.content);
        if (split != nullptr && (split->firstChild == child || split->secondChild == child)) {
            return node.id;
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto VisitNode(DockSemanticNodeId id, const NodeMap& nodes,
                             std::unordered_set<DockSemanticNodeId>& visiting,
                             std::unordered_set<DockSemanticNodeId>& visited) -> Result<void> {
    if (visited.contains(id)) {
        return Result<void>::Ok();
    }
    if (!visiting.insert(id).second) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI dock topology contains a cycle",
                                 ErrorSubsystem::Editor);
    }
    const auto found = nodes.find(id);
    if (found == nodes.end()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dock topology references a missing semantic node",
                                 ErrorSubsystem::Editor);
    }
    if (const auto* split = std::get_if<DockSplitNode>(&found->second->content)) {
        auto first = VisitNode(split->firstChild, nodes, visiting, visited);
        if (first.IsErr()) {
            return first;
        }
        auto second = VisitNode(split->secondChild, nodes, visiting, visited);
        if (second.IsErr()) {
            return second;
        }
    }
    visiting.erase(id);
    visited.insert(id);
    return Result<void>::Ok();
}

[[nodiscard]] auto TabIndex(const DockTopologySnapshot& snapshot, DockPaneId pane) -> std::size_t {
    for (const auto& node : snapshot.nodes) {
        const auto* leaf = std::get_if<DockLeafNode>(&node.content);
        if (leaf == nullptr) {
            continue;
        }
        const auto found = std::find(leaf->tabs.begin(), leaf->tabs.end(), pane);
        if (found != leaf->tabs.end()) {
            return static_cast<std::size_t>(std::distance(leaf->tabs.begin(), found));
        }
    }
    return kInvalidDockTabIndex;
}

[[nodiscard]] auto MakePaneEvent(DockTopologyEventKind kind, DockHostId host, DockPaneId pane,
                                 const DockPaneTopology* previous, const DockPaneTopology* current,
                                 const DockTopologySnapshot& previousSnapshot,
                                 const DockTopologySnapshot& currentSnapshot) -> DockTopologyEvent {
    return DockTopologyEvent{
        .kind = kind,
        .host = host,
        .pane = pane,
        .previousNode = previous != nullptr ? previous->semanticNode : std::nullopt,
        .currentNode = current != nullptr ? current->semanticNode : std::nullopt,
        .previousTabIndex = TabIndex(previousSnapshot, pane),
        .currentTabIndex = TabIndex(currentSnapshot, pane),
    };
}

} // namespace

auto ValidateDockTopology(const DockTopologySnapshot& snapshot) -> Result<void> {
    if (!snapshot.host.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dock topology requires a valid host ID",
                                 ErrorSubsystem::Editor);
    }
    if (!snapshot.root.has_value() && !snapshot.nodes.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI dock topology nodes require a root",
                                 ErrorSubsystem::Editor);
    }
    if (snapshot.root.has_value() && !snapshot.root->IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI dock topology root ID must be valid",
                                 ErrorSubsystem::Editor);
    }

    NodeMap nodes;
    std::unordered_map<DockSemanticNodeId, std::size_t> parentCounts;
    for (const auto& node : snapshot.nodes) {
        if (!node.id.IsValid()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DGUI dock semantic node IDs must be valid",
                                     ErrorSubsystem::Editor);
        }
        if (!nodes.emplace(node.id, &node).second) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DGUI dock semantic node IDs must be unique",
                                     ErrorSubsystem::Editor);
        }
        if (const auto* split = std::get_if<DockSplitNode>(&node.content)) {
            if (!split->firstChild.IsValid() || !split->secondChild.IsValid() ||
                split->firstChild == split->secondChild) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "DGUI dock split children must be valid and distinct",
                                         ErrorSubsystem::Editor);
            }
            if (!std::isfinite(split->splitRatio) || split->splitRatio <= 0.0F ||
                split->splitRatio >= 1.0F) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "DGUI dock split ratio must be finite and strictly between zero and one",
                    ErrorSubsystem::Editor);
            }
            ++parentCounts[split->firstChild];
            ++parentCounts[split->secondChild];
        }
    }

    if (snapshot.root.has_value() && !nodes.contains(*snapshot.root)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dock topology root semantic node is missing",
                                 ErrorSubsystem::Editor);
    }
    for (const auto& [id, node] : nodes) {
        static_cast<void>(node);
        const std::size_t expectedParents = snapshot.root == id ? 0U : 1U;
        if (parentCounts[id] != expectedParents) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "DGUI dock topology must be one connected tree with unique parents",
                ErrorSubsystem::Editor);
        }
    }

    if (snapshot.root.has_value()) {
        std::unordered_set<DockSemanticNodeId> visiting;
        std::unordered_set<DockSemanticNodeId> visited;
        auto traversal = VisitNode(*snapshot.root, nodes, visiting, visited);
        if (traversal.IsErr()) {
            return traversal;
        }
        if (visited.size() != nodes.size()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DGUI dock topology contains disconnected nodes",
                                     ErrorSubsystem::Editor);
        }
    }

    std::unordered_map<DockPaneId, const DockPaneTopology*> panes;
    for (const auto& pane : snapshot.panes) {
        if (!pane.id.IsValid()) {
            return Result<void>::Err(ErrorCode::InvalidData, "DGUI dock pane IDs must be valid",
                                     ErrorSubsystem::Editor);
        }
        if (!panes.emplace(pane.id, &pane).second) {
            return Result<void>::Err(ErrorCode::InvalidData, "DGUI dock pane IDs must be unique",
                                     ErrorSubsystem::Editor);
        }
        if (pane.docked && pane.rawFloating) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "A DGUI dock pane cannot be docked and raw floating simultaneously",
                ErrorSubsystem::Editor);
        }
        if (pane.semanticNode.has_value() && !nodes.contains(*pane.semanticNode)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DGUI dock pane references a missing semantic node",
                                     ErrorSubsystem::Editor);
        }
        if (pane.docked && !pane.semanticNode.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "A docked DGUI pane requires a semantic node",
                                     ErrorSubsystem::Editor);
        }
    }

    std::unordered_map<DockPaneId, DockSemanticNodeId> leafMembership;
    std::size_t persistentLeafCount = 0;
    for (const auto& node : snapshot.nodes) {
        const auto* leaf = std::get_if<DockLeafNode>(&node.content);
        if (leaf == nullptr) {
            continue;
        }
        if (leaf->persistent && ++persistentLeafCount > 1) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "A DGUI dock host may contain only one persistent central leaf",
                ErrorSubsystem::Editor);
        }
        std::unordered_set<DockPaneId> localTabs;
        for (const auto pane : leaf->tabs) {
            if (!pane.IsValid() || !localTabs.insert(pane).second ||
                !leafMembership.emplace(pane, node.id).second) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "DGUI dock leaf tabs must contain unique valid pane IDs",
                                         ErrorSubsystem::Editor);
            }
            const auto foundPane = panes.find(pane);
            if (foundPane == panes.end() || !foundPane->second->docked ||
                foundPane->second->semanticNode != node.id) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "DGUI dock leaf membership must match docked pane topology",
                    ErrorSubsystem::Editor);
            }
        }
        if (leaf->tabs.empty()) {
            if (leaf->activeTab.has_value()) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "An empty DGUI dock leaf cannot have an active tab",
                                         ErrorSubsystem::Editor);
            }
        } else if (!leaf->activeTab.has_value() || !localTabs.contains(*leaf->activeTab)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "A populated DGUI dock leaf requires an active member tab",
                                     ErrorSubsystem::Editor);
        }
    }

    for (const auto& pane : snapshot.panes) {
        if (pane.semanticNode.has_value()) {
            const auto* semanticNode = nodes.at(*pane.semanticNode);
            if (!std::holds_alternative<DockLeafNode>(semanticNode->content)) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "A DGUI dock pane semantic node must reference a leaf",
                                         ErrorSubsystem::Editor);
            }
        }
        const auto membership = leafMembership.find(pane.id);
        if (pane.docked && membership == leafMembership.end()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Every docked DGUI pane must appear in exactly one semantic leaf",
                ErrorSubsystem::Editor);
        }
        if (!pane.docked && membership != leafMembership.end()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "A non-docked DGUI pane cannot remain in a semantic leaf",
                                     ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

auto ClassifyDockHost(const DockTopologySnapshot& snapshot) noexcept -> DockHostClassification {
    return snapshot.panes.empty() ? DockHostClassification::Empty
                                  : DockHostClassification::Populated;
}

auto CanonicalizeDockTopology(const DockTopologySnapshot& snapshot)
    -> Result<DockTopologySnapshot> {
    DUCT_TRY(ValidateDockTopology(snapshot));

    DockTopologySnapshot canonical{
        .host = snapshot.host,
        .panes = snapshot.panes,
    };
    if (!snapshot.root.has_value()) {
        return Result<DockTopologySnapshot>::Ok(std::move(canonical));
    }

    std::unordered_map<DockSemanticNodeId, DockSemanticNode> retained;
    std::function<Result<std::optional<DockSemanticNodeId>>(DockSemanticNodeId)> canonicalizeNode;
    canonicalizeNode = [&](DockSemanticNodeId id) -> Result<std::optional<DockSemanticNodeId>> {
        const auto* node = FindNode(snapshot, id);
        if (node == nullptr) {
            return Result<std::optional<DockSemanticNodeId>>::Err(
                ErrorCode::InvalidData,
                "DGUI dock canonicalization encountered a missing semantic node",
                ErrorSubsystem::Editor);
        }
        if (const auto* leaf = std::get_if<DockLeafNode>(&node->content)) {
            if (leaf->tabs.empty() && !leaf->persistent) {
                return Result<std::optional<DockSemanticNodeId>>::Ok(std::nullopt);
            }
            retained.emplace(id, *node);
            return Result<std::optional<DockSemanticNodeId>>::Ok(id);
        }

        const auto& split = std::get<DockSplitNode>(node->content);
        auto first = canonicalizeNode(split.firstChild);
        if (first.IsErr()) {
            return first;
        }
        auto second = canonicalizeNode(split.secondChild);
        if (second.IsErr()) {
            return second;
        }
        if (!first.Unwrap().has_value()) {
            return second;
        }
        if (!second.Unwrap().has_value()) {
            return first;
        }

        auto retainedSplit = *node;
        auto& content = std::get<DockSplitNode>(retainedSplit.content);
        content.firstChild = *first.Unwrap();
        content.secondChild = *second.Unwrap();
        retained.emplace(id, std::move(retainedSplit));
        return Result<std::optional<DockSemanticNodeId>>::Ok(id);
    };

    auto root = canonicalizeNode(*snapshot.root);
    if (root.IsErr()) {
        return Result<DockTopologySnapshot>::Err(std::move(root).TakeError());
    }
    canonical.root = root.Unwrap();
    canonical.nodes.reserve(retained.size());
    for (const auto& node : snapshot.nodes) {
        const auto found = retained.find(node.id);
        if (found != retained.end()) {
            canonical.nodes.push_back(std::move(found->second));
        }
    }

    auto canonicalValidation = ValidateDockTopology(canonical);
    if (canonicalValidation.IsErr()) {
        return Result<DockTopologySnapshot>::Err(
            std::move(canonicalValidation)
                .TakeError()
                .WithContext("Canonical DGUI dock topology violated its contract"));
    }
    return Result<DockTopologySnapshot>::Ok(std::move(canonical));
}

auto InsertDockPaneRelative(const DockTopologySnapshot& snapshot,
                            const DockPaneInsertion& insertion) -> Result<DockTopologyMutation> {
    DUCT_TRY(ValidateDockTopology(snapshot));
    if (!insertion.pane.IsValid() || !insertion.sibling.IsValid() ||
        insertion.pane == insertion.sibling ||
        std::ranges::find(snapshot.panes, insertion.pane, &DockPaneTopology::id) !=
            snapshot.panes.end()) {
        return Result<DockTopologyMutation>::Err(
            ErrorCode::InvalidData,
            "DGUI dock pane insertion requires distinct new and existing pane IDs",
            ErrorSubsystem::Editor);
    }

    const auto siblingRecord =
        std::ranges::find(snapshot.panes, insertion.sibling, &DockPaneTopology::id);
    if (siblingRecord == snapshot.panes.end() || !siblingRecord->docked ||
        siblingRecord->rawFloating || !siblingRecord->semanticNode.has_value()) {
        return Result<DockTopologyMutation>::Err(
            ErrorCode::InvalidData, "DGUI dock pane insertion requires a docked sibling pane",
            ErrorSubsystem::Editor);
    }

    DockTopologyMutation mutation;
    mutation.next = snapshot;
    auto* siblingNode = FindNode(mutation.next, *siblingRecord->semanticNode);
    auto* siblingLeaf =
        siblingNode != nullptr ? std::get_if<DockLeafNode>(&siblingNode->content) : nullptr;
    if (siblingLeaf == nullptr ||
        std::ranges::find(siblingLeaf->tabs, insertion.sibling) == siblingLeaf->tabs.end()) {
        return Result<DockTopologyMutation>::Err(
            ErrorCode::InvalidData,
            "DGUI dock pane insertion sibling has no matching leaf membership",
            ErrorSubsystem::Editor);
    }

    if (const auto* tab = std::get_if<DockTabInsertion>(&insertion.placement)) {
        const auto index = std::min(tab->tabIndex, siblingLeaf->tabs.size());
        siblingLeaf->tabs.insert(siblingLeaf->tabs.begin() + static_cast<std::ptrdiff_t>(index),
                                 insertion.pane);
        siblingLeaf->activeTab = insertion.pane;
        mutation.next.panes.push_back({.id = insertion.pane,
                                       .semanticNode = siblingNode->id,
                                       .docked = true,
                                       .rawFloating = false});
    } else {
        const auto& split = std::get<DockSplitInsertion>(insertion.placement);
        if (!split.paneNode.IsValid() || !split.splitNode.IsValid() ||
            split.paneNode == split.splitNode || split.paneNode == siblingNode->id ||
            split.splitNode == siblingNode->id ||
            FindNode(mutation.next, split.paneNode) != nullptr ||
            FindNode(mutation.next, split.splitNode) != nullptr ||
            (split.axis != DockSplitAxis::Horizontal && split.axis != DockSplitAxis::Vertical) ||
            (split.placement != DockSplitPlacement::Before &&
             split.placement != DockSplitPlacement::After) ||
            !std::isfinite(split.paneRatio) || split.paneRatio <= 0.0F || split.paneRatio >= 1.0F) {
            return Result<DockTopologyMutation>::Err(
                ErrorCode::InvalidData,
                "DGUI split insertion requires unused nodes and a valid pane ratio",
                ErrorSubsystem::Editor);
        }

        const auto siblingNodeId = siblingNode->id;
        const auto parent = FindParent(mutation.next, siblingNodeId);
        if (parent.has_value()) {
            auto* parentNode = FindNode(mutation.next, *parent);
            auto* parentSplit =
                parentNode != nullptr ? std::get_if<DockSplitNode>(&parentNode->content) : nullptr;
            if (parentSplit == nullptr) {
                return Result<DockTopologyMutation>::Err(
                    ErrorCode::InvalidData,
                    "DGUI split insertion sibling parent is not a split node",
                    ErrorSubsystem::Editor);
            }
            if (parentSplit->firstChild == siblingNodeId) {
                parentSplit->firstChild = split.splitNode;
            } else {
                parentSplit->secondChild = split.splitNode;
            }
        } else if (mutation.next.root == siblingNodeId) {
            mutation.next.root = split.splitNode;
        } else {
            return Result<DockTopologyMutation>::Err(
                ErrorCode::InvalidData,
                "DGUI split insertion sibling is disconnected from the root",
                ErrorSubsystem::Editor);
        }

        const bool before = split.placement == DockSplitPlacement::Before;
        mutation.next.nodes.push_back({
            .id = split.paneNode,
            .content = DockLeafNode{.tabs = {insertion.pane},
                                    .activeTab = insertion.pane,
                                    .persistent = false},
        });
        mutation.next.nodes.push_back({
            .id = split.splitNode,
            .content =
                DockSplitNode{
                    .axis = split.axis,
                    .firstChild = before ? split.paneNode : siblingNodeId,
                    .secondChild = before ? siblingNodeId : split.paneNode,
                    .splitRatio = before ? split.paneRatio : 1.0F - split.paneRatio,
                },
        });
        mutation.next.panes.push_back({.id = insertion.pane,
                                       .semanticNode = split.paneNode,
                                       .docked = true,
                                       .rawFloating = false});
    }

    std::ranges::sort(mutation.next.nodes, {}, &DockSemanticNode::id);
    std::ranges::sort(mutation.next.panes, {}, &DockPaneTopology::id);
    DUCT_TRY(ValidateDockTopology(mutation.next));
    DUCT_TRY_ASSIGN(mutation.events, DiffDockTopology(snapshot, mutation.next));
    return Result<DockTopologyMutation>::Ok(std::move(mutation));
}

auto RemoveDockPane(const DockTopologySnapshot& snapshot, DockPaneId pane)
    -> Result<DockTopologyMutation> {
    DUCT_TRY(ValidateDockTopology(snapshot));
    if (!pane.IsValid()) {
        return Result<DockTopologyMutation>::Err(ErrorCode::InvalidData,
                                                 "DGUI dock pane removal requires a valid pane ID",
                                                 ErrorSubsystem::Editor);
    }

    DockTopologyMutation mutation;
    mutation.next = snapshot;
    const auto paneRecord = std::find_if(mutation.next.panes.begin(), mutation.next.panes.end(),
                                         [pane](const auto& item) { return item.id == pane; });
    if (paneRecord == mutation.next.panes.end()) {
        return Result<DockTopologyMutation>::Err(ErrorCode::InvalidData,
                                                 "DGUI dock pane removal target does not exist",
                                                 ErrorSubsystem::Editor);
    }
    const auto semanticNode = paneRecord->semanticNode;
    const bool wasDocked = paneRecord->docked;
    mutation.next.panes.erase(paneRecord);

    if (wasDocked) {
        auto* node = FindNode(mutation.next, *semanticNode);
        auto* leaf = node != nullptr ? std::get_if<DockLeafNode>(&node->content) : nullptr;
        if (leaf == nullptr) {
            return Result<DockTopologyMutation>::Err(
                ErrorCode::InvalidData, "DGUI dock pane removal target is not a semantic leaf",
                ErrorSubsystem::Editor);
        }
        const auto tab = std::find(leaf->tabs.begin(), leaf->tabs.end(), pane);
        const std::size_t removedIndex =
            static_cast<std::size_t>(std::distance(leaf->tabs.begin(), tab));
        const bool removedActive = leaf->activeTab == pane;
        leaf->tabs.erase(tab);
        if (removedActive) {
            if (leaf->tabs.empty()) {
                leaf->activeTab.reset();
            } else {
                leaf->activeTab = leaf->tabs[std::min(removedIndex, leaf->tabs.size() - 1)];
            }
        }

        if (leaf->tabs.empty() && !leaf->persistent) {
            const auto parentId = FindParent(mutation.next, *semanticNode);
            if (!parentId.has_value()) {
                std::erase_if(mutation.next.nodes,
                              [semanticNode](const auto& item) { return item.id == semanticNode; });
                mutation.next.root.reset();
            } else {
                const auto* parentNode = FindNode(mutation.next, *parentId);
                const auto* parentSplit = parentNode != nullptr
                                              ? std::get_if<DockSplitNode>(&parentNode->content)
                                              : nullptr;
                if (parentSplit == nullptr) {
                    return Result<DockTopologyMutation>::Err(
                        ErrorCode::InvalidData, "DGUI dock leaf parent must be a split node",
                        ErrorSubsystem::Editor);
                }
                const auto sibling = parentSplit->firstChild == *semanticNode
                                         ? parentSplit->secondChild
                                         : parentSplit->firstChild;
                const auto grandparentId = FindParent(mutation.next, *parentId);
                if (grandparentId.has_value()) {
                    auto* grandparent = FindNode(mutation.next, *grandparentId);
                    auto* split = std::get_if<DockSplitNode>(&grandparent->content);
                    if (split->firstChild == *parentId) {
                        split->firstChild = sibling;
                    } else {
                        split->secondChild = sibling;
                    }
                } else {
                    mutation.next.root = sibling;
                }
                std::erase_if(mutation.next.nodes, [semanticNode, parentId](const auto& item) {
                    return item.id == semanticNode || item.id == *parentId;
                });
                DockTopologyEvent event;
                event.kind = DockTopologyEventKind::DockNodeCollapsed;
                event.host = snapshot.host;
                event.previousNode = parentId;
                event.currentNode = sibling;
                mutation.events.push_back(event);
            }
        }
    }

    if (ClassifyDockHost(snapshot) == DockHostClassification::Populated &&
        ClassifyDockHost(mutation.next) == DockHostClassification::Empty) {
        DockTopologyEvent event;
        event.kind = DockTopologyEventKind::HostBecameEmpty;
        event.host = snapshot.host;
        mutation.events.push_back(event);
    }

    auto canonical = CanonicalizeDockTopology(mutation.next);
    if (canonical.IsErr()) {
        return Result<DockTopologyMutation>::Err(std::move(canonical).TakeError());
    }
    mutation.next = std::move(canonical).Unwrap();
    return Result<DockTopologyMutation>::Ok(std::move(mutation));
}

auto DiffDockTopology(const DockTopologySnapshot& previous, const DockTopologySnapshot& current)
    -> Result<std::vector<DockTopologyEvent>> {
    auto previousValidation = ValidateDockTopology(previous);
    if (previousValidation.IsErr()) {
        return Result<std::vector<DockTopologyEvent>>::Err(
            std::move(previousValidation).TakeError());
    }
    auto currentValidation = ValidateDockTopology(current);
    if (currentValidation.IsErr()) {
        return Result<std::vector<DockTopologyEvent>>::Err(
            std::move(currentValidation).TakeError());
    }
    if (previous.host != current.host) {
        return Result<std::vector<DockTopologyEvent>>::Err(
            ErrorCode::InvalidData, "DGUI dock topology diff requires snapshots from the same host",
            ErrorSubsystem::Editor);
    }

    std::unordered_map<DockPaneId, const DockPaneTopology*> previousPanes;
    std::unordered_map<DockPaneId, const DockPaneTopology*> currentPanes;
    for (const auto& pane : previous.panes) {
        previousPanes.emplace(pane.id, &pane);
    }
    for (const auto& pane : current.panes) {
        currentPanes.emplace(pane.id, &pane);
    }

    std::unordered_set<DockPaneId> paneIds;
    for (const auto& [id, pane] : previousPanes) {
        static_cast<void>(pane);
        paneIds.insert(id);
    }
    for (const auto& [id, pane] : currentPanes) {
        static_cast<void>(pane);
        paneIds.insert(id);
    }

    std::vector<DockTopologyEvent> events;
    for (const auto paneId : paneIds) {
        const auto previousFound = previousPanes.find(paneId);
        const auto currentFound = currentPanes.find(paneId);
        const auto* before = previousFound != previousPanes.end() ? previousFound->second : nullptr;
        const auto* after = currentFound != currentPanes.end() ? currentFound->second : nullptr;
        const bool wasDocked = before != nullptr && before->docked;
        const bool isDocked = after != nullptr && after->docked;

        if (wasDocked && !isDocked) {
            events.push_back(MakePaneEvent(DockTopologyEventKind::PaneUndocked, current.host,
                                           paneId, before, after, previous, current));
        } else if (!wasDocked && isDocked) {
            events.push_back(MakePaneEvent(DockTopologyEventKind::PaneDocked, current.host, paneId,
                                           before, after, previous, current));
        } else if (wasDocked && isDocked && before->semanticNode != after->semanticNode) {
            events.push_back(MakePaneEvent(DockTopologyEventKind::PaneDocked, current.host, paneId,
                                           before, after, previous, current));
        }

        const bool wasRawFloating = before != nullptr && before->rawFloating;
        const bool isRawFloating = after != nullptr && after->rawFloating;
        if (!wasRawFloating && isRawFloating) {
            events.push_back(MakePaneEvent(DockTopologyEventKind::PaneBecameRawFloating,
                                           current.host, paneId, before, after, previous, current));
        }

        if (wasDocked && isDocked && before->semanticNode == after->semanticNode) {
            const auto previousIndex = TabIndex(previous, paneId);
            const auto currentIndex = TabIndex(current, paneId);
            if (previousIndex != currentIndex) {
                events.push_back(MakePaneEvent(DockTopologyEventKind::PaneTabReordered,
                                               current.host, paneId, before, after, previous,
                                               current));
            }
        }
    }

    for (const auto& node : previous.nodes) {
        if (std::holds_alternative<DockSplitNode>(node.content) &&
            FindNode(current, node.id) == nullptr) {
            DockTopologyEvent event;
            event.kind = DockTopologyEventKind::DockNodeCollapsed;
            event.host = current.host;
            event.previousNode = node.id;
            events.push_back(event);
        }
        const auto* previousLeaf = std::get_if<DockLeafNode>(&node.content);
        const auto* currentNode = FindNode(current, node.id);
        const auto* currentLeaf =
            currentNode != nullptr ? std::get_if<DockLeafNode>(&currentNode->content) : nullptr;
        if (previousLeaf != nullptr && currentLeaf != nullptr &&
            previousLeaf->activeTab != currentLeaf->activeTab) {
            DockTopologyEvent event;
            event.kind = DockTopologyEventKind::ActiveTabChanged;
            event.host = current.host;
            event.previousNode = node.id;
            event.currentNode = node.id;
            events.push_back(event);
        }
    }

    if (ClassifyDockHost(previous) == DockHostClassification::Populated &&
        ClassifyDockHost(current) == DockHostClassification::Empty) {
        DockTopologyEvent event;
        event.kind = DockTopologyEventKind::HostBecameEmpty;
        event.host = current.host;
        events.push_back(event);
    }
    return Result<std::vector<DockTopologyEvent>>::Ok(std::move(events));
}

} // namespace duct::dgui
