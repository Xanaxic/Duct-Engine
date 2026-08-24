#include "editor_workspace_session.h"

#include "editor_pane_registry.h"
#include "editor_scene_pane_keys.h"
#include "editor_scene_workspace_layout_defaults.h"
#include "editor_workspace_layout_ops.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string>
#include <unordered_set>
#include <utility>

namespace duct::editor {

namespace {

constexpr auto kDockScopeActivationDelay = std::chrono::milliseconds(50);
constexpr float kDockScopeHysteresis = 6.0F;

template <typename Value> [[nodiscard]] auto SessionError(std::string message) -> Result<Value> {
    return Result<Value>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto PointIsFinite(EditorWorkspaceLogicalPoint point) noexcept -> bool {
    return std::isfinite(point.x) && std::isfinite(point.y);
}

[[nodiscard]] auto ContainsPoint(const EditorWorkspaceLogicalRect& rect,
                                 EditorWorkspaceLogicalPoint point) noexcept -> bool {
    return point.x >= rect.x && point.y >= rect.y && point.x <= rect.x + rect.width &&
           point.y <= rect.y + rect.height;
}

[[nodiscard]] auto ContainsPoint(const EditorWorkspaceEdgeCorridors& corridors,
                                 EditorWorkspaceLogicalPoint point) noexcept -> bool {
    return ContainsPoint(corridors.left, point) || ContainsPoint(corridors.right, point) ||
           ContainsPoint(corridors.bottom, point);
}

[[nodiscard]] auto FindNode(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId nodeId)
    -> const EditorWorkspaceNode* {
    const auto found = std::ranges::find(layout.nodes.Nodes(), nodeId, &EditorWorkspaceNode::id);
    return found == layout.nodes.Nodes().end() ? nullptr : &*found;
}

[[nodiscard]] auto ResolveCandidateScope(const EditorWorkspaceAcceptedState& accepted,
                                         const EditorWorkspaceGeometry& geometry,
                                         EditorWorkspaceLogicalPoint point)
    -> std::optional<EditorWorkspaceDockScope> {
    if (ContainsPoint(geometry.scopeCorridors.workspace, point)) {
        return EditorWorkspaceRootDockScope{};
    }
    if (ContainsPoint(geometry.scopeCorridors.mainWorkArea, point)) {
        return EditorWorkspaceMainWorkAreaDockScope{};
    }
    for (const auto& nodeGeometry : geometry.tree.nodes) {
        const auto* node = FindNode(accepted.layout, nodeGeometry.nodeId);
        if (node != nullptr && std::holds_alternative<EditorWorkspacePaneGroup>(node->content) &&
            ContainsPoint(nodeGeometry.rect, point)) {
            return EditorWorkspacePaneLeafDockScope{.paneGroup = nodeGeometry.nodeId};
        }
    }
    if (ContainsPoint(geometry.scopes.viewport, point)) {
        return EditorWorkspaceViewportDockScope{};
    }
    return std::nullopt;
}

[[nodiscard]] auto ScopeReachesPointThroughHysteresis(const EditorWorkspaceAcceptedState& accepted,
                                                      const EditorWorkspaceDockScope& scope,
                                                      const EditorWorkspaceGeometry& geometry,
                                                      EditorWorkspaceLogicalPoint point) -> bool {
    constexpr std::array offsets{
        EditorWorkspaceLogicalPoint{.x = kDockScopeHysteresis},
        EditorWorkspaceLogicalPoint{.x = -kDockScopeHysteresis},
        EditorWorkspaceLogicalPoint{.y = kDockScopeHysteresis},
        EditorWorkspaceLogicalPoint{.y = -kDockScopeHysteresis},
    };
    for (const auto offset : offsets) {
        const auto nearbyScope = ResolveCandidateScope(
            accepted, geometry, {.x = point.x + offset.x, .y = point.y + offset.y});
        if (nearbyScope.has_value() && *nearbyScope == scope) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto PointerHitsCurrentTarget(const EditorWorkspaceInteractionState& interaction,
                                            EditorWorkspaceLogicalPoint point) -> bool {
    return std::ranges::any_of(interaction.targets, [&](const auto& target) {
        return ContainsPoint(target.hitRect, point);
    });
}

[[nodiscard]] auto BuildScopeTargets(const EditorWorkspaceDockScope& scope)
    -> std::vector<SceneDockTarget> {
    return std::visit(
        [](const auto& typedScope) -> std::vector<SceneDockTarget> {
            using Scope = std::decay_t<decltype(typedScope)>;
            if constexpr (std::is_same_v<Scope, EditorWorkspacePaneLeafDockScope>) {
                return {
                    SceneDockPaneLeafTarget{.paneGroup = typedScope.paneGroup,
                                            .placement = SceneDockPlacement::Tab},
                    SceneDockPaneLeafTarget{.paneGroup = typedScope.paneGroup,
                                            .placement = SceneDockPlacement::Left},
                    SceneDockPaneLeafTarget{.paneGroup = typedScope.paneGroup,
                                            .placement = SceneDockPlacement::Right},
                    SceneDockPaneLeafTarget{.paneGroup = typedScope.paneGroup,
                                            .placement = SceneDockPlacement::Top},
                    SceneDockPaneLeafTarget{.paneGroup = typedScope.paneGroup,
                                            .placement = SceneDockPlacement::Bottom},
                };
            } else if constexpr (std::is_same_v<Scope, EditorWorkspaceViewportDockScope>) {
                return {
                    SceneDockViewportTarget{.placement = SceneDockPlacement::Left},
                    SceneDockViewportTarget{.placement = SceneDockPlacement::Right},
                    SceneDockViewportTarget{.placement = SceneDockPlacement::Bottom},
                };
            } else if constexpr (std::is_same_v<Scope, EditorWorkspaceMainWorkAreaDockScope>) {
                return {
                    SceneDockMainWorkAreaTarget{.placement = SceneDockPlacement::Left},
                    SceneDockMainWorkAreaTarget{.placement = SceneDockPlacement::Right},
                    SceneDockMainWorkAreaTarget{.placement = SceneDockPlacement::Bottom},
                };
            } else {
                return {
                    SceneDockWorkspaceTarget{.placement = SceneDockPlacement::Left},
                    SceneDockWorkspaceTarget{.placement = SceneDockPlacement::Right},
                    SceneDockWorkspaceTarget{.placement = SceneDockPlacement::Bottom},
                };
            }
        },
        scope);
}

[[nodiscard]] auto RemapRequiredNode(const EditorWorkspaceNodeRemap& remap,
                                     EditorWorkspaceNodeId source, std::string_view name)
    -> Result<EditorWorkspaceNodeId> {
    auto resolved = remap.Resolve(source);
    if (resolved.IsErr()) {
        return Result<EditorWorkspaceNodeId>::Err(
            ErrorCode::InvalidState, "Workspace transaction lost required " + std::string(name),
            ErrorSubsystem::Editor);
    }
    return resolved;
}

[[nodiscard]] auto RemapAcceptedReferences(EditorWorkspaceAcceptedState& candidate,
                                           const EditorWorkspaceNodeRemap& remap) -> Result<void> {
    DUCT_TRY_ASSIGN(candidate.anchors.viewportLeaf,
                    RemapRequiredNode(remap, candidate.anchors.viewportLeaf, "viewport anchor"));
    DUCT_TRY_ASSIGN(
        candidate.anchors.mainWorkAreaRoot,
        RemapRequiredNode(remap, candidate.anchors.mainWorkAreaRoot, "main work area anchor"));
    if (candidate.anchors.bottomStripRoot.has_value()) {
        DUCT_TRY_ASSIGN(
            *candidate.anchors.bottomStripRoot,
            RemapRequiredNode(remap, *candidate.anchors.bottomStripRoot, "bottom strip anchor"));
    }

    for (auto& hiddenPane : candidate.hidden.panes) {
        auto* docked = std::get_if<EditorWorkspaceDockedPaneRecovery>(&hiddenPane.recovery);
        if (docked == nullptr) {
            continue;
        }
        std::vector<EditorWorkspaceRecoveryCandidate> retainedCandidates;
        retainedCandidates.reserve(docked->candidates.size());
        for (auto recoveryCandidate : docked->candidates) {
            bool retained = std::visit(
                [&](auto& typedCandidate) {
                    using Candidate = std::decay_t<decltype(typedCandidate)>;
                    if constexpr (std::is_same_v<Candidate, EditorWorkspaceTabRecoveryCandidate>) {
                        auto remapped = remap.Resolve(typedCandidate.paneGroup);
                        if (remapped.IsErr()) {
                            return false;
                        }
                        typedCandidate.paneGroup = remapped.Unwrap();
                        const auto* node = FindNode(candidate.layout, typedCandidate.paneGroup);
                        const auto* group =
                            node == nullptr ? nullptr
                                            : std::get_if<EditorWorkspacePaneGroup>(&node->content);
                        return group != nullptr && typedCandidate.tabIndex <= group->tabs.size();
                    } else {
                        auto remapped = remap.Resolve(typedCandidate.targetNode);
                        if (remapped.IsErr()) {
                            return false;
                        }
                        typedCandidate.targetNode = remapped.Unwrap();
                        return FindNode(candidate.layout, typedCandidate.targetNode) != nullptr;
                    }
                },
                recoveryCandidate);
            if (retained) {
                retainedCandidates.push_back(std::move(recoveryCandidate));
            }
        }
        docked->candidates = std::move(retainedCandidates);
    }

    for (auto& group : candidate.hidden.floatingGroups) {
        auto* visible =
            std::get_if<EditorWorkspaceVisibleFloatingRecoveryPlacement>(&group.placement);
        if (visible == nullptr) {
            continue;
        }
        DUCT_TRY_ASSIGN(visible->root,
                        RemapRequiredNode(remap, visible->root, "visible floating recovery root"));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto RemapDockTarget(const SceneDockTarget& target,
                                   const EditorWorkspaceNodeRemap& remap)
    -> Result<SceneDockTarget> {
    if (const auto* paneTarget = std::get_if<SceneDockPaneLeafTarget>(&target)) {
        DUCT_TRY_ASSIGN(auto paneGroup,
                        RemapRequiredNode(remap, paneTarget->paneGroup, "Pane target"));
        return Result<SceneDockTarget>::Ok(SceneDockPaneLeafTarget{
            .paneGroup = paneGroup,
            .placement = paneTarget->placement,
        });
    }
    return Result<SceneDockTarget>::Ok(target);
}

[[nodiscard]] auto FinalizeWorkspaceCommand(EditorWorkspaceAcceptedState& candidate,
                                            const FrozenEditorPaneRegistry& paneRegistry)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto remap, NormalizeEditorWorkspaceLayout(candidate.layout));
    DUCT_TRY(ValidateEditorWorkspaceLayout(candidate.layout, paneRegistry));
    DUCT_TRY(RemapAcceptedReferences(candidate, remap));
    return ValidateEditorWorkspaceAcceptedState(candidate, paneRegistry);
}

[[nodiscard]] auto SplitPlacement(SceneDockPlacement placement)
    -> Result<EditorWorkspaceSplitPlacement> {
    if (placement == SceneDockPlacement::Left || placement == SceneDockPlacement::Top) {
        return Result<EditorWorkspaceSplitPlacement>::Ok(EditorWorkspaceSplitPlacement::Before);
    }
    if (placement == SceneDockPlacement::Right || placement == SceneDockPlacement::Bottom) {
        return Result<EditorWorkspaceSplitPlacement>::Ok(EditorWorkspaceSplitPlacement::After);
    }
    return SessionError<EditorWorkspaceSplitPlacement>(
        "Workspace split intent requires a directional placement");
}

[[nodiscard]] auto DockTargetCanBeOffered(const EditorWorkspaceAcceptedState& accepted,
                                          const FrozenEditorPaneRegistry& paneRegistry,
                                          const EditorWorkspaceGeometry& geometry,
                                          const EditorPaneStableKey& movingPane,
                                          EditorWorkspaceNodeId sourcePaneGroup,
                                          const SceneDockTarget& target) -> bool {
    const std::array movingPanes{movingPane};
    if (EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                {.movingPanes = movingPanes, .target = target})
            .IsErr()) {
        return false;
    }

    if (const auto* paneTarget = std::get_if<SceneDockPaneLeafTarget>(&target);
        paneTarget != nullptr && paneTarget->placement == SceneDockPlacement::Tab) {
        return paneTarget->paneGroup != sourcePaneGroup;
    }

    auto split = ResolveWorkspaceDockSplit({
        .layout = accepted.layout,
        .paneRegistry = paneRegistry,
        .anchors = accepted.anchors,
        .geometry = geometry,
        .movingPane = movingPane,
        .target = target,
    });
    if (split.IsErr() || split.Unwrap().targetNode != sourcePaneGroup) {
        return split.IsOk();
    }

    const auto* sourceNode = FindNode(accepted.layout, sourcePaneGroup);
    const auto* sourceGroup = sourceNode == nullptr
                                  ? nullptr
                                  : std::get_if<EditorWorkspacePaneGroup>(&sourceNode->content);
    return sourceGroup != nullptr && sourceGroup->tabs.size() > 1U &&
           accepted.layout.primaryRoot != sourcePaneGroup;
}

[[nodiscard]] constexpr auto HasCapability(EditorPaneCapabilities capabilities,
                                           EditorPaneCapabilities required) noexcept -> bool {
    return (static_cast<std::uint8_t>(capabilities) & static_cast<std::uint8_t>(required)) != 0U;
}

struct VisiblePaneLocation {
    EditorWorkspaceNodeId paneGroup;
    std::optional<std::size_t> floatingRootIndex;
};

[[nodiscard]] auto TreeContainsNode(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId root,
                                    EditorWorkspaceNodeId target) -> Result<bool> {
    std::unordered_set<std::uint32_t> visited;
    std::vector<EditorWorkspaceNodeId> pending{root};
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        if (!visited.insert(current.Value()).second) {
            return SessionError<bool>("Workspace Pane lookup found an invalid product tree");
        }
        if (current == target) {
            return Result<bool>::Ok(true);
        }
        const auto* node = FindNode(layout, current);
        if (node == nullptr) {
            return SessionError<bool>("Workspace Pane lookup references an unknown node");
        }
        if (const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node->content)) {
            pending.push_back(split->second);
            pending.push_back(split->first);
        }
    }
    return Result<bool>::Ok(false);
}

[[nodiscard]] auto FindVisiblePaneLocation(const EditorWorkspaceLayout& layout,
                                           const EditorPaneStableKey& pane)
    -> Result<VisiblePaneLocation> {
    EditorWorkspaceNodeId paneGroup;
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node.content);
        if (group == nullptr || std::ranges::find(group->tabs, pane) == group->tabs.end()) {
            continue;
        }
        if (paneGroup.IsValid()) {
            return SessionError<VisiblePaneLocation>(
                "Workspace Pane lookup found a Pane in multiple groups");
        }
        paneGroup = node.id;
    }
    if (!paneGroup.IsValid()) {
        return SessionError<VisiblePaneLocation>("Workspace Pane is not visible");
    }

    std::optional<std::size_t> floatingRootIndex;
    for (std::size_t index = 0; index < layout.floatingRoots.size(); ++index) {
        DUCT_TRY_ASSIGN(auto contains,
                        TreeContainsNode(layout, layout.floatingRoots[index].root, paneGroup));
        if (!contains) {
            continue;
        }
        if (floatingRootIndex.has_value()) {
            return SessionError<VisiblePaneLocation>(
                "Workspace Pane lookup found multiple floating roots");
        }
        floatingRootIndex = index;
    }
    return Result<VisiblePaneLocation>::Ok(
        {.paneGroup = paneGroup, .floatingRootIndex = floatingRootIndex});
}

[[nodiscard]] auto CountPanesInTree(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId root)
    -> Result<std::size_t> {
    std::size_t paneCount = 0;
    std::unordered_set<std::uint32_t> visited;
    std::vector<EditorWorkspaceNodeId> pending{root};
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        if (!visited.insert(current.Value()).second) {
            return SessionError<std::size_t>(
                "Workspace floating Pane count found an invalid product tree");
        }
        const auto* node = FindNode(layout, current);
        if (node == nullptr) {
            return SessionError<std::size_t>(
                "Workspace floating Pane count references an unknown node");
        }
        if (const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node->content)) {
            paneCount += group->tabs.size();
        } else if (const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node->content)) {
            pending.push_back(split->second);
            pending.push_back(split->first);
        }
    }
    return Result<std::size_t>::Ok(paneCount);
}

[[nodiscard]] auto FindFirstPaneGroupInTree(const EditorWorkspaceLayout& layout,
                                            EditorWorkspaceNodeId root)
    -> Result<EditorWorkspaceNodeId> {
    std::unordered_set<std::uint32_t> visited;
    std::vector<EditorWorkspaceNodeId> pending{root};
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        if (!visited.insert(current.Value()).second) {
            return SessionError<EditorWorkspaceNodeId>(
                "Workspace Pane group lookup found an invalid product tree");
        }
        const auto* node = FindNode(layout, current);
        if (node == nullptr) {
            return SessionError<EditorWorkspaceNodeId>(
                "Workspace Pane group lookup references an unknown node");
        }
        if (std::holds_alternative<EditorWorkspacePaneGroup>(node->content)) {
            return Result<EditorWorkspaceNodeId>::Ok(current);
        }
        if (const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node->content)) {
            pending.push_back(split->second);
            pending.push_back(split->first);
        }
    }
    return SessionError<EditorWorkspaceNodeId>(
        "Workspace product subtree does not contain a Pane group");
}

[[nodiscard]] auto
CloneFloatingRecoveryNode(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId source,
                          std::vector<EditorWorkspaceNodeId>& clonedNodeIds,
                          std::vector<bool>& visiting, EditorWorkspaceNodeArena& clonedNodes)
    -> Result<EditorWorkspaceNodeId> {
    if (!source.IsValid() || static_cast<std::size_t>(source.Value()) > clonedNodeIds.size()) {
        return SessionError<EditorWorkspaceNodeId>(
            "Workspace floating recovery references an unknown source node");
    }
    const auto index = static_cast<std::size_t>(source.Value() - 1U);
    if (clonedNodeIds[index].IsValid()) {
        return Result<EditorWorkspaceNodeId>::Ok(clonedNodeIds[index]);
    }
    if (visiting[index]) {
        return SessionError<EditorWorkspaceNodeId>(
            "Workspace floating recovery cannot clone a cyclic product tree");
    }
    const auto* sourceNode = FindNode(layout, source);
    if (sourceNode == nullptr) {
        return SessionError<EditorWorkspaceNodeId>(
            "Workspace floating recovery source node does not exist");
    }

    visiting[index] = true;
    EditorWorkspaceNodeContent content;
    if (const auto* group = std::get_if<EditorWorkspacePaneGroup>(&sourceNode->content)) {
        content = *group;
    } else if (const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&sourceNode->content)) {
        DUCT_TRY_ASSIGN(auto first, CloneFloatingRecoveryNode(layout, split->first, clonedNodeIds,
                                                              visiting, clonedNodes));
        DUCT_TRY_ASSIGN(auto second, CloneFloatingRecoveryNode(layout, split->second, clonedNodeIds,
                                                               visiting, clonedNodes));
        content = EditorWorkspaceBinarySplit{
            .axis = split->axis,
            .first = first,
            .second = second,
            .ratio = split->ratio,
        };
    } else {
        return SessionError<EditorWorkspaceNodeId>(
            "Workspace floating recovery cannot contain the Viewport");
    }
    DUCT_TRY_ASSIGN(auto cloned, clonedNodes.AddNode(std::move(content)));
    visiting[index] = false;
    clonedNodeIds[index] = cloned;
    return Result<EditorWorkspaceNodeId>::Ok(cloned);
}

[[nodiscard]] auto BuildFloatingRecoveryBlueprint(const EditorWorkspaceLayout& layout,
                                                  EditorWorkspaceNodeId root)
    -> Result<EditorWorkspaceRecoveryTreeBlueprint> {
    std::vector<EditorWorkspaceNodeId> clonedNodeIds(layout.nodes.Nodes().size());
    std::vector<bool> visiting(layout.nodes.Nodes().size(), false);
    EditorWorkspaceNodeArena clonedNodes;
    DUCT_TRY_ASSIGN(auto clonedRoot,
                    CloneFloatingRecoveryNode(layout, root, clonedNodeIds, visiting, clonedNodes));
    return Result<EditorWorkspaceRecoveryTreeBlueprint>::Ok(
        {.root = clonedRoot, .nodes = std::move(clonedNodes)});
}

[[nodiscard]] auto NextFloatingRecoveryGroupId(const EditorWorkspaceHiddenState& hidden)
    -> Result<EditorWorkspaceRecoveryGroupId> {
    std::uint32_t maximumId = 0;
    for (const auto& group : hidden.floatingGroups) {
        maximumId = std::max(maximumId, group.id.Value());
    }
    if (maximumId == std::numeric_limits<std::uint32_t>::max()) {
        return SessionError<EditorWorkspaceRecoveryGroupId>(
            "Workspace floating recovery group identity is exhausted");
    }
    return Result<EditorWorkspaceRecoveryGroupId>::Ok(
        EditorWorkspaceRecoveryGroupId{maximumId + 1U});
}

[[nodiscard]] auto FindFloatingRecoveryGroup(EditorWorkspaceHiddenState& hidden,
                                             EditorWorkspaceNodeId visibleRoot)
    -> std::optional<std::size_t> {
    for (std::size_t index = 0; index < hidden.floatingGroups.size(); ++index) {
        const auto* visible = std::get_if<EditorWorkspaceVisibleFloatingRecoveryPlacement>(
            &hidden.floatingGroups[index].placement);
        if (visible != nullptr && visible->root == visibleRoot) {
            return index;
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto FindFloatingRecoveryGroup(const EditorWorkspaceHiddenState& hidden,
                                             EditorWorkspaceRecoveryGroupId groupId)
    -> std::optional<std::size_t> {
    for (std::size_t index = 0; index < hidden.floatingGroups.size(); ++index) {
        if (hidden.floatingGroups[index].id == groupId) {
            return index;
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto FindHiddenPane(const EditorWorkspaceHiddenState& hidden,
                                  const EditorPaneStableKey& pane) -> std::optional<std::size_t> {
    const auto found = std::ranges::find(hidden.panes, pane, &EditorWorkspaceHiddenPaneState::pane);
    if (found == hidden.panes.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(found - hidden.panes.begin());
}

void RemoveHiddenPane(EditorWorkspaceAcceptedState& candidate, std::size_t hiddenPaneIndex) {
    candidate.hidden.panes.erase(candidate.hidden.panes.begin() +
                                 static_cast<std::ptrdiff_t>(hiddenPaneIndex));
}

[[nodiscard]] constexpr auto RecoveryPlacement(EditorWorkspaceSplitAxis axis,
                                               EditorWorkspaceSplitPlacement placement)
    -> SceneDockPlacement {
    if (axis == EditorWorkspaceSplitAxis::LeftRight) {
        return placement == EditorWorkspaceSplitPlacement::Before ? SceneDockPlacement::Left
                                                                  : SceneDockPlacement::Right;
    }
    return placement == EditorWorkspaceSplitPlacement::Before ? SceneDockPlacement::Top
                                                              : SceneDockPlacement::Bottom;
}

[[nodiscard]] auto ClassifyRecoveryTarget(const EditorWorkspaceAcceptedState& accepted,
                                          const EditorWorkspaceSplitRecoveryCandidate& recovery)
    -> Result<SceneDockTarget> {
    const auto placement = RecoveryPlacement(recovery.axis, recovery.placement);
    const auto* node = FindNode(accepted.layout, recovery.targetNode);
    if (node == nullptr) {
        return SessionError<SceneDockTarget>("Workspace Split recovery target no longer exists");
    }
    if (std::holds_alternative<EditorWorkspacePaneGroup>(node->content)) {
        return Result<SceneDockTarget>::Ok(SceneDockPaneLeafTarget{
            .paneGroup = recovery.targetNode,
            .placement = placement,
        });
    }
    if (recovery.targetNode == accepted.anchors.viewportLeaf) {
        return Result<SceneDockTarget>::Ok(SceneDockViewportTarget{.placement = placement});
    }
    if (recovery.targetNode == accepted.anchors.mainWorkAreaRoot) {
        return Result<SceneDockTarget>::Ok(SceneDockMainWorkAreaTarget{.placement = placement});
    }
    if (recovery.targetNode == accepted.layout.primaryRoot) {
        return Result<SceneDockTarget>::Ok(SceneDockWorkspaceTarget{.placement = placement});
    }
    return SessionError<SceneDockTarget>(
        "Workspace Split recovery target no longer identifies a product relationship");
}

[[nodiscard]] auto ProjectFloatingRecoveryNode(
    const EditorWorkspaceRecoveryTreeBlueprint& blueprint, EditorWorkspaceNodeId source,
    const std::unordered_set<std::string>& hiddenPaneKeys, const EditorPaneStableKey& activatedPane,
    std::unordered_set<std::uint32_t>& visiting, EditorWorkspaceNodeArena& destination)
    -> Result<std::optional<EditorWorkspaceNodeId>> {
    if (!visiting.insert(source.Value()).second) {
        return SessionError<std::optional<EditorWorkspaceNodeId>>(
            "Workspace floating recovery blueprint contains a cycle");
    }
    const auto sourceNodeIterator =
        std::ranges::find(blueprint.nodes.Nodes(), source, &EditorWorkspaceNode::id);
    const auto* sourceNode =
        sourceNodeIterator == blueprint.nodes.Nodes().end() ? nullptr : &*sourceNodeIterator;
    if (sourceNode == nullptr) {
        return SessionError<std::optional<EditorWorkspaceNodeId>>(
            "Workspace floating recovery blueprint references an unknown node");
    }

    if (const auto* group = std::get_if<EditorWorkspacePaneGroup>(&sourceNode->content)) {
        EditorWorkspacePaneGroup projected;
        for (const auto& pane : group->tabs) {
            if (!hiddenPaneKeys.contains(pane.value)) {
                projected.tabs.push_back(pane);
            }
        }
        visiting.erase(source.Value());
        if (projected.tabs.empty()) {
            return Result<std::optional<EditorWorkspaceNodeId>>::Ok(std::nullopt);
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
        return Result<std::optional<EditorWorkspaceNodeId>>::Ok(projectedNode);
    }

    const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&sourceNode->content);
    if (split == nullptr) {
        return SessionError<std::optional<EditorWorkspaceNodeId>>(
            "Workspace floating recovery blueprint cannot contain the Viewport");
    }
    DUCT_TRY_ASSIGN(auto first, ProjectFloatingRecoveryNode(blueprint, split->first, hiddenPaneKeys,
                                                            activatedPane, visiting, destination));
    DUCT_TRY_ASSIGN(auto second,
                    ProjectFloatingRecoveryNode(blueprint, split->second, hiddenPaneKeys,
                                                activatedPane, visiting, destination));
    visiting.erase(source.Value());
    if (!first.has_value()) {
        return Result<std::optional<EditorWorkspaceNodeId>>::Ok(second);
    }
    if (!second.has_value()) {
        return Result<std::optional<EditorWorkspaceNodeId>>::Ok(first);
    }
    DUCT_TRY_ASSIGN(auto projectedNode, destination.AddNode(EditorWorkspaceBinarySplit{
                                            .axis = split->axis,
                                            .first = *first,
                                            .second = *second,
                                            .ratio = split->ratio,
                                        }));
    return Result<std::optional<EditorWorkspaceNodeId>>::Ok(projectedNode);
}

[[nodiscard]] auto ValidateCommandGeometry(const EditorWorkspaceAcceptedState& candidate,
                                           const FrozenEditorPaneRegistry& paneRegistry,
                                           const EditorWorkspaceGeometry& geometry,
                                           EditorWorkspaceSizeTier sizeTier) -> Result<void> {
    DUCT_TRY_ASSIGN(auto candidateGeometry,
                    SolveWorkspaceGeometry({
                        .layout = candidate.layout,
                        .paneRegistry = paneRegistry,
                        .anchors = candidate.anchors,
                        .toolStation = candidate.toolStation,
                        .workspaceRect = geometry.scopes.workspace,
                        .viewportSizeContract = geometry.scopeSizeContracts.viewport,
                        .splitterThickness = geometry.splitterThickness,
                        .sizeTier = sizeTier,
                    }));
    (void)candidateGeometry;
    return Result<void>::Ok();
}

[[nodiscard]] auto FinalizeShowCandidate(EditorWorkspaceAcceptedState candidate,
                                         const FrozenEditorPaneRegistry& paneRegistry,
                                         const EditorWorkspaceGeometry& geometry,
                                         EditorWorkspaceSizeTier sizeTier)
    -> Result<EditorWorkspaceAcceptedState> {
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, paneRegistry));
    DUCT_TRY(ValidateCommandGeometry(candidate, paneRegistry, geometry, sizeTier));
    return Result<EditorWorkspaceAcceptedState>::Ok(std::move(candidate));
}

[[nodiscard]] auto
PrepareTabShowCandidate(const EditorWorkspaceAcceptedState& accepted, std::size_t hiddenPaneIndex,
                        const EditorPaneStableKey& pane, EditorWorkspaceNodeId paneGroup,
                        std::size_t destinationIndex, const FrozenEditorPaneRegistry& paneRegistry,
                        const EditorWorkspaceGeometry& geometry, EditorWorkspaceSizeTier sizeTier)
    -> Result<EditorWorkspaceAcceptedState> {
    const std::array movingPanes{pane};
    const SceneDockTarget target = SceneDockPaneLeafTarget{
        .paneGroup = paneGroup,
        .placement = SceneDockPlacement::Tab,
    };
    DUCT_TRY(EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                     {.movingPanes = movingPanes, .target = target}));
    EditorWorkspaceAcceptedState candidate = accepted;
    RemoveHiddenPane(candidate, hiddenPaneIndex);
    DUCT_TRY(InsertEditorWorkspacePaneTab(candidate.layout, paneGroup, pane, destinationIndex));
    return FinalizeShowCandidate(std::move(candidate), paneRegistry, geometry, sizeTier);
}

[[nodiscard]] auto
PrepareSplitShowCandidate(const EditorWorkspaceAcceptedState& accepted, std::size_t hiddenPaneIndex,
                          const EditorPaneStableKey& pane, const SceneDockTarget& target,
                          bool establishesBottomStrip, const FrozenEditorPaneRegistry& paneRegistry,
                          const EditorWorkspaceGeometry& geometry, EditorWorkspaceSizeTier sizeTier)
    -> Result<EditorWorkspaceAcceptedState> {
    const std::array movingPanes{pane};
    DUCT_TRY(EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                     {.movingPanes = movingPanes, .target = target}));
    DUCT_TRY_ASSIGN(auto split, ResolveWorkspaceDockSplit({
                                    .layout = accepted.layout,
                                    .paneRegistry = paneRegistry,
                                    .anchors = accepted.anchors,
                                    .geometry = geometry,
                                    .movingPane = pane,
                                    .target = target,
                                }));
    const auto placement =
        std::visit([](const auto& typedTarget) { return typedTarget.placement; }, target);
    DUCT_TRY_ASSIGN(auto splitPlacement, SplitPlacement(placement));
    EditorWorkspaceAcceptedState candidate = accepted;
    RemoveHiddenPane(candidate, hiddenPaneIndex);
    DUCT_TRY_ASSIGN(auto applied,
                    SplitEditorWorkspacePane(candidate.layout, pane, split.targetNode, split.axis,
                                             splitPlacement, split.firstChildRatio));
    if (establishesBottomStrip) {
        candidate.anchors.bottomStripRoot = applied.paneGroup;
    }
    return FinalizeShowCandidate(std::move(candidate), paneRegistry, geometry, sizeTier);
}

[[nodiscard]] auto UtilityPaneRank(const EditorPaneStableKey& pane,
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

} // namespace

EditorWorkspaceSession::EditorWorkspaceSession(EditorWorkspaceAcceptedState accepted,
                                               const FrozenEditorPaneRegistry& paneRegistry)
    : paneRegistry_(&paneRegistry), accepted_(std::move(accepted)) {}

auto EditorWorkspaceSession::Create(EditorWorkspaceAcceptedState accepted,
                                    const FrozenEditorPaneRegistry& paneRegistry)
    -> Result<EditorWorkspaceSession> {
    DUCT_TRY(ValidateEditorWorkspaceAcceptedState(accepted, paneRegistry));
    return Result<EditorWorkspaceSession>::Ok(
        EditorWorkspaceSession(std::move(accepted), paneRegistry));
}

auto EditorWorkspaceSession::ActivatePaneTab(const EditorActivatePaneTabIntent& intent)
    -> Result<void> {
    if (intent.baseRevision != revision_) {
        return SessionError<void>("Workspace Pane activation is based on a stale revision");
    }
    if (pendingPaneDock_.has_value() || paneRegistry_ == nullptr) {
        return SessionError<void>("Workspace Pane activation requires an idle initialized Session");
    }
    EditorWorkspaceAcceptedState candidate = accepted_;
    DUCT_TRY(ActivateEditorWorkspacePaneTab(candidate.layout, intent.paneGroup, intent.pane));
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, *paneRegistry_));
    return AcceptCandidate(std::move(candidate));
}

auto EditorWorkspaceSession::ClosePane(const EditorClosePaneIntent& intent,
                                       const EditorWorkspaceGeometry& geometry) -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return SessionError<void>("Workspace Pane close is based on stale geometry");
    }
    if (pendingPaneDock_.has_value() || paneRegistry_ == nullptr) {
        return SessionError<void>("Workspace Pane close requires an idle initialized Session");
    }
    DUCT_TRY_ASSIGN(auto descriptor, paneRegistry_->Find(intent.pane));
    if (!HasCapability(descriptor.get().capabilities, EditorPaneCapabilities::Close)) {
        return SessionError<void>("Workspace Pane does not have close capability");
    }
    DUCT_TRY_ASSIGN(auto location, FindVisiblePaneLocation(accepted_.layout, intent.pane));

    EditorWorkspaceAcceptedState candidate = accepted_;
    bool closesBottomStrip = false;
    if (candidate.anchors.bottomStripRoot.has_value()) {
        DUCT_TRY_ASSIGN(auto paneBelongsToBottomStrip,
                        TreeContainsNode(candidate.layout, *candidate.anchors.bottomStripRoot,
                                         location.paneGroup));
        if (paneBelongsToBottomStrip) {
            DUCT_TRY_ASSIGN(auto bottomStripPaneCount,
                            CountPanesInTree(candidate.layout, *candidate.anchors.bottomStripRoot));
            if (bottomStripPaneCount == 1U) {
                closesBottomStrip = true;
                candidate.anchors.bottomStripRoot.reset();
            }
        }
    }
    if (!location.floatingRootIndex.has_value()) {
        DUCT_TRY_ASSIGN(auto removal, RemoveEditorWorkspacePaneTab(
                                          candidate.layout, location.paneGroup, intent.pane));
        EditorWorkspaceDockedPaneRecovery recovery;
        recovery.candidates.emplace_back(EditorWorkspaceTabRecoveryCandidate{
            .paneGroup = removal.sourceGroup,
            .tabIndex = removal.sourceIndex,
        });
        if (removal.parentSplit.has_value()) {
            recovery.candidates.emplace_back(EditorWorkspaceSplitRecoveryCandidate{
                .targetNode = removal.parentSplit->siblingNode,
                .axis = removal.parentSplit->axis,
                .placement = removal.parentSplit->placement,
                .firstChildRatio = removal.parentSplit->firstChildRatio,
                .restoresBottomStrip = closesBottomStrip,
            });
        }
        candidate.hidden.panes.push_back({
            .pane = intent.pane,
            .recovery = std::move(recovery),
        });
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
                .placement =
                    EditorWorkspaceVisibleFloatingRecoveryPlacement{.root = floatingRoot.root},
            });
            recoveryGroupIndex = candidate.hidden.floatingGroups.size() - 1U;
        }
        const auto recoveryGroupId = candidate.hidden.floatingGroups[*recoveryGroupIndex].id;
        DUCT_TRY_ASSIGN(auto removal, RemoveEditorWorkspacePaneTab(
                                          candidate.layout, location.paneGroup, intent.pane));
        (void)removal;
        candidate.hidden.panes.push_back({
            .pane = intent.pane,
            .recovery = EditorWorkspaceFloatingPaneRecovery{.group = recoveryGroupId},
        });
        if (visiblePaneCount == 1U) {
            candidate.hidden.floatingGroups[*recoveryGroupIndex].placement =
                EditorWorkspaceStoredFloatingRecoveryPlacement{
                    .logicalRect = floatingRoot.logicalRect,
                };
        }
    }

    DUCT_TRY(FinalizeWorkspaceCommand(candidate, *paneRegistry_));
    DUCT_TRY(ValidateCommandGeometry(candidate, *paneRegistry_, geometry, intent.sizeTier));
    return AcceptCandidate(std::move(candidate));
}

auto EditorWorkspaceSession::ShowPane(const EditorShowPaneIntent& intent,
                                      const EditorWorkspaceGeometry& geometry,
                                      const SceneWorkspacePaneKeys& paneKeys) -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return SessionError<void>("Workspace Pane show is based on stale geometry");
    }
    if (pendingPaneDock_.has_value() || paneRegistry_ == nullptr) {
        return SessionError<void>("Workspace Pane show requires an idle initialized Session");
    }
    DUCT_TRY_ASSIGN(auto descriptor, paneRegistry_->Find(intent.pane));
    const auto hiddenPaneIndex = FindHiddenPane(accepted_.hidden, intent.pane);
    if (!hiddenPaneIndex.has_value()) {
        return SessionError<void>("Workspace Pane show requires a hidden Pane");
    }
    const auto recovery = accepted_.hidden.panes[*hiddenPaneIndex].recovery;
    const std::array movingPanes{intent.pane};

    if (const auto* docked = std::get_if<EditorWorkspaceDockedPaneRecovery>(&recovery)) {
        for (const auto& recoveryCandidate : docked->candidates) {
            auto prepared = std::visit(
                [&](const auto& typedRecovery) -> Result<EditorWorkspaceAcceptedState> {
                    using Recovery = std::decay_t<decltype(typedRecovery)>;
                    EditorWorkspaceAcceptedState candidate = accepted_;
                    RemoveHiddenPane(candidate, *hiddenPaneIndex);
                    if constexpr (std::is_same_v<Recovery, EditorWorkspaceTabRecoveryCandidate>) {
                        const SceneDockTarget target = SceneDockPaneLeafTarget{
                            .paneGroup = typedRecovery.paneGroup,
                            .placement = SceneDockPlacement::Tab,
                        };
                        DUCT_TRY(EvaluateSceneDockPolicy(
                            accepted_.layout, accepted_.anchors, *paneRegistry_,
                            {.movingPanes = movingPanes, .target = target}));
                        DUCT_TRY(InsertEditorWorkspacePaneTab(candidate.layout,
                                                              typedRecovery.paneGroup, intent.pane,
                                                              typedRecovery.tabIndex));
                    } else {
                        DUCT_TRY_ASSIGN(auto target,
                                        ClassifyRecoveryTarget(accepted_, typedRecovery));
                        DUCT_TRY(EvaluateSceneDockPolicy(
                            accepted_.layout, accepted_.anchors, *paneRegistry_,
                            {.movingPanes = movingPanes, .target = target}));
                        DUCT_TRY_ASSIGN(auto applied,
                                        SplitEditorWorkspacePane(
                                            candidate.layout, intent.pane, typedRecovery.targetNode,
                                            typedRecovery.axis, typedRecovery.placement,
                                            typedRecovery.firstChildRatio));
                        if (typedRecovery.restoresBottomStrip) {
                            candidate.anchors.bottomStripRoot = applied.paneGroup;
                        }
                    }
                    return FinalizeShowCandidate(std::move(candidate), *paneRegistry_, geometry,
                                                 intent.sizeTier);
                },
                recoveryCandidate);
            if (prepared.IsOk()) {
                return AcceptCandidate(std::move(prepared).Unwrap());
            }
        }
    } else {
        const auto& floating = std::get<EditorWorkspaceFloatingPaneRecovery>(recovery);
        if (HasCapability(descriptor.get().capabilities, EditorPaneCapabilities::Float)) {
            const auto recoveryGroupIndex =
                FindFloatingRecoveryGroup(accepted_.hidden, floating.group);
            if (recoveryGroupIndex.has_value()) {
                EditorWorkspaceAcceptedState candidate = accepted_;
                RemoveHiddenPane(candidate, *hiddenPaneIndex);
                auto& recoveryGroup = candidate.hidden.floatingGroups[*recoveryGroupIndex];
                std::unordered_set<std::string> hiddenPaneKeys;
                for (const auto& hiddenPane : candidate.hidden.panes) {
                    const auto* paneRecovery =
                        std::get_if<EditorWorkspaceFloatingPaneRecovery>(&hiddenPane.recovery);
                    if (paneRecovery != nullptr && paneRecovery->group == floating.group) {
                        hiddenPaneKeys.insert(hiddenPane.pane.value);
                    }
                }
                std::unordered_set<std::uint32_t> visiting;
                DUCT_TRY_ASSIGN(auto projectedRoot,
                                ProjectFloatingRecoveryNode(
                                    recoveryGroup.blueprint, recoveryGroup.blueprint.root,
                                    hiddenPaneKeys, intent.pane, visiting, candidate.layout.nodes));
                if (!projectedRoot.has_value()) {
                    return SessionError<void>(
                        "Workspace floating recovery cannot project an empty product tree");
                }

                if (const auto* stored =
                        std::get_if<EditorWorkspaceStoredFloatingRecoveryPlacement>(
                            &recoveryGroup.placement)) {
                    candidate.layout.floatingRoots.push_back({
                        .root = *projectedRoot,
                        .logicalRect = stored->logicalRect,
                    });
                } else {
                    const auto* visible =
                        std::get_if<EditorWorkspaceVisibleFloatingRecoveryPlacement>(
                            &recoveryGroup.placement);
                    const auto floatingRoot =
                        visible == nullptr
                            ? candidate.layout.floatingRoots.end()
                            : std::ranges::find(candidate.layout.floatingRoots, visible->root,
                                                &EditorWorkspaceFloatingRoot::root);
                    if (floatingRoot == candidate.layout.floatingRoots.end()) {
                        return SessionError<void>(
                            "Workspace floating recovery visible root no longer exists");
                    }
                    const auto oldRoot = floatingRoot->root;
                    const auto logicalRect = floatingRoot->logicalRect;
                    DUCT_TRY(ClearEditorWorkspacePaneTree(candidate.layout, oldRoot));
                    floatingRoot->root = *projectedRoot;
                    candidate.layout.floatingRoots.push_back({
                        .root = oldRoot,
                        .logicalRect = logicalRect,
                    });
                }

                if (hiddenPaneKeys.empty()) {
                    candidate.hidden.floatingGroups.erase(
                        candidate.hidden.floatingGroups.begin() +
                        static_cast<std::ptrdiff_t>(*recoveryGroupIndex));
                } else {
                    recoveryGroup.placement =
                        EditorWorkspaceVisibleFloatingRecoveryPlacement{.root = *projectedRoot};
                }
                auto prepared = FinalizeShowCandidate(std::move(candidate), *paneRegistry_,
                                                      geometry, intent.sizeTier);
                if (prepared.IsOk()) {
                    return AcceptCandidate(std::move(prepared).Unwrap());
                }
            }
        }
    }

    const bool isHierarchy = intent.pane == paneKeys.hierarchy;
    const bool isInspector = intent.pane == paneKeys.inspector;
    if (isHierarchy || isInspector) {
        const auto& counterpart = isHierarchy ? paneKeys.inspector : paneKeys.hierarchy;
        auto counterpartLocation = FindVisiblePaneLocation(accepted_.layout, counterpart);
        if (counterpartLocation.IsOk()) {
            const SceneDockTarget target = SceneDockPaneLeafTarget{
                .paneGroup = counterpartLocation.Unwrap().paneGroup,
                .placement = isHierarchy ? SceneDockPlacement::Top : SceneDockPlacement::Bottom,
            };
            auto prepared =
                PrepareSplitShowCandidate(accepted_, *hiddenPaneIndex, intent.pane, target, false,
                                          *paneRegistry_, geometry, intent.sizeTier);
            if (prepared.IsOk()) {
                return AcceptCandidate(std::move(prepared).Unwrap());
            }
        }
    }

    if (descriptor.get().category == EditorPaneCategory::Utility &&
        accepted_.anchors.bottomStripRoot.has_value()) {
        auto targetGroup =
            FindFirstPaneGroupInTree(accepted_.layout, *accepted_.anchors.bottomStripRoot);
        if (targetGroup.IsOk()) {
            const auto* targetNode = FindNode(accepted_.layout, targetGroup.Unwrap());
            const auto& target = std::get<EditorWorkspacePaneGroup>(targetNode->content);
            const auto rank = UtilityPaneRank(intent.pane, paneKeys);
            const auto insertion = std::ranges::find_if(target.tabs, [&](const auto& pane) {
                return UtilityPaneRank(pane, paneKeys) > rank;
            });
            auto prepared = PrepareTabShowCandidate(
                accepted_, *hiddenPaneIndex, intent.pane, targetGroup.Unwrap(),
                static_cast<std::size_t>(insertion - target.tabs.begin()), *paneRegistry_, geometry,
                intent.sizeTier);
            if (prepared.IsOk()) {
                return AcceptCandidate(std::move(prepared).Unwrap());
            }
        }
    }

    const SceneDockTarget categoryTarget = descriptor.get().category == EditorPaneCategory::Utility
                                               ? SceneDockTarget{SceneDockMainWorkAreaTarget{
                                                     .placement = SceneDockPlacement::Bottom,
                                                 }}
                                               : SceneDockTarget{SceneDockWorkspaceTarget{
                                                     .placement = SceneDockPlacement::Right,
                                                 }};
    const bool establishesBottomStrip = descriptor.get().category == EditorPaneCategory::Utility &&
                                        !accepted_.anchors.bottomStripRoot.has_value();
    auto prepared = PrepareSplitShowCandidate(accepted_, *hiddenPaneIndex, intent.pane,
                                              categoryTarget, establishesBottomStrip,
                                              *paneRegistry_, geometry, intent.sizeTier);
    if (prepared.IsErr()) {
        return Result<void>::Err(std::move(prepared).TakeError());
    }
    return AcceptCandidate(std::move(prepared).Unwrap());
}

auto EditorWorkspaceSession::ResetWorkspace(const EditorResetWorkspaceIntent& intent,
                                            const EditorWorkspaceGeometry& geometry,
                                            const SceneWorkspacePaneKeys& paneKeys,
                                            const EditorSceneWorkspaceLayoutMetrics& metrics)
    -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return SessionError<void>("Workspace reset is based on stale geometry");
    }
    if (pendingPaneDock_.has_value() || paneRegistry_ == nullptr) {
        return SessionError<void>("Workspace reset requires an idle initialized Session");
    }
    const auto& workspaceRect = geometry.scopes.workspace;
    if (metrics.workspaceExtent.width != workspaceRect.width ||
        metrics.workspaceExtent.height != workspaceRect.height ||
        metrics.splitterThickness != geometry.splitterThickness) {
        return SessionError<void>(
            "Workspace reset metrics must describe the observed product geometry");
    }

    DUCT_TRY_ASSIGN(auto defaults,
                    BuildDefaultSceneWorkspaceLayout(*paneRegistry_, paneKeys, metrics));
    EditorWorkspaceAcceptedState candidate{
        .layout = std::move(defaults.layout),
        .anchors = defaults.anchors,
        .toolStation = EditorWorkspaceToolStationState{},
    };
    const auto isBuiltInPane = [&](const EditorPaneStableKey& pane) {
        return pane == paneKeys.hierarchy || pane == paneKeys.inspector ||
               pane == paneKeys.assetBrowser || pane == paneKeys.console || pane == paneKeys.output;
    };
    for (const auto& descriptor : paneRegistry_->Descriptors()) {
        if (!isBuiltInPane(descriptor.stableKey)) {
            candidate.hidden.panes.push_back({
                .pane = descriptor.stableKey,
                .recovery = EditorWorkspaceDockedPaneRecovery{},
            });
        }
    }

    DUCT_TRY(FinalizeWorkspaceCommand(candidate, *paneRegistry_));
    DUCT_TRY(ValidateCommandGeometry(candidate, *paneRegistry_, geometry, intent.sizeTier));
    return AcceptCandidate(std::move(candidate));
}

auto EditorWorkspaceSession::ResizeSplit(const EditorResizeWorkspaceSplitIntent& intent,
                                         const EditorWorkspaceGeometry& geometry) -> Result<void> {
    if (intent.acceptedRevision != revision_ || intent.geometryGeneration == 0) {
        return SessionError<void>("Workspace split resize is based on stale geometry");
    }
    if (pendingPaneDock_.has_value() || paneRegistry_ == nullptr) {
        return SessionError<void>("Workspace split resize requires an idle initialized Session");
    }
    DUCT_TRY_ASSIGN(auto ratio, ResolveWorkspaceSplitRatio({
                                    .layout = accepted_.layout,
                                    .geometry = geometry,
                                    .splitNode = intent.splitNode,
                                    .pointer = intent.pointer,
                                    .sizeTier = intent.sizeTier,
                                }));
    EditorWorkspaceAcceptedState candidate = accepted_;
    DUCT_TRY(SetEditorWorkspaceSplitRatio(candidate.layout, intent.splitNode, ratio));
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, *paneRegistry_));
    DUCT_TRY_ASSIGN(auto resizedGeometry,
                    SolveWorkspaceGeometry({
                        .layout = candidate.layout,
                        .paneRegistry = *paneRegistry_,
                        .anchors = candidate.anchors,
                        .toolStation = candidate.toolStation,
                        .workspaceRect = geometry.scopes.workspace,
                        .viewportSizeContract = geometry.scopeSizeContracts.viewport,
                        .splitterThickness = geometry.splitterThickness,
                        .sizeTier = intent.sizeTier,
                    }));
    (void)resizedGeometry;
    return AcceptCandidate(std::move(candidate));
}

auto EditorWorkspaceSession::BeginPaneDock(const EditorBeginPaneDockIntent& intent)
    -> Result<void> {
    if (intent.baseRevision != revision_) {
        return SessionError<void>("Workspace dock intent is based on a stale revision");
    }
    if (paneRegistry_ == nullptr || paneRegistry_->Find(intent.pane).IsErr()) {
        return SessionError<void>("Workspace dock intent references an unregistered Pane");
    }
    const auto* sourceNode = FindNode(accepted_.layout, intent.sourcePaneGroup);
    const auto* sourceGroup = sourceNode == nullptr
                                  ? nullptr
                                  : std::get_if<EditorWorkspacePaneGroup>(&sourceNode->content);
    if (sourceGroup == nullptr ||
        std::ranges::find(sourceGroup->tabs, intent.pane) == sourceGroup->tabs.end()) {
        return SessionError<void>("Workspace dock intent Pane does not belong to its source group");
    }

    CancelPaneDock();
    pendingPaneDock_ = PendingPaneDock{
        .pane = intent.pane,
        .sourcePaneGroup = intent.sourcePaneGroup,
        .baseRevision = intent.baseRevision,
    };
    return Result<void>::Ok();
}

auto EditorWorkspaceSession::UpdatePaneDock(const EditorUpdatePaneDockIntent& intent,
                                            const EditorWorkspaceGeometry& geometry)
    -> Result<void> {
    if (!pendingPaneDock_.has_value() || pendingPaneDock_->baseRevision != revision_ ||
        intent.acceptedRevision != revision_) {
        CancelPaneDock();
        return SessionError<void>("Workspace dock update has no current drag transaction");
    }
    if (!PointIsFinite(intent.pointer)) {
        CancelPaneDock();
        return SessionError<void>("Workspace dock pointer must be finite");
    }

    if (interaction_.activeScope.has_value() &&
        PointerHitsCurrentTarget(interaction_, intent.pointer)) {
        return RefreshDockFeedback(intent, geometry);
    }
    const auto candidateScope = ResolveCandidateScope(accepted_, geometry, intent.pointer);
    if (interaction_.activeScope.has_value() && candidateScope.has_value() &&
        *interaction_.activeScope == *candidateScope) {
        interaction_.candidateScope = interaction_.activeScope;
        return RefreshDockFeedback(intent, geometry);
    }
    if (interaction_.activeScope.has_value() &&
        ScopeReachesPointThroughHysteresis(accepted_, *interaction_.activeScope, geometry,
                                           intent.pointer)) {
        interaction_.candidateScope = interaction_.activeScope;
        return RefreshDockFeedback(intent, geometry);
    }
    if (!candidateScope.has_value()) {
        interaction_.candidateScope.reset();
        interaction_.activeScope.reset();
        interaction_.candidateSince.reset();
        ClearDockFeedback();
        return Result<void>::Ok();
    }
    if (!interaction_.candidateScope.has_value() ||
        *interaction_.candidateScope != *candidateScope) {
        interaction_.candidateScope = candidateScope;
        interaction_.activeScope.reset();
        interaction_.candidateSince = intent.observedAt;
        ClearDockFeedback();
        return Result<void>::Ok();
    }
    if (!interaction_.candidateSince.has_value() ||
        intent.observedAt < *interaction_.candidateSince) {
        CancelPaneDock();
        return SessionError<void>("Workspace dock observation time must be monotonic");
    }
    if (!interaction_.activeScope.has_value() &&
        intent.observedAt - *interaction_.candidateSince < kDockScopeActivationDelay) {
        ClearDockFeedback();
        return Result<void>::Ok();
    }

    interaction_.activeScope = interaction_.candidateScope;
    return RefreshDockFeedback(intent, geometry);
}

auto EditorWorkspaceSession::RefreshDockFeedback(const EditorUpdatePaneDockIntent& intent,
                                                 const EditorWorkspaceGeometry& geometry)
    -> Result<void> {
    if (!interaction_.activeScope.has_value()) {
        ClearDockFeedback();
        return Result<void>::Ok();
    }

    auto targets = BuildScopeTargets(*interaction_.activeScope);
    std::vector<SceneDockTarget> acceptedTargets;
    acceptedTargets.reserve(targets.size());
    for (const auto& target : targets) {
        if (!DockTargetCanBeOffered(accepted_, *paneRegistry_, geometry, pendingPaneDock_->pane,
                                    pendingPaneDock_->sourcePaneGroup, target)) {
            continue;
        }
        acceptedTargets.push_back(target);
    }

    auto targetGeometry = ResolveWorkspaceDockTargets(geometry, acceptedTargets);
    if (targetGeometry.IsErr()) {
        ClearDockFeedback();
        return Result<void>::Ok();
    }
    interaction_.targets = std::move(targetGeometry).Unwrap();
    interaction_.highlightedTarget.reset();
    interaction_.previewRect.reset();
    preparedPaneDock_.reset();
    for (std::size_t index = 0; index < interaction_.targets.size(); ++index) {
        if (!ContainsPoint(interaction_.targets[index].hitRect, intent.pointer)) {
            continue;
        }
        auto prepared = PreparePaneDock(interaction_.targets[index].target, geometry,
                                        intent.sizeTier, intent.geometryGeneration);
        if (prepared.IsErr()) {
            break;
        }
        interaction_.highlightedTarget = interaction_.targets[index].target;
        interaction_.previewRect = prepared.Unwrap().exactPreviewRect;
        preparedPaneDock_ = std::move(prepared).Unwrap();
        break;
    }
    return Result<void>::Ok();
}

auto EditorWorkspaceSession::PreparePaneDock(const SceneDockTarget& target,
                                             const EditorWorkspaceGeometry& geometry,
                                             EditorWorkspaceSizeTier sizeTier,
                                             std::uint64_t geometryGeneration) const
    -> Result<PreparedPaneDock> {
    if (!pendingPaneDock_.has_value() || paneRegistry_ == nullptr) {
        return SessionError<PreparedPaneDock>(
            "Workspace dock proposal requires a current drag transaction");
    }

    EditorWorkspaceAcceptedState candidate = accepted_;
    EditorWorkspaceNodeId movingRoot;
    if (const auto* paneTarget = std::get_if<SceneDockPaneLeafTarget>(&target);
        paneTarget != nullptr && paneTarget->placement == SceneDockPlacement::Tab) {
        if (paneTarget->paneGroup == pendingPaneDock_->sourcePaneGroup) {
            return SessionError<PreparedPaneDock>(
                "Workspace dock proposal cannot transfer a Pane to its current group");
        }
        const auto* targetNode = FindNode(candidate.layout, paneTarget->paneGroup);
        const auto* targetGroup = targetNode == nullptr
                                      ? nullptr
                                      : std::get_if<EditorWorkspacePaneGroup>(&targetNode->content);
        if (targetGroup == nullptr) {
            return SessionError<PreparedPaneDock>(
                "Workspace dock Tab target must identify a Pane group");
        }
        const auto destinationIndex = targetGroup->tabs.size();
        DUCT_TRY(TransferEditorWorkspacePaneTab(candidate.layout, pendingPaneDock_->sourcePaneGroup,
                                                paneTarget->paneGroup, pendingPaneDock_->pane,
                                                destinationIndex));
        movingRoot = paneTarget->paneGroup;
    } else {
        DUCT_TRY_ASSIGN(auto split, ResolveWorkspaceDockSplit({
                                        .layout = accepted_.layout,
                                        .paneRegistry = *paneRegistry_,
                                        .anchors = accepted_.anchors,
                                        .geometry = geometry,
                                        .movingPane = pendingPaneDock_->pane,
                                        .target = target,
                                    }));
        DUCT_TRY_ASSIGN(
            auto placement,
            SplitPlacement(std::visit([](const auto& value) { return value.placement; }, target)));
        DUCT_TRY_ASSIGN(auto applied, SplitEditorWorkspacePaneTab(
                                          candidate.layout, pendingPaneDock_->sourcePaneGroup,
                                          pendingPaneDock_->pane, split.targetNode, split.axis,
                                          placement, split.firstChildRatio));
        if (std::holds_alternative<SceneDockViewportTarget>(target) &&
            candidate.anchors.mainWorkAreaRoot == split.targetNode) {
            candidate.anchors.mainWorkAreaRoot = applied.split;
        }
        movingRoot = applied.paneGroup;
    }

    DUCT_TRY_ASSIGN(auto remap, NormalizeEditorWorkspaceLayout(candidate.layout));
    DUCT_TRY(ValidateEditorWorkspaceLayout(candidate.layout, *paneRegistry_));
    DUCT_TRY(RemapAcceptedReferences(candidate, remap));
    DUCT_TRY_ASSIGN(movingRoot, RemapRequiredNode(remap, movingRoot, "moving Pane group"));
    DUCT_TRY_ASSIGN(auto policyTarget, RemapDockTarget(target, remap));
    DUCT_TRY(ValidateEditorWorkspaceAcceptedState(candidate, *paneRegistry_));
    const std::array movingPanes{pendingPaneDock_->pane};
    DUCT_TRY(EvaluateSceneDockPolicy(candidate.layout, candidate.anchors, *paneRegistry_,
                                     {.movingPanes = movingPanes, .target = policyTarget}));
    DUCT_TRY_ASSIGN(auto candidateGeometry,
                    SolveWorkspaceGeometry({
                        .layout = candidate.layout,
                        .paneRegistry = *paneRegistry_,
                        .anchors = candidate.anchors,
                        .toolStation = candidate.toolStation,
                        .workspaceRect = geometry.scopes.workspace,
                        .viewportSizeContract = geometry.scopeSizeContracts.viewport,
                        .splitterThickness = geometry.splitterThickness,
                        .sizeTier = sizeTier,
                    }));
    DUCT_TRY_ASSIGN(auto exactPreviewRect, ResolveWorkspaceDockSplitPreviewRect(
                                               candidate.layout, candidateGeometry, movingRoot));
    return Result<PreparedPaneDock>::Ok({
        .candidate = std::move(candidate),
        .exactPreviewRect = exactPreviewRect,
        .baseRevision = pendingPaneDock_->baseRevision,
        .geometryGeneration = geometryGeneration,
    });
}

auto EditorWorkspaceSession::CommitPaneDock(const EditorCommitPaneDockIntent& intent)
    -> Result<void> {
    if (!pendingPaneDock_.has_value() || !preparedPaneDock_.has_value() ||
        intent.baseRevision != revision_ || intent.baseRevision != pendingPaneDock_->baseRevision ||
        intent.baseRevision != preparedPaneDock_->baseRevision ||
        intent.geometryGeneration != preparedPaneDock_->geometryGeneration) {
        CancelPaneDock();
        return SessionError<void>("Workspace dock commit is stale or has no prepared proposal");
    }
    return AcceptCandidate(std::move(preparedPaneDock_->candidate));
}

auto EditorWorkspaceSession::AcceptCandidate(EditorWorkspaceAcceptedState candidate)
    -> Result<void> {
    if (revision_ == std::numeric_limits<std::uint64_t>::max()) {
        CancelPaneDock();
        return SessionError<void>("Workspace revision cannot advance past its maximum value");
    }
    accepted_ = std::move(candidate);
    ++revision_;
    persistenceDirty_ = true;
    CancelPaneDock();
    return Result<void>::Ok();
}

void EditorWorkspaceSession::ClearDockFeedback() noexcept {
    interaction_.targets.clear();
    interaction_.highlightedTarget.reset();
    interaction_.previewRect.reset();
    preparedPaneDock_.reset();
}

void EditorWorkspaceSession::CancelPaneDock() noexcept {
    interaction_ = {};
    pendingPaneDock_.reset();
    preparedPaneDock_.reset();
}

auto EditorWorkspaceSession::CreatePersistenceSnapshot() const
    -> EditorWorkspacePersistenceSnapshot {
    return {.acceptedState = accepted_, .revision = revision_};
}

auto EditorWorkspaceSession::AcknowledgePersistenceWrite(std::uint64_t persistedRevision)
    -> Result<void> {
    if (persistedRevision > revision_) {
        return SessionError<void>(
            "Workspace persistence acknowledgement references a future revision");
    }
    if (persistedRevision == revision_) {
        persistenceDirty_ = false;
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
