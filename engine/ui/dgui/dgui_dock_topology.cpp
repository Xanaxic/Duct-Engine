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

template <typename T> [[nodiscard]] auto InvalidTopology(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

using NodeMap = std::unordered_map<DguiDockSemanticNodeId, const DguiDockSemanticNode*>;

[[nodiscard]] auto FindNode(DguiDockTopologySnapshot& snapshot, DguiDockSemanticNodeId id)
    -> DguiDockSemanticNode* {
    const auto found = std::find_if(snapshot.nodes.begin(), snapshot.nodes.end(),
                                    [id](const auto& node) { return node.id == id; });
    return found != snapshot.nodes.end() ? &*found : nullptr;
}

[[nodiscard]] auto FindNode(const DguiDockTopologySnapshot& snapshot, DguiDockSemanticNodeId id)
    -> const DguiDockSemanticNode* {
    const auto found = std::find_if(snapshot.nodes.begin(), snapshot.nodes.end(),
                                    [id](const auto& node) { return node.id == id; });
    return found != snapshot.nodes.end() ? &*found : nullptr;
}

[[nodiscard]] auto FindParent(const DguiDockTopologySnapshot& snapshot,
                              DguiDockSemanticNodeId child)
    -> std::optional<DguiDockSemanticNodeId> {
    for (const auto& node : snapshot.nodes) {
        const auto* split = std::get_if<DguiDockSplitNode>(&node.content);
        if (split != nullptr && (split->firstChild == child || split->secondChild == child)) {
            return node.id;
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto VisitNode(DguiDockSemanticNodeId id, const NodeMap& nodes,
                             std::unordered_set<DguiDockSemanticNodeId>& visiting,
                             std::unordered_set<DguiDockSemanticNodeId>& visited) -> Result<void> {
    if (visited.contains(id)) {
        return Result<void>::Ok();
    }
    if (!visiting.insert(id).second) {
        return InvalidTopology<void>("DGUI dock topology contains a cycle");
    }
    const auto found = nodes.find(id);
    if (found == nodes.end()) {
        return InvalidTopology<void>("DGUI dock topology references a missing semantic node");
    }
    if (const auto* split = std::get_if<DguiDockSplitNode>(&found->second->content)) {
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

[[nodiscard]] auto TabIndex(const DguiDockTopologySnapshot& snapshot, DguiDockPaneId pane)
    -> std::size_t {
    for (const auto& node : snapshot.nodes) {
        const auto* leaf = std::get_if<DguiDockLeafNode>(&node.content);
        if (leaf == nullptr) {
            continue;
        }
        const auto found = std::find(leaf->tabs.begin(), leaf->tabs.end(), pane);
        if (found != leaf->tabs.end()) {
            return static_cast<std::size_t>(std::distance(leaf->tabs.begin(), found));
        }
    }
    return kInvalidDguiDockTabIndex;
}

[[nodiscard]] auto MakePaneEvent(DguiDockTopologyEventKind kind, DguiDockHostId host,
                                 DguiDockPaneId pane, const DguiDockPaneTopology* previous,
                                 const DguiDockPaneTopology* current,
                                 const DguiDockTopologySnapshot& previousSnapshot,
                                 const DguiDockTopologySnapshot& currentSnapshot)
    -> DguiDockTopologyEvent {
    return DguiDockTopologyEvent{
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

auto ValidateDguiDockTopology(const DguiDockTopologySnapshot& snapshot) -> Result<void> {
    if (!snapshot.host.IsValid()) {
        return InvalidTopology<void>("DGUI dock topology requires a valid host ID");
    }
    if (!snapshot.root.has_value() && !snapshot.nodes.empty()) {
        return InvalidTopology<void>("DGUI dock topology nodes require a root");
    }
    if (snapshot.root.has_value() && !snapshot.root->IsValid()) {
        return InvalidTopology<void>("DGUI dock topology root ID must be valid");
    }

    NodeMap nodes;
    std::unordered_map<DguiDockSemanticNodeId, std::size_t> parentCounts;
    for (const auto& node : snapshot.nodes) {
        if (!node.id.IsValid()) {
            return InvalidTopology<void>("DGUI dock semantic node IDs must be valid");
        }
        if (!nodes.emplace(node.id, &node).second) {
            return InvalidTopology<void>("DGUI dock semantic node IDs must be unique");
        }
        if (const auto* split = std::get_if<DguiDockSplitNode>(&node.content)) {
            if (!split->firstChild.IsValid() || !split->secondChild.IsValid() ||
                split->firstChild == split->secondChild) {
                return InvalidTopology<void>("DGUI dock split children must be valid and distinct");
            }
            if (!std::isfinite(split->splitRatio) || split->splitRatio <= 0.0F ||
                split->splitRatio >= 1.0F) {
                return InvalidTopology<void>(
                    "DGUI dock split ratio must be finite and strictly between zero and one");
            }
            ++parentCounts[split->firstChild];
            ++parentCounts[split->secondChild];
        }
    }

    if (snapshot.root.has_value() && !nodes.contains(*snapshot.root)) {
        return InvalidTopology<void>("DGUI dock topology root semantic node is missing");
    }
    for (const auto& [id, node] : nodes) {
        static_cast<void>(node);
        const std::size_t expectedParents = snapshot.root == id ? 0U : 1U;
        if (parentCounts[id] != expectedParents) {
            return InvalidTopology<void>(
                "DGUI dock topology must be one connected tree with unique parents");
        }
    }

    if (snapshot.root.has_value()) {
        std::unordered_set<DguiDockSemanticNodeId> visiting;
        std::unordered_set<DguiDockSemanticNodeId> visited;
        auto traversal = VisitNode(*snapshot.root, nodes, visiting, visited);
        if (traversal.IsErr()) {
            return traversal;
        }
        if (visited.size() != nodes.size()) {
            return InvalidTopology<void>("DGUI dock topology contains disconnected nodes");
        }
    }

    std::unordered_map<DguiDockPaneId, const DguiDockPaneTopology*> panes;
    for (const auto& pane : snapshot.panes) {
        if (!pane.id.IsValid()) {
            return InvalidTopology<void>("DGUI dock pane IDs must be valid");
        }
        if (!panes.emplace(pane.id, &pane).second) {
            return InvalidTopology<void>("DGUI dock pane IDs must be unique");
        }
        if (pane.docked && pane.rawFloating) {
            return InvalidTopology<void>(
                "A DGUI dock pane cannot be docked and raw floating simultaneously");
        }
        if (pane.semanticNode.has_value() && !nodes.contains(*pane.semanticNode)) {
            return InvalidTopology<void>("DGUI dock pane references a missing semantic node");
        }
        if (pane.docked && !pane.semanticNode.has_value()) {
            return InvalidTopology<void>("A docked DGUI pane requires a semantic node");
        }
    }

    std::unordered_map<DguiDockPaneId, DguiDockSemanticNodeId> leafMembership;
    std::size_t persistentLeafCount = 0;
    for (const auto& node : snapshot.nodes) {
        const auto* leaf = std::get_if<DguiDockLeafNode>(&node.content);
        if (leaf == nullptr) {
            continue;
        }
        if (leaf->persistent && ++persistentLeafCount > 1) {
            return InvalidTopology<void>(
                "A DGUI dock host may contain only one persistent central leaf");
        }
        std::unordered_set<DguiDockPaneId> localTabs;
        for (const auto pane : leaf->tabs) {
            if (!pane.IsValid() || !localTabs.insert(pane).second ||
                !leafMembership.emplace(pane, node.id).second) {
                return InvalidTopology<void>(
                    "DGUI dock leaf tabs must contain unique valid pane IDs");
            }
            const auto foundPane = panes.find(pane);
            if (foundPane == panes.end() || !foundPane->second->docked ||
                foundPane->second->semanticNode != node.id) {
                return InvalidTopology<void>(
                    "DGUI dock leaf membership must match docked pane topology");
            }
        }
        if (leaf->tabs.empty()) {
            if (leaf->activeTab.has_value()) {
                return InvalidTopology<void>("An empty DGUI dock leaf cannot have an active tab");
            }
        } else if (!leaf->activeTab.has_value() || !localTabs.contains(*leaf->activeTab)) {
            return InvalidTopology<void>(
                "A populated DGUI dock leaf requires an active member tab");
        }
    }

    for (const auto& pane : snapshot.panes) {
        if (pane.semanticNode.has_value()) {
            const auto* semanticNode = nodes.at(*pane.semanticNode);
            if (!std::holds_alternative<DguiDockLeafNode>(semanticNode->content)) {
                return InvalidTopology<void>(
                    "A DGUI dock pane semantic node must reference a leaf");
            }
        }
        const auto membership = leafMembership.find(pane.id);
        if (pane.docked && membership == leafMembership.end()) {
            return InvalidTopology<void>(
                "Every docked DGUI pane must appear in exactly one semantic leaf");
        }
        if (!pane.docked && membership != leafMembership.end()) {
            return InvalidTopology<void>("A non-docked DGUI pane cannot remain in a semantic leaf");
        }
    }
    return Result<void>::Ok();
}

auto ClassifyDguiDockHost(const DguiDockTopologySnapshot& snapshot) noexcept
    -> DguiDockHostClassification {
    return snapshot.panes.empty() ? DguiDockHostClassification::Empty
                                  : DguiDockHostClassification::Populated;
}

auto CanonicalizeDguiDockTopology(const DguiDockTopologySnapshot& snapshot)
    -> Result<DguiDockTopologySnapshot> {
    auto validation = ValidateDguiDockTopology(snapshot);
    if (validation.IsErr()) {
        return Result<DguiDockTopologySnapshot>::Err(std::move(validation).TakeError());
    }

    DguiDockTopologySnapshot canonical{
        .host = snapshot.host,
        .panes = snapshot.panes,
    };
    if (!snapshot.root.has_value()) {
        return Result<DguiDockTopologySnapshot>::Ok(std::move(canonical));
    }

    std::unordered_map<DguiDockSemanticNodeId, DguiDockSemanticNode> retained;
    std::function<Result<std::optional<DguiDockSemanticNodeId>>(DguiDockSemanticNodeId)>
        canonicalizeNode;
    canonicalizeNode =
        [&](DguiDockSemanticNodeId id) -> Result<std::optional<DguiDockSemanticNodeId>> {
        const auto* node = FindNode(snapshot, id);
        if (node == nullptr) {
            return InvalidTopology<std::optional<DguiDockSemanticNodeId>>(
                "DGUI dock canonicalization encountered a missing semantic node");
        }
        if (const auto* leaf = std::get_if<DguiDockLeafNode>(&node->content)) {
            if (leaf->tabs.empty() && !leaf->persistent) {
                return Result<std::optional<DguiDockSemanticNodeId>>::Ok(std::nullopt);
            }
            retained.emplace(id, *node);
            return Result<std::optional<DguiDockSemanticNodeId>>::Ok(id);
        }

        const auto& split = std::get<DguiDockSplitNode>(node->content);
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
        auto& content = std::get<DguiDockSplitNode>(retainedSplit.content);
        content.firstChild = *first.Unwrap();
        content.secondChild = *second.Unwrap();
        retained.emplace(id, std::move(retainedSplit));
        return Result<std::optional<DguiDockSemanticNodeId>>::Ok(id);
    };

    auto root = canonicalizeNode(*snapshot.root);
    if (root.IsErr()) {
        return Result<DguiDockTopologySnapshot>::Err(std::move(root).TakeError());
    }
    canonical.root = root.Unwrap();
    canonical.nodes.reserve(retained.size());
    for (const auto& node : snapshot.nodes) {
        const auto found = retained.find(node.id);
        if (found != retained.end()) {
            canonical.nodes.push_back(std::move(found->second));
        }
    }

    auto canonicalValidation = ValidateDguiDockTopology(canonical);
    if (canonicalValidation.IsErr()) {
        return Result<DguiDockTopologySnapshot>::Err(
            std::move(canonicalValidation)
                .TakeError()
                .WithContext("Canonical DGUI dock topology violated its contract"));
    }
    return Result<DguiDockTopologySnapshot>::Ok(std::move(canonical));
}

auto InsertDguiDockPaneRelative(const DguiDockTopologySnapshot& snapshot,
                                const DguiDockPaneInsertion& insertion)
    -> Result<DguiDockTopologyMutation> {
    DUCT_TRY(ValidateDguiDockTopology(snapshot));
    if (!insertion.pane.IsValid() || !insertion.sibling.IsValid() ||
        insertion.pane == insertion.sibling ||
        std::ranges::find(snapshot.panes, insertion.pane, &DguiDockPaneTopology::id) !=
            snapshot.panes.end()) {
        return InvalidTopology<DguiDockTopologyMutation>(
            "DGUI dock pane insertion requires distinct new and existing pane IDs");
    }

    const auto siblingRecord =
        std::ranges::find(snapshot.panes, insertion.sibling, &DguiDockPaneTopology::id);
    if (siblingRecord == snapshot.panes.end() || !siblingRecord->docked ||
        siblingRecord->rawFloating || !siblingRecord->semanticNode.has_value()) {
        return InvalidTopology<DguiDockTopologyMutation>(
            "DGUI dock pane insertion requires a docked sibling pane");
    }

    DguiDockTopologyMutation mutation;
    mutation.next = snapshot;
    auto* siblingNode = FindNode(mutation.next, *siblingRecord->semanticNode);
    auto* siblingLeaf =
        siblingNode != nullptr ? std::get_if<DguiDockLeafNode>(&siblingNode->content) : nullptr;
    if (siblingLeaf == nullptr ||
        std::ranges::find(siblingLeaf->tabs, insertion.sibling) == siblingLeaf->tabs.end()) {
        return InvalidTopology<DguiDockTopologyMutation>(
            "DGUI dock pane insertion sibling has no matching leaf membership");
    }

    if (const auto* tab = std::get_if<DguiDockTabInsertion>(&insertion.placement)) {
        const auto index = std::min(tab->tabIndex, siblingLeaf->tabs.size());
        siblingLeaf->tabs.insert(siblingLeaf->tabs.begin() + static_cast<std::ptrdiff_t>(index),
                                 insertion.pane);
        siblingLeaf->activeTab = insertion.pane;
        mutation.next.panes.push_back({.id = insertion.pane,
                                       .semanticNode = siblingNode->id,
                                       .docked = true,
                                       .rawFloating = false});
    } else {
        const auto& split = std::get<DguiDockSplitInsertion>(insertion.placement);
        if (!split.paneNode.IsValid() || !split.splitNode.IsValid() ||
            split.paneNode == split.splitNode || split.paneNode == siblingNode->id ||
            split.splitNode == siblingNode->id ||
            FindNode(mutation.next, split.paneNode) != nullptr ||
            FindNode(mutation.next, split.splitNode) != nullptr ||
            (split.axis != DguiDockSplitAxis::Horizontal &&
             split.axis != DguiDockSplitAxis::Vertical) ||
            (split.placement != DguiDockSplitPlacement::Before &&
             split.placement != DguiDockSplitPlacement::After) ||
            !std::isfinite(split.paneRatio) || split.paneRatio <= 0.0F || split.paneRatio >= 1.0F) {
            return InvalidTopology<DguiDockTopologyMutation>(
                "DGUI split insertion requires unused nodes and a valid pane ratio");
        }

        const auto siblingNodeId = siblingNode->id;
        const auto parent = FindParent(mutation.next, siblingNodeId);
        if (parent.has_value()) {
            auto* parentNode = FindNode(mutation.next, *parent);
            auto* parentSplit = parentNode != nullptr
                                    ? std::get_if<DguiDockSplitNode>(&parentNode->content)
                                    : nullptr;
            if (parentSplit == nullptr) {
                return InvalidTopology<DguiDockTopologyMutation>(
                    "DGUI split insertion sibling parent is not a split node");
            }
            if (parentSplit->firstChild == siblingNodeId) {
                parentSplit->firstChild = split.splitNode;
            } else {
                parentSplit->secondChild = split.splitNode;
            }
        } else if (mutation.next.root == siblingNodeId) {
            mutation.next.root = split.splitNode;
        } else {
            return InvalidTopology<DguiDockTopologyMutation>(
                "DGUI split insertion sibling is disconnected from the root");
        }

        const bool before = split.placement == DguiDockSplitPlacement::Before;
        mutation.next.nodes.push_back({
            .id = split.paneNode,
            .content = DguiDockLeafNode{.tabs = {insertion.pane},
                                        .activeTab = insertion.pane,
                                        .persistent = false},
        });
        mutation.next.nodes.push_back({
            .id = split.splitNode,
            .content =
                DguiDockSplitNode{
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

    std::ranges::sort(mutation.next.nodes, {}, &DguiDockSemanticNode::id);
    std::ranges::sort(mutation.next.panes, {}, &DguiDockPaneTopology::id);
    DUCT_TRY(ValidateDguiDockTopology(mutation.next));
    DUCT_TRY_ASSIGN(mutation.events, DiffDguiDockTopology(snapshot, mutation.next));
    return Result<DguiDockTopologyMutation>::Ok(std::move(mutation));
}

auto RemoveDguiDockPane(const DguiDockTopologySnapshot& snapshot, DguiDockPaneId pane)
    -> Result<DguiDockTopologyMutation> {
    auto validation = ValidateDguiDockTopology(snapshot);
    if (validation.IsErr()) {
        return Result<DguiDockTopologyMutation>::Err(std::move(validation).TakeError());
    }
    if (!pane.IsValid()) {
        return InvalidTopology<DguiDockTopologyMutation>(
            "DGUI dock pane removal requires a valid pane ID");
    }

    DguiDockTopologyMutation mutation;
    mutation.next = snapshot;
    const auto paneRecord = std::find_if(mutation.next.panes.begin(), mutation.next.panes.end(),
                                         [pane](const auto& item) { return item.id == pane; });
    if (paneRecord == mutation.next.panes.end()) {
        return InvalidTopology<DguiDockTopologyMutation>(
            "DGUI dock pane removal target does not exist");
    }
    const auto semanticNode = paneRecord->semanticNode;
    const bool wasDocked = paneRecord->docked;
    mutation.next.panes.erase(paneRecord);

    if (wasDocked) {
        auto* node = FindNode(mutation.next, *semanticNode);
        auto* leaf = node != nullptr ? std::get_if<DguiDockLeafNode>(&node->content) : nullptr;
        if (leaf == nullptr) {
            return InvalidTopology<DguiDockTopologyMutation>(
                "DGUI dock pane removal target is not a semantic leaf");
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
                                              ? std::get_if<DguiDockSplitNode>(&parentNode->content)
                                              : nullptr;
                if (parentSplit == nullptr) {
                    return InvalidTopology<DguiDockTopologyMutation>(
                        "DGUI dock leaf parent must be a split node");
                }
                const auto sibling = parentSplit->firstChild == *semanticNode
                                         ? parentSplit->secondChild
                                         : parentSplit->firstChild;
                const auto grandparentId = FindParent(mutation.next, *parentId);
                if (grandparentId.has_value()) {
                    auto* grandparent = FindNode(mutation.next, *grandparentId);
                    auto* split = std::get_if<DguiDockSplitNode>(&grandparent->content);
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
                DguiDockTopologyEvent event;
                event.kind = DguiDockTopologyEventKind::DockNodeCollapsed;
                event.host = snapshot.host;
                event.previousNode = parentId;
                event.currentNode = sibling;
                mutation.events.push_back(event);
            }
        }
    }

    if (ClassifyDguiDockHost(snapshot) == DguiDockHostClassification::Populated &&
        ClassifyDguiDockHost(mutation.next) == DguiDockHostClassification::Empty) {
        DguiDockTopologyEvent event;
        event.kind = DguiDockTopologyEventKind::HostBecameEmpty;
        event.host = snapshot.host;
        mutation.events.push_back(event);
    }

    auto canonical = CanonicalizeDguiDockTopology(mutation.next);
    if (canonical.IsErr()) {
        return Result<DguiDockTopologyMutation>::Err(std::move(canonical).TakeError());
    }
    mutation.next = std::move(canonical).Unwrap();
    return Result<DguiDockTopologyMutation>::Ok(std::move(mutation));
}

auto DiffDguiDockTopology(const DguiDockTopologySnapshot& previous,
                          const DguiDockTopologySnapshot& current)
    -> Result<std::vector<DguiDockTopologyEvent>> {
    auto previousValidation = ValidateDguiDockTopology(previous);
    if (previousValidation.IsErr()) {
        return Result<std::vector<DguiDockTopologyEvent>>::Err(
            std::move(previousValidation).TakeError());
    }
    auto currentValidation = ValidateDguiDockTopology(current);
    if (currentValidation.IsErr()) {
        return Result<std::vector<DguiDockTopologyEvent>>::Err(
            std::move(currentValidation).TakeError());
    }
    if (previous.host != current.host) {
        return InvalidTopology<std::vector<DguiDockTopologyEvent>>(
            "DGUI dock topology diff requires snapshots from the same host");
    }

    std::unordered_map<DguiDockPaneId, const DguiDockPaneTopology*> previousPanes;
    std::unordered_map<DguiDockPaneId, const DguiDockPaneTopology*> currentPanes;
    for (const auto& pane : previous.panes) {
        previousPanes.emplace(pane.id, &pane);
    }
    for (const auto& pane : current.panes) {
        currentPanes.emplace(pane.id, &pane);
    }

    std::unordered_set<DguiDockPaneId> paneIds;
    for (const auto& [id, pane] : previousPanes) {
        static_cast<void>(pane);
        paneIds.insert(id);
    }
    for (const auto& [id, pane] : currentPanes) {
        static_cast<void>(pane);
        paneIds.insert(id);
    }

    std::vector<DguiDockTopologyEvent> events;
    for (const auto paneId : paneIds) {
        const auto previousFound = previousPanes.find(paneId);
        const auto currentFound = currentPanes.find(paneId);
        const auto* before = previousFound != previousPanes.end() ? previousFound->second : nullptr;
        const auto* after = currentFound != currentPanes.end() ? currentFound->second : nullptr;
        const bool wasDocked = before != nullptr && before->docked;
        const bool isDocked = after != nullptr && after->docked;

        if (wasDocked && !isDocked) {
            events.push_back(MakePaneEvent(DguiDockTopologyEventKind::PaneUndocked, current.host,
                                           paneId, before, after, previous, current));
        } else if (!wasDocked && isDocked) {
            events.push_back(MakePaneEvent(DguiDockTopologyEventKind::PaneDocked, current.host,
                                           paneId, before, after, previous, current));
        } else if (wasDocked && isDocked && before->semanticNode != after->semanticNode) {
            events.push_back(MakePaneEvent(DguiDockTopologyEventKind::PaneDocked, current.host,
                                           paneId, before, after, previous, current));
        }

        const bool wasRawFloating = before != nullptr && before->rawFloating;
        const bool isRawFloating = after != nullptr && after->rawFloating;
        if (!wasRawFloating && isRawFloating) {
            events.push_back(MakePaneEvent(DguiDockTopologyEventKind::PaneBecameRawFloating,
                                           current.host, paneId, before, after, previous, current));
        }

        if (wasDocked && isDocked && before->semanticNode == after->semanticNode) {
            const auto previousIndex = TabIndex(previous, paneId);
            const auto currentIndex = TabIndex(current, paneId);
            if (previousIndex != currentIndex) {
                events.push_back(MakePaneEvent(DguiDockTopologyEventKind::PaneTabReordered,
                                               current.host, paneId, before, after, previous,
                                               current));
            }
        }
    }

    for (const auto& node : previous.nodes) {
        if (std::holds_alternative<DguiDockSplitNode>(node.content) &&
            FindNode(current, node.id) == nullptr) {
            DguiDockTopologyEvent event;
            event.kind = DguiDockTopologyEventKind::DockNodeCollapsed;
            event.host = current.host;
            event.previousNode = node.id;
            events.push_back(event);
        }
        const auto* previousLeaf = std::get_if<DguiDockLeafNode>(&node.content);
        const auto* currentNode = FindNode(current, node.id);
        const auto* currentLeaf =
            currentNode != nullptr ? std::get_if<DguiDockLeafNode>(&currentNode->content) : nullptr;
        if (previousLeaf != nullptr && currentLeaf != nullptr &&
            previousLeaf->activeTab != currentLeaf->activeTab) {
            DguiDockTopologyEvent event;
            event.kind = DguiDockTopologyEventKind::ActiveTabChanged;
            event.host = current.host;
            event.previousNode = node.id;
            event.currentNode = node.id;
            events.push_back(event);
        }
    }

    if (ClassifyDguiDockHost(previous) == DguiDockHostClassification::Populated &&
        ClassifyDguiDockHost(current) == DguiDockHostClassification::Empty) {
        DguiDockTopologyEvent event;
        event.kind = DguiDockTopologyEventKind::HostBecameEmpty;
        event.host = current.host;
        events.push_back(event);
    }
    return Result<std::vector<DguiDockTopologyEvent>>::Ok(std::move(events));
}

} // namespace duct::dgui
