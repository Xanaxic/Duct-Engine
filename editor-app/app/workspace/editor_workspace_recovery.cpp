#include "editor_workspace_recovery.h"

#include "editor_pane_registry.h"
#include "editor_scene_workspace_policy.h"
#include "editor_workspace_layout_ops.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace duct::editor::workspace {

namespace {

[[nodiscard]] constexpr auto HasCapability(PaneCapabilities capabilities,
                                           PaneCapabilities required) noexcept -> bool {
    return (static_cast<std::uint8_t>(capabilities) & static_cast<std::uint8_t>(required)) != 0U;
}

void ReplaceContainerRoot(SceneWorkspaceAnchors& anchors, NodeId oldRoot, NodeId newRoot) {
    if (anchors.mainWorkAreaRoot == oldRoot) {
        anchors.mainWorkAreaRoot = newRoot;
    }
    if (anchors.leftSideRoot == oldRoot) {
        anchors.leftSideRoot = newRoot;
    }
    if (anchors.rightSideRoot == oldRoot) {
        anchors.rightSideRoot = newRoot;
    }
    if (anchors.bottomStrip.root == oldRoot) {
        anchors.bottomStrip.root = newRoot;
    }
}

[[nodiscard]] auto ResolveSplitPlacement(SceneDockPlacement placement) -> Result<SplitPlacement> {
    if (placement == SceneDockPlacement::Left || placement == SceneDockPlacement::Top) {
        return Result<SplitPlacement>::Ok(SplitPlacement::Before);
    }
    if (placement == SceneDockPlacement::Right || placement == SceneDockPlacement::Bottom) {
        return Result<SplitPlacement>::Ok(SplitPlacement::After);
    }
    return Result<SplitPlacement>::Err(ErrorCode::InvalidState,
                                       "Workspace split intent requires a directional placement",
                                       ErrorSubsystem::Editor);
}

[[nodiscard]] constexpr auto RecoveryPlacement(SplitAxis axis, SplitPlacement placement)
    -> std::optional<SceneDockPlacement> {
    if (!IsSplitAxis(axis) || !IsSplitPlacement(placement)) {
        return std::nullopt;
    }
    if (axis == SplitAxis::LeftRight) {
        return placement == SplitPlacement::Before ? SceneDockPlacement::Left
                                                   : SceneDockPlacement::Right;
    }
    return placement == SplitPlacement::Before ? SceneDockPlacement::Top
                                               : SceneDockPlacement::Bottom;
}

[[nodiscard]] auto ClassifyRecoveryTarget(const AcceptedState& accepted,
                                          const SplitRecoveryCandidate& recovery)
    -> Result<SceneDockTarget> {
    const auto placement = RecoveryPlacement(recovery.axis, recovery.placement);
    if (!placement.has_value()) {
        return Result<SceneDockTarget>::Err(ErrorCode::InvalidState,
                                            "Workspace Split recovery identity is invalid",
                                            ErrorSubsystem::Editor);
    }
    const auto* node = FindNode(accepted.layout, recovery.targetNode);
    if (node == nullptr) {
        return Result<SceneDockTarget>::Err(ErrorCode::InvalidState,
                                            "Workspace Split recovery target no longer exists",
                                            ErrorSubsystem::Editor);
    }
    if (std::holds_alternative<PaneGroup>(node->content)) {
        return Result<SceneDockTarget>::Ok(SceneDockPaneTarget{
            .paneGroup = recovery.targetNode,
            .placement = *placement,
        });
    }
    if (recovery.targetNode == accepted.anchors.viewportLeaf) {
        if (*placement == SceneDockPlacement::Left) {
            return Result<SceneDockTarget>::Ok(
                SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = SceneDockEdge::Left});
        }
        if (*placement == SceneDockPlacement::Right) {
            return Result<SceneDockTarget>::Ok(
                SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = SceneDockEdge::Right});
        }
        if (*placement == SceneDockPlacement::Bottom) {
            return Result<SceneDockTarget>::Ok(
                SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = SceneDockEdge::Bottom});
        }
        return Result<SceneDockTarget>::Err(
            ErrorCode::InvalidState,
            "Workspace viewport recovery only accepts Left, Right, or Bottom",
            ErrorSubsystem::Editor);
    }
    return Result<SceneDockTarget>::Err(
        ErrorCode::InvalidState,
        "Workspace Split recovery target no longer identifies a product relationship",
        ErrorSubsystem::Editor);
}

[[nodiscard]] auto CloneFloatingRecoveryNode(const Layout& layout, NodeId source,
                                             std::vector<NodeId>& clonedNodeIds,
                                             std::vector<bool>& visiting, NodeArena& clonedNodes)
    -> Result<NodeId> {
    if (!source.IsValid() || static_cast<std::size_t>(source.Value()) > clonedNodeIds.size()) {
        return Result<NodeId>::Err(ErrorCode::InvalidState,
                                   "Workspace floating recovery references an unknown source node",
                                   ErrorSubsystem::Editor);
    }
    const auto index = static_cast<std::size_t>(source.Value() - 1U);
    if (clonedNodeIds[index].IsValid()) {
        return Result<NodeId>::Ok(clonedNodeIds[index]);
    }
    if (visiting[index]) {
        return Result<NodeId>::Err(ErrorCode::InvalidState,
                                   "Workspace floating recovery cannot clone a cyclic product tree",
                                   ErrorSubsystem::Editor);
    }
    const auto* sourceNode = FindNode(layout, source);
    if (sourceNode == nullptr) {
        return Result<NodeId>::Err(ErrorCode::InvalidState,
                                   "Workspace floating recovery source node does not exist",
                                   ErrorSubsystem::Editor);
    }

    visiting[index] = true;
    NodeContent content;
    if (const auto* group = std::get_if<PaneGroup>(&sourceNode->content)) {
        content = *group;
    } else if (const auto* split = std::get_if<BinarySplit>(&sourceNode->content)) {
        DUCT_TRY_ASSIGN(auto first, CloneFloatingRecoveryNode(layout, split->first, clonedNodeIds,
                                                              visiting, clonedNodes));
        DUCT_TRY_ASSIGN(auto second, CloneFloatingRecoveryNode(layout, split->second, clonedNodeIds,
                                                               visiting, clonedNodes));
        content = BinarySplit{
            .axis = split->axis,
            .first = first,
            .second = second,
            .ratio = split->ratio,
        };
    } else {
        return Result<NodeId>::Err(ErrorCode::InvalidState,
                                   "Workspace floating recovery cannot contain the Viewport",
                                   ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto cloned, clonedNodes.AddNode(std::move(content)));
    visiting[index] = false;
    clonedNodeIds[index] = cloned;
    return Result<NodeId>::Ok(cloned);
}

[[nodiscard]] auto
ProjectFloatingRecoveryNode(const RecoveryTreeBlueprint& blueprint, NodeId source,
                            const std::unordered_set<std::string>& hiddenPaneKeys,
                            const PaneStableKey& activatedPane,
                            std::unordered_set<std::uint32_t>& visiting, NodeArena& destination)
    -> Result<std::optional<NodeId>> {
    if (!visiting.insert(source.Value()).second) {
        return Result<std::optional<NodeId>>::Err(
            ErrorCode::InvalidState, "Workspace floating recovery blueprint contains a cycle",
            ErrorSubsystem::Editor);
    }
    const auto sourceNodeIterator = std::ranges::find(blueprint.nodes.Nodes(), source, &Node::id);
    const auto* sourceNode =
        sourceNodeIterator == blueprint.nodes.Nodes().end() ? nullptr : &*sourceNodeIterator;
    if (sourceNode == nullptr) {
        return Result<std::optional<NodeId>>::Err(
            ErrorCode::InvalidState,
            "Workspace floating recovery blueprint references an unknown node",
            ErrorSubsystem::Editor);
    }

    if (const auto* group = std::get_if<PaneGroup>(&sourceNode->content)) {
        PaneGroup projected;
        for (const auto& pane : group->tabs) {
            if (!hiddenPaneKeys.contains(pane.value)) {
                projected.tabs.push_back(pane);
            }
        }
        visiting.erase(source.Value());
        if (projected.tabs.empty()) {
            return Result<std::optional<NodeId>>::Ok(std::nullopt);
        }
        const auto activated = std::ranges::find(projected.tabs, activatedPane);
        const auto originalActive = std::ranges::find(projected.tabs, group->activePane);
        if (activated != projected.tabs.end()) {
            projected.activePane = activatedPane;
        } else if (originalActive != projected.tabs.end()) {
            projected.activePane = group->activePane;
        } else {
            projected.activePane = projected.tabs.front();
        }
        DUCT_TRY_ASSIGN(auto projectedNode, destination.AddNode(std::move(projected)));
        return Result<std::optional<NodeId>>::Ok(projectedNode);
    }

    const auto* split = std::get_if<BinarySplit>(&sourceNode->content);
    if (split == nullptr) {
        return Result<std::optional<NodeId>>::Err(
            ErrorCode::InvalidState,
            "Workspace floating recovery blueprint cannot contain the Viewport",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto first, ProjectFloatingRecoveryNode(blueprint, split->first, hiddenPaneKeys,
                                                            activatedPane, visiting, destination));
    DUCT_TRY_ASSIGN(auto second,
                    ProjectFloatingRecoveryNode(blueprint, split->second, hiddenPaneKeys,
                                                activatedPane, visiting, destination));
    visiting.erase(source.Value());
    if (!first.has_value()) {
        return Result<std::optional<NodeId>>::Ok(second);
    }
    if (!second.has_value()) {
        return Result<std::optional<NodeId>>::Ok(first);
    }
    DUCT_TRY_ASSIGN(auto projectedNode, destination.AddNode(BinarySplit{
                                            .axis = split->axis,
                                            .first = *first,
                                            .second = *second,
                                            .ratio = split->ratio,
                                        }));
    return Result<std::optional<NodeId>>::Ok(projectedNode);
}

[[nodiscard]] auto FindHiddenPane(const HiddenState& hidden, const PaneStableKey& pane)
    -> std::optional<std::size_t> {
    const auto found = std::ranges::find(hidden.panes, pane, &HiddenPaneState::pane);
    if (found == hidden.panes.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(found - hidden.panes.begin());
}

void RemoveHiddenPane(AcceptedState& candidate, std::size_t hiddenPaneIndex) {
    candidate.hidden.panes.erase(candidate.hidden.panes.begin() +
                                 static_cast<std::ptrdiff_t>(hiddenPaneIndex));
}

[[nodiscard]] auto TryFindVisiblePaneLocation(const Layout& layout, const PaneStableKey& pane)
    -> Result<std::optional<VisiblePaneLocation>> {
    NodeId paneGroup;
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<PaneGroup>(&node.content);
        if (group == nullptr || std::ranges::find(group->tabs, pane) == group->tabs.end()) {
            continue;
        }
        if (paneGroup.IsValid()) {
            return Result<std::optional<VisiblePaneLocation>>::Err(
                ErrorCode::InvalidState, "Workspace Pane lookup found a Pane in multiple groups",
                ErrorSubsystem::Editor);
        }
        paneGroup = node.id;
    }
    if (!paneGroup.IsValid()) {
        return Result<std::optional<VisiblePaneLocation>>::Ok(std::nullopt);
    }

    std::optional<std::size_t> floatingRootIndex;
    for (std::size_t index = 0; index < layout.floatingRoots.size(); ++index) {
        DUCT_TRY_ASSIGN(auto contains,
                        SubtreeContainsNode(layout, layout.floatingRoots[index].root, paneGroup));
        if (!contains) {
            continue;
        }
        if (floatingRootIndex.has_value()) {
            return Result<std::optional<VisiblePaneLocation>>::Err(
                ErrorCode::InvalidState, "Workspace Pane lookup found multiple floating roots",
                ErrorSubsystem::Editor);
        }
        floatingRootIndex = index;
    }
    return Result<std::optional<VisiblePaneLocation>>::Ok(
        VisiblePaneLocation{.paneGroup = paneGroup, .floatingRootIndex = floatingRootIndex});
}

[[nodiscard]] auto CountPanesInTree(const Layout& layout, NodeId root) -> Result<std::size_t> {
    std::size_t paneCount = 0;
    std::unordered_set<std::uint32_t> visited;
    std::vector<NodeId> pending{root};
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        if (!visited.insert(current.Value()).second) {
            return Result<std::size_t>::Err(
                ErrorCode::InvalidState,
                "Workspace floating Pane count found an invalid product tree",
                ErrorSubsystem::Editor);
        }
        const auto* node = FindNode(layout, current);
        if (node == nullptr) {
            return Result<std::size_t>::Err(
                ErrorCode::InvalidState, "Workspace floating Pane count references an unknown node",
                ErrorSubsystem::Editor);
        }
        if (const auto* group = std::get_if<PaneGroup>(&node->content)) {
            paneCount += group->tabs.size();
        } else if (const auto* split = std::get_if<BinarySplit>(&node->content)) {
            pending.push_back(split->second);
            pending.push_back(split->first);
        }
    }
    return Result<std::size_t>::Ok(paneCount);
}

[[nodiscard]] auto TryFindFirstPaneGroupInTree(const Layout& layout, NodeId root)
    -> Result<std::optional<NodeId>> {
    std::unordered_set<std::uint32_t> visited;
    std::vector<NodeId> pending{root};
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        if (!visited.insert(current.Value()).second) {
            return Result<std::optional<NodeId>>::Err(
                ErrorCode::InvalidState,
                "Workspace Pane group lookup found an invalid product tree",
                ErrorSubsystem::Editor);
        }
        const auto* node = FindNode(layout, current);
        if (node == nullptr) {
            return Result<std::optional<NodeId>>::Err(
                ErrorCode::InvalidState, "Workspace Pane group lookup references an unknown node",
                ErrorSubsystem::Editor);
        }
        if (std::holds_alternative<PaneGroup>(node->content)) {
            return Result<std::optional<NodeId>>::Ok(current);
        }
        if (const auto* split = std::get_if<BinarySplit>(&node->content)) {
            pending.push_back(split->second);
            pending.push_back(split->first);
        }
    }
    return Result<std::optional<NodeId>>::Ok(std::nullopt);
}

[[nodiscard]] auto BuildFloatingRecoveryBlueprint(const Layout& layout, NodeId root)
    -> Result<RecoveryTreeBlueprint> {
    std::vector<NodeId> clonedNodeIds(layout.nodes.Nodes().size());
    std::vector<bool> visiting(layout.nodes.Nodes().size(), false);
    NodeArena clonedNodes;
    DUCT_TRY_ASSIGN(auto clonedRoot,
                    CloneFloatingRecoveryNode(layout, root, clonedNodeIds, visiting, clonedNodes));
    return Result<RecoveryTreeBlueprint>::Ok({.root = clonedRoot, .nodes = std::move(clonedNodes)});
}

[[nodiscard]] auto CollectRecoveryPanes(const RecoveryTreeBlueprint& blueprint)
    -> Result<std::vector<PaneStableKey>> {
    std::vector<PaneStableKey> panes;
    for (const auto& node : blueprint.nodes.Nodes()) {
        if (const auto* group = std::get_if<PaneGroup>(&node.content)) {
            panes.insert(panes.end(), group->tabs.begin(), group->tabs.end());
        }
    }
    if (panes.empty()) {
        return Result<std::vector<PaneStableKey>>::Err(
            ErrorCode::InvalidState, "Workspace floating recovery must contain at least one Pane",
            ErrorSubsystem::Editor);
    }
    return Result<std::vector<PaneStableKey>>::Ok(std::move(panes));
}

[[nodiscard]] auto NextFloatingRecoveryGroupId(const HiddenState& hidden)
    -> Result<RecoveryGroupId> {
    std::uint32_t maximumId = 0;
    for (const auto& group : hidden.floatingGroups) {
        maximumId = std::max(maximumId, group.id.Value());
    }
    if (maximumId == std::numeric_limits<std::uint32_t>::max()) {
        return Result<RecoveryGroupId>::Err(
            ErrorCode::InvalidState, "Workspace floating recovery group identity is exhausted",
            ErrorSubsystem::Editor);
    }
    return Result<RecoveryGroupId>::Ok(RecoveryGroupId{maximumId + 1U});
}

[[nodiscard]] auto FindFloatingRecoveryGroup(const HiddenState& hidden, NodeId visibleRoot)
    -> std::optional<std::size_t> {
    for (std::size_t index = 0; index < hidden.floatingGroups.size(); ++index) {
        const auto* visible =
            std::get_if<VisibleFloatingRecoveryPlacement>(&hidden.floatingGroups[index].placement);
        if (visible != nullptr && visible->root == visibleRoot) {
            return index;
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto FindFloatingRecoveryGroup(const HiddenState& hidden, RecoveryGroupId groupId)
    -> std::optional<std::size_t> {
    for (std::size_t index = 0; index < hidden.floatingGroups.size(); ++index) {
        if (hidden.floatingGroups[index].id == groupId) {
            return index;
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto UtilityPaneRank(const PaneStableKey& pane,
                                   const SceneWorkspacePaneKeys& paneKeys) noexcept
    -> std::uint8_t {
    if (pane == paneKeys.assetBrowser) {
        return 0U;
    }
    if (pane == paneKeys.console) {
        return 1U;
    }
    if (pane == paneKeys.output) {
        return 2U;
    }
    return 3U;
}

[[nodiscard]] auto PrepareTabShowCandidate(const AcceptedState& accepted,
                                           std::size_t hiddenPaneIndex, const PaneStableKey& pane,
                                           NodeId paneGroup, std::size_t destinationIndex,
                                           const FrozenPaneRegistry& paneRegistry,
                                           const Geometry& geometry, SizeTier sizeTier)
    -> Result<std::optional<AcceptedState>> {
    (void)geometry;
    (void)sizeTier;
    const std::array movingPanes{pane};
    const SceneDockTarget target = SceneDockPaneTarget{
        .paneGroup = paneGroup,
        .placement = SceneDockPlacement::Tab,
    };
    DUCT_TRY_ASSIGN(const auto availability,
                    EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                            {.movingPanes = movingPanes, .target = target}));
    if (availability == SceneDockAvailability::Unavailable) {
        return Result<std::optional<AcceptedState>>::Ok(std::nullopt);
    }
    AcceptedState candidate = accepted;
    RemoveHiddenPane(candidate, hiddenPaneIndex);
    DUCT_TRY(InsertPaneTab(candidate.layout, paneGroup, pane, destinationIndex));
    return Result<std::optional<AcceptedState>>::Ok(std::move(candidate));
}

[[nodiscard]] auto PrepareSplitShowCandidate(const AcceptedState& accepted,
                                             std::size_t hiddenPaneIndex, const PaneStableKey& pane,
                                             const SplitRecoveryCandidate& recovery,
                                             const FrozenPaneRegistry& paneRegistry,
                                             const Geometry& geometry, SizeTier sizeTier)
    -> Result<std::optional<AcceptedState>> {
    (void)geometry;
    (void)sizeTier;
    AcceptedState candidate = accepted;
    RemoveHiddenPane(candidate, hiddenPaneIndex);
    DUCT_TRY_ASSIGN(auto target, ClassifyRecoveryTarget(accepted, recovery));
    const std::array movingPanes{pane};
    DUCT_TRY_ASSIGN(const auto availability,
                    EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                            {.movingPanes = movingPanes, .target = target}));
    if (availability == SceneDockAvailability::Unavailable) {
        return Result<std::optional<AcceptedState>>::Ok(std::nullopt);
    }
    DUCT_TRY_ASSIGN(auto applied,
                    SplitPane(candidate.layout, pane, recovery.targetNode, recovery.axis,
                              recovery.placement, recovery.firstChildRatio));
    ReplaceContainerRoot(candidate.anchors, recovery.targetNode, applied.split);
    return Result<std::optional<AcceptedState>>::Ok(std::move(candidate));
}

[[nodiscard]] auto
PrepareTargetSplitShowCandidate(const AcceptedState& accepted, std::size_t hiddenPaneIndex,
                                const PaneStableKey& pane, const SceneDockTarget& target,
                                const FrozenPaneRegistry& paneRegistry, const Geometry& geometry,
                                SizeTier sizeTier) -> Result<std::optional<AcceptedState>> {
    (void)sizeTier;
    const std::array movingPanes{pane};
    DUCT_TRY_ASSIGN(const auto availability,
                    EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                            {.movingPanes = movingPanes, .target = target}));
    if (availability == SceneDockAvailability::Unavailable) {
        return Result<std::optional<AcceptedState>>::Ok(std::nullopt);
    }
    const auto placement = DockPlacement(target);
    if (!placement.has_value()) {
        return Result<std::optional<AcceptedState>>::Err(ErrorCode::InvalidState,
                                                         "Workspace recovery placement is invalid",
                                                         ErrorSubsystem::Editor);
    }
    const auto* paneTarget = std::get_if<SceneDockPaneTarget>(&target);
    if (paneTarget == nullptr) {
        return Result<std::optional<AcceptedState>>::Err(
            ErrorCode::InvalidState, "Workspace recovery split requires a Pane target",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto split, ResolveDetachedSplit(geometry, paneRegistry, pane,
                                                     paneTarget->paneGroup, *placement));
    DUCT_TRY_ASSIGN(auto splitPlacement, ResolveSplitPlacement(*placement));
    AcceptedState candidate = accepted;
    RemoveHiddenPane(candidate, hiddenPaneIndex);
    DUCT_TRY_ASSIGN(auto applied, SplitPane(candidate.layout, pane, split.targetNode, split.axis,
                                            splitPlacement, split.firstChildRatio));
    ReplaceContainerRoot(candidate.anchors, split.targetNode, applied.split);
    return Result<std::optional<AcceptedState>>::Ok(std::move(candidate));
}

[[nodiscard]] auto PrepareContainerShowCandidate(const AcceptedState& accepted,
                                                 std::size_t hiddenPaneIndex,
                                                 const PaneStableKey& pane, Container container,
                                                 const FrozenPaneRegistry& paneRegistry,
                                                 const Geometry& geometry, SizeTier sizeTier)
    -> Result<std::optional<AcceptedState>> {
    (void)geometry;
    (void)sizeTier;
    DUCT_TRY_ASSIGN(auto descriptor, paneRegistry.Find(pane));
    if (!IsContainer(container)) {
        return Result<std::optional<AcceptedState>>::Err(
            ErrorCode::InvalidState, "Workspace Container recovery identity is invalid",
            ErrorSubsystem::Editor);
    }
    if ((container == Container::BottomStrip &&
         descriptor.get().category != PaneCategory::Utility) ||
        container == Container::MainWorkArea) {
        return Result<std::optional<AcceptedState>>::Err(
            ErrorCode::InvalidState,
            "Workspace Container recovery does not accept this Pane category",
            ErrorSubsystem::Editor);
    }
    AcceptedState candidate = accepted;
    RemoveHiddenPane(candidate, hiddenPaneIndex);
    DUCT_TRY_ASSIGN(auto root,
                    candidate.layout.nodes.AddNode(PaneGroup{.tabs = {pane}, .activePane = pane}));
    switch (container) {
    case Container::LeftSide:
        if (candidate.anchors.leftSideRoot.has_value()) {
            return Result<std::optional<AcceptedState>>::Ok(std::nullopt);
        }
        candidate.anchors.leftSideRoot = root;
        break;
    case Container::RightSide:
        if (candidate.anchors.rightSideRoot.has_value()) {
            return Result<std::optional<AcceptedState>>::Ok(std::nullopt);
        }
        candidate.anchors.rightSideRoot = root;
        break;
    case Container::BottomStrip:
        if (candidate.anchors.bottomStrip.root.has_value()) {
            return Result<std::optional<AcceptedState>>::Ok(std::nullopt);
        }
        candidate.anchors.bottomStrip.root = root;
        break;
    case Container::MainWorkArea:
    default:
        return Result<std::optional<AcceptedState>>::Err(
            ErrorCode::InvalidState, "Workspace Container recovery identity is invalid",
            ErrorSubsystem::Editor);
    }
    return Result<std::optional<AcceptedState>>::Ok(std::move(candidate));
}

[[nodiscard]] auto PrepareShowRecovery(const AcceptedState& accepted, std::size_t hiddenPaneIndex,
                                       const PaneStableKey& pane,
                                       const RecoveryCandidate& recoveryCandidate,
                                       const FrozenPaneRegistry& paneRegistry,
                                       const Geometry& geometry, SizeTier sizeTier)
    -> Result<std::optional<AcceptedState>> {
    return std::visit(
        [&](const auto& typedRecovery) -> Result<std::optional<AcceptedState>> {
            using Recovery = std::decay_t<decltype(typedRecovery)>;
            if constexpr (std::is_same_v<Recovery, TabRecoveryCandidate>) {
                return PrepareTabShowCandidate(accepted, hiddenPaneIndex, pane,
                                               typedRecovery.paneGroup, typedRecovery.tabIndex,
                                               paneRegistry, geometry, sizeTier);
            } else if constexpr (std::is_same_v<Recovery, SplitRecoveryCandidate>) {
                return PrepareSplitShowCandidate(accepted, hiddenPaneIndex, pane, typedRecovery,
                                                 paneRegistry, geometry, sizeTier);
            } else {
                return PrepareContainerShowCandidate(accepted, hiddenPaneIndex, pane,
                                                     typedRecovery.container, paneRegistry,
                                                     geometry, sizeTier);
            }
        },
        recoveryCandidate);
}

[[nodiscard]] auto
PrepareFloatingShowRecovery(const AcceptedState& accepted, std::size_t hiddenPaneIndex,
                            const PaneStableKey& pane, const FloatingPaneRecovery& recovery,
                            PaneCapabilities capabilities, const FrozenPaneRegistry& paneRegistry,
                            const Geometry& geometry, SizeTier sizeTier)
    -> Result<std::optional<PreparedShowPane>> {
    (void)paneRegistry;
    (void)geometry;
    (void)sizeTier;
    if (!HasCapability(capabilities, PaneCapabilities::Float)) {
        return Result<std::optional<PreparedShowPane>>::Ok(std::nullopt);
    }
    auto groupIndex = FindFloatingRecoveryGroup(accepted.hidden, recovery.group);
    if (!groupIndex.has_value()) {
        return Result<std::optional<PreparedShowPane>>::Ok(std::nullopt);
    }

    AcceptedState candidate = accepted;
    RemoveHiddenPane(candidate, hiddenPaneIndex);
    auto& recoveryGroup = candidate.hidden.floatingGroups[*groupIndex];
    std::unordered_set<std::string> hiddenPaneKeys;
    for (const auto& hiddenPane : candidate.hidden.panes) {
        const auto* paneRecovery = std::get_if<FloatingPaneRecovery>(&hiddenPane.recovery);
        if (paneRecovery != nullptr && paneRecovery->group == recovery.group) {
            hiddenPaneKeys.insert(hiddenPane.pane.value);
        }
    }
    std::unordered_set<std::uint32_t> visiting;
    DUCT_TRY_ASSIGN(auto projectedRoot,
                    ProjectFloatingRecoveryNode(recoveryGroup.blueprint,
                                                recoveryGroup.blueprint.root, hiddenPaneKeys, pane,
                                                visiting, candidate.layout.nodes));
    if (!projectedRoot.has_value()) {
        return Result<std::optional<PreparedShowPane>>::Err(
            ErrorCode::InvalidState,
            "Workspace floating recovery cannot project an empty product tree",
            ErrorSubsystem::Editor);
    }

    if (const auto* stored =
            std::get_if<StoredFloatingRecoveryPlacement>(&recoveryGroup.placement)) {
        const LogicalRect storedRect = stored->logicalRect;
        if (hiddenPaneKeys.empty()) {
            candidate.hidden.floatingGroups.erase(candidate.hidden.floatingGroups.begin() +
                                                  static_cast<std::ptrdiff_t>(*groupIndex));
        } else {
            recoveryGroup.placement = VisibleFloatingRecoveryPlacement{.root = *projectedRoot};
        }
        return Result<std::optional<PreparedShowPane>>::Ok(PreparedShowPane{
            .candidate = std::move(candidate),
            .newWindowRect = storedRect,
            .projectedRoot = *projectedRoot,
            .discardedRoot = std::nullopt,
        });
    }

    const auto* visible = std::get_if<VisibleFloatingRecoveryPlacement>(&recoveryGroup.placement);
    const auto floatingRoot =
        visible == nullptr
            ? candidate.layout.floatingRoots.end()
            : std::ranges::find(candidate.layout.floatingRoots, visible->root, &FloatingRoot::root);
    if (floatingRoot == candidate.layout.floatingRoots.end()) {
        return Result<std::optional<PreparedShowPane>>::Err(
            ErrorCode::InvalidState, "Workspace floating recovery visible root no longer exists",
            ErrorSubsystem::Editor);
    }
    const auto oldRoot = floatingRoot->root;
    DUCT_TRY(ClearPaneTree(candidate.layout, oldRoot));
    floatingRoot->root = *projectedRoot;
    if (hiddenPaneKeys.empty()) {
        candidate.hidden.floatingGroups.erase(candidate.hidden.floatingGroups.begin() +
                                              static_cast<std::ptrdiff_t>(*groupIndex));
    } else {
        recoveryGroup.placement = VisibleFloatingRecoveryPlacement{.root = *projectedRoot};
    }
    return Result<std::optional<PreparedShowPane>>::Ok(PreparedShowPane{
        .candidate = std::move(candidate),
        .newWindowRect = std::nullopt,
        .projectedRoot = std::nullopt,
        .discardedRoot = oldRoot,
    });
}

[[nodiscard]] auto AsPreparedShowPane(AcceptedState candidate) -> PreparedShowPane {
    return {.candidate = std::move(candidate)};
}

} // namespace

auto FindVisiblePaneLocation(const Layout& layout, const PaneStableKey& pane)
    -> Result<VisiblePaneLocation> {
    DUCT_TRY_ASSIGN(auto location, TryFindVisiblePaneLocation(layout, pane));
    if (!location.has_value()) {
        return Result<VisiblePaneLocation>::Err(
            ErrorCode::InvalidState, "Workspace Pane is not visible", ErrorSubsystem::Editor);
    }
    return Result<VisiblePaneLocation>::Ok(*location);
}

auto PrepareCloseCandidate(const AcceptedState& accepted, const PaneStableKey& pane)
    -> Result<AcceptedState> {
    DUCT_TRY_ASSIGN(auto location, FindVisiblePaneLocation(accepted.layout, pane));
    AcceptedState candidate = accepted;

    bool closesBottomStrip = false;
    bool closesLeftSide = false;
    bool closesRightSide = false;
    if (candidate.anchors.bottomStrip.root.has_value()) {
        DUCT_TRY_ASSIGN(auto paneBelongsToBottomStrip,
                        SubtreeContainsNode(candidate.layout, *candidate.anchors.bottomStrip.root,
                                            location.paneGroup));
        if (paneBelongsToBottomStrip) {
            DUCT_TRY_ASSIGN(
                auto bottomStripPaneCount,
                CountPanesInTree(candidate.layout, *candidate.anchors.bottomStrip.root));
            if (bottomStripPaneCount == 1U) {
                closesBottomStrip = true;
            }
        }
    }
    if (candidate.anchors.leftSideRoot.has_value()) {
        DUCT_TRY_ASSIGN(auto paneBelongsToLeftSide,
                        SubtreeContainsNode(candidate.layout, *candidate.anchors.leftSideRoot,
                                            location.paneGroup));
        if (paneBelongsToLeftSide) {
            DUCT_TRY_ASSIGN(auto paneCount,
                            CountPanesInTree(candidate.layout, *candidate.anchors.leftSideRoot));
            closesLeftSide = paneCount == 1U;
        }
    }
    if (candidate.anchors.rightSideRoot.has_value()) {
        DUCT_TRY_ASSIGN(auto paneBelongsToRightSide,
                        SubtreeContainsNode(candidate.layout, *candidate.anchors.rightSideRoot,
                                            location.paneGroup));
        if (paneBelongsToRightSide) {
            DUCT_TRY_ASSIGN(auto paneCount,
                            CountPanesInTree(candidate.layout, *candidate.anchors.rightSideRoot));
            closesRightSide = paneCount == 1U;
        }
    }

    if (!location.floatingRootIndex.has_value()) {
        DUCT_TRY_ASSIGN(auto removal, RemovePaneTab(candidate.layout, location.paneGroup, pane));
        DockedPaneRecovery recovery;
        recovery.candidates.emplace_back(TabRecoveryCandidate{
            .paneGroup = removal.sourceGroup,
            .tabIndex = removal.sourceIndex,
        });
        if (removal.parentSplit.has_value()) {
            recovery.candidates.emplace_back(SplitRecoveryCandidate{
                .targetNode = removal.parentSplit->siblingNode,
                .axis = removal.parentSplit->axis,
                .placement = removal.parentSplit->placement,
                .firstChildRatio = removal.parentSplit->firstChildRatio,
            });
        }
        if (closesBottomStrip) {
            recovery.candidates.emplace_back(
                ContainerRecoveryCandidate{.container = Container::BottomStrip});
        } else if (closesLeftSide) {
            recovery.candidates.emplace_back(
                ContainerRecoveryCandidate{.container = Container::LeftSide});
        } else if (closesRightSide) {
            recovery.candidates.emplace_back(
                ContainerRecoveryCandidate{.container = Container::RightSide});
        }
        candidate.hidden.panes.push_back({.pane = pane, .recovery = std::move(recovery)});
    } else {
        const auto floatingRootIndex = *location.floatingRootIndex;
        const auto floatingRoot = candidate.layout.floatingRoots[floatingRootIndex];
        DUCT_TRY_ASSIGN(auto visiblePaneCount,
                        CountPanesInTree(candidate.layout, floatingRoot.root));
        auto recoveryGroupIndex = FindFloatingRecoveryGroup(candidate.hidden, floatingRoot.root);
        if (!recoveryGroupIndex.has_value()) {
            DUCT_TRY_ASSIGN(auto recoveryGroupId, NextFloatingRecoveryGroupId(candidate.hidden));
            DUCT_TRY_ASSIGN(auto blueprint,
                            BuildFloatingRecoveryBlueprint(candidate.layout, floatingRoot.root));
            candidate.hidden.floatingGroups.push_back({
                .id = recoveryGroupId,
                .blueprint = std::move(blueprint),
                .placement = VisibleFloatingRecoveryPlacement{.root = floatingRoot.root},
            });
            recoveryGroupIndex = candidate.hidden.floatingGroups.size() - 1U;
        }
        const auto recoveryGroupId = candidate.hidden.floatingGroups[*recoveryGroupIndex].id;
        DUCT_TRY_ASSIGN(auto removal, RemovePaneTab(candidate.layout, location.paneGroup, pane));
        (void)removal;
        if (visiblePaneCount == 1U) {
            candidate.hidden.floatingGroups[*recoveryGroupIndex].placement =
                StoredFloatingRecoveryPlacement{
                    .logicalRect = floatingRoot.logicalRect,
                };
        }
        candidate.hidden.panes.push_back({
            .pane = pane,
            .recovery = FloatingPaneRecovery{.group = recoveryGroupId},
        });
    }
    return Result<AcceptedState>::Ok(std::move(candidate));
}

auto PrepareShowPane(const AcceptedState& accepted, const PaneStableKey& pane,
                     const FrozenPaneRegistry& paneRegistry, const Geometry& geometry,
                     SizeTier sizeTier, const SceneWorkspacePaneKeys& paneKeys)
    -> Result<std::optional<PreparedShowPane>> {
    DUCT_TRY_ASSIGN(auto descriptor, paneRegistry.Find(pane));
    const auto hiddenPaneIndex = FindHiddenPane(accepted.hidden, pane);
    if (!hiddenPaneIndex.has_value()) {
        return Result<std::optional<PreparedShowPane>>::Err(
            ErrorCode::InvalidState, "Workspace Pane show requires a hidden Pane",
            ErrorSubsystem::Editor);
    }
    const auto recovery = accepted.hidden.panes[*hiddenPaneIndex].recovery;

    if (const auto* docked = std::get_if<DockedPaneRecovery>(&recovery)) {
        for (const auto& recoveryCandidate : docked->candidates) {
            DUCT_TRY_ASSIGN(auto prepared,
                            PrepareShowRecovery(accepted, *hiddenPaneIndex, pane, recoveryCandidate,
                                                paneRegistry, geometry, sizeTier));
            if (prepared.has_value()) {
                return Result<std::optional<PreparedShowPane>>::Ok(
                    AsPreparedShowPane(std::move(*prepared)));
            }
        }
    } else if (const auto* floating = std::get_if<FloatingPaneRecovery>(&recovery)) {
        DUCT_TRY_ASSIGN(auto prepared,
                        PrepareFloatingShowRecovery(accepted, *hiddenPaneIndex, pane, *floating,
                                                    descriptor.get().capabilities, paneRegistry,
                                                    geometry, sizeTier));
        if (prepared.has_value()) {
            return Result<std::optional<PreparedShowPane>>::Ok(std::move(*prepared));
        }
    }

    const bool isHierarchy = pane == paneKeys.hierarchy;
    const bool isInspector = pane == paneKeys.inspector;
    if (isHierarchy || isInspector) {
        const auto& counterpart = isHierarchy ? paneKeys.inspector : paneKeys.hierarchy;
        DUCT_TRY_ASSIGN(auto counterpartLocation,
                        TryFindVisiblePaneLocation(accepted.layout, counterpart));
        if (counterpartLocation.has_value()) {
            const SceneDockTarget target = SceneDockPaneTarget{
                .paneGroup = counterpartLocation->paneGroup,
                .placement = isHierarchy ? SceneDockPlacement::Top : SceneDockPlacement::Bottom,
            };
            DUCT_TRY_ASSIGN(auto prepared, PrepareTargetSplitShowCandidate(
                                               accepted, *hiddenPaneIndex, pane, target,
                                               paneRegistry, geometry, sizeTier));
            if (prepared.has_value()) {
                return Result<std::optional<PreparedShowPane>>::Ok(
                    AsPreparedShowPane(std::move(*prepared)));
            }
        }
    }

    if (descriptor.get().category == PaneCategory::Utility &&
        accepted.anchors.bottomStrip.root.has_value()) {
        DUCT_TRY_ASSIGN(auto targetGroup, TryFindFirstPaneGroupInTree(
                                              accepted.layout, *accepted.anchors.bottomStrip.root));
        if (targetGroup.has_value()) {
            const auto* targetNode = FindNode(accepted.layout, *targetGroup);
            const auto* target =
                targetNode == nullptr ? nullptr : std::get_if<PaneGroup>(&targetNode->content);
            if (target == nullptr) {
                return Result<std::optional<PreparedShowPane>>::Err(
                    ErrorCode::InvalidState,
                    "Workspace Pane group lookup references an unknown node",
                    ErrorSubsystem::Editor);
            }
            const auto rank = UtilityPaneRank(pane, paneKeys);
            const auto insertion = std::ranges::find_if(target->tabs, [&](const auto& tab) {
                return UtilityPaneRank(tab, paneKeys) > rank;
            });
            DUCT_TRY_ASSIGN(
                auto prepared,
                PrepareTabShowCandidate(accepted, *hiddenPaneIndex, pane, *targetGroup,
                                        static_cast<std::size_t>(insertion - target->tabs.begin()),
                                        paneRegistry, geometry, sizeTier));
            if (prepared.has_value()) {
                return Result<std::optional<PreparedShowPane>>::Ok(
                    AsPreparedShowPane(std::move(*prepared)));
            }
        }
    }

    if (descriptor.get().category == PaneCategory::Panel &&
        accepted.anchors.rightSideRoot.has_value()) {
        DUCT_TRY_ASSIGN(auto targetGroup, TryFindFirstPaneGroupInTree(
                                              accepted.layout, *accepted.anchors.rightSideRoot));
        if (targetGroup.has_value()) {
            const auto* targetNode = FindNode(accepted.layout, *targetGroup);
            const auto* target =
                targetNode == nullptr ? nullptr : std::get_if<PaneGroup>(&targetNode->content);
            if (target == nullptr) {
                return Result<std::optional<PreparedShowPane>>::Err(
                    ErrorCode::InvalidState,
                    "Workspace Pane group lookup references an unknown node",
                    ErrorSubsystem::Editor);
            }
            DUCT_TRY_ASSIGN(auto prepared,
                            PrepareTabShowCandidate(accepted, *hiddenPaneIndex, pane, *targetGroup,
                                                    target->tabs.size(), paneRegistry, geometry,
                                                    sizeTier));
            if (prepared.has_value()) {
                return Result<std::optional<PreparedShowPane>>::Ok(
                    AsPreparedShowPane(std::move(*prepared)));
            }
        }
    }

    const auto container = descriptor.get().category == PaneCategory::Utility
                               ? Container::BottomStrip
                               : Container::RightSide;
    DUCT_TRY_ASSIGN(auto prepared,
                    PrepareContainerShowCandidate(accepted, *hiddenPaneIndex, pane, container,
                                                  paneRegistry, geometry, sizeTier));
    if (prepared.has_value()) {
        return Result<std::optional<PreparedShowPane>>::Ok(
            AsPreparedShowPane(std::move(*prepared)));
    }
    return Result<std::optional<PreparedShowPane>>::Ok(std::nullopt);
}

auto PrepareCloseFloatingWindow(const AcceptedState& accepted, FloatingWindowId window)
    -> Result<AcceptedState> {
    const auto root =
        std::ranges::find(accepted.layout.floatingRoots, window, &FloatingRoot::windowId);
    if (root == accepted.layout.floatingRoots.end()) {
        return Result<AcceptedState>::Err(ErrorCode::InvalidState,
                                          "Floating Window close references an unknown Window",
                                          ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto blueprint, BuildFloatingRecoveryBlueprint(accepted.layout, root->root));
    DUCT_TRY_ASSIGN(auto panes, CollectRecoveryPanes(blueprint));
    DUCT_TRY_ASSIGN(auto recoveryGroupId, NextFloatingRecoveryGroupId(accepted.hidden));

    AcceptedState candidate = accepted;
    candidate.hidden.floatingGroups.push_back({
        .id = recoveryGroupId,
        .blueprint = std::move(blueprint),
        .placement = StoredFloatingRecoveryPlacement{.logicalRect = root->logicalRect},
    });
    for (const auto& pane : panes) {
        candidate.hidden.panes.push_back({
            .pane = pane,
            .recovery = FloatingPaneRecovery{.group = recoveryGroupId},
        });
    }
    DUCT_TRY(ClearPaneTree(candidate.layout, root->root));
    return Result<AcceptedState>::Ok(std::move(candidate));
}

} // namespace duct::editor::workspace