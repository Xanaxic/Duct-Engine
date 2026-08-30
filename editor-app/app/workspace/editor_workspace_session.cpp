#include "editor_workspace_session.h"

#include "editor_pane_registry.h"
#include "editor_scene_pane_keys.h"
#include "editor_scene_workspace_layout_defaults.h"
#include "editor_scene_workspace_policy.h"
#include "editor_workspace_layout_ops.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

constexpr float kBottomStripSpanHoldDurationSeconds = 0.25F;
constexpr std::array<SceneDockTarget, 6> kHostDockTargets{
    SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = SceneDockEdge::Left},
    SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = SceneDockEdge::Right},
    SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = SceneDockEdge::Bottom},
    SceneDockEdgeTarget{.scope = SceneDockScope::Outer, .edge = SceneDockEdge::Left},
    SceneDockEdgeTarget{.scope = SceneDockScope::Outer, .edge = SceneDockEdge::Right},
    SceneDockEdgeTarget{.scope = SceneDockScope::Outer, .edge = SceneDockEdge::Bottom},
};

template <typename Value> [[nodiscard]] auto SessionError(std::string message) -> Result<Value> {
    return Result<Value>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto PointIsFinite(EditorWorkspaceLogicalPoint point) noexcept -> bool {
    return std::isfinite(point.x) && std::isfinite(point.y);
}

[[nodiscard]] auto FindNodeGeometryRect(const EditorWorkspaceGeometry& geometry,
                                        EditorWorkspaceNodeId nodeId)
    -> Result<EditorWorkspaceLogicalRect> {
    const auto found =
        std::ranges::find(geometry.tree.nodes, nodeId, &EditorWorkspaceNodeGeometry::nodeId);
    if (found == geometry.tree.nodes.end()) {
        return SessionError<EditorWorkspaceLogicalRect>(
            "Workspace geometry is missing a required node rectangle");
    }
    return Result<EditorWorkspaceLogicalRect>::Ok(found->rect);
}

[[nodiscard]] auto FindNodeContract(const EditorWorkspaceGeometry& geometry,
                                    EditorWorkspaceNodeId nodeId)
    -> Result<EditorWorkspaceSizeContract> {
    const auto found = std::ranges::find(geometry.nodeSizeContracts, nodeId,
                                         &EditorWorkspaceNodeSizeContract::nodeId);
    if (found == geometry.nodeSizeContracts.end()) {
        return SessionError<EditorWorkspaceSizeContract>(
            "Workspace geometry is missing a required node size contract");
    }
    return Result<EditorWorkspaceSizeContract>::Ok(found->contract);
}

[[nodiscard]] auto SplitPlacement(SceneDockPlacement placement)
    -> Result<EditorWorkspaceSplitPlacement>;

[[nodiscard]] auto PointInRect(const EditorWorkspaceLogicalRect& rect,
                               EditorWorkspaceLogicalPoint point) noexcept -> bool {
    return point.x >= rect.x && point.x <= rect.x + rect.width && point.y >= rect.y &&
           point.y <= rect.y + rect.height;
}

[[nodiscard]] auto FindDockTargetAtPoint(std::span<const EditorWorkspaceDockTargetGeometry> targets,
                                         EditorWorkspaceLogicalPoint point) noexcept
    -> const EditorWorkspaceDockTargetGeometry* {
    const auto found = std::ranges::find_if(targets, [&](const auto& target) {
        return target.enabled && PointInRect(target.hitRect, point);
    });
    return found == targets.end() ? nullptr : &*found;
}

[[nodiscard]] auto FindNode(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId nodeId)
    -> const EditorWorkspaceNode* {
    const auto found = std::ranges::find(layout.nodes.Nodes(), nodeId, &EditorWorkspaceNode::id);
    return found == layout.nodes.Nodes().end() ? nullptr : &*found;
}

[[nodiscard]] auto FindParentSplitNode(const EditorWorkspaceLayout& layout,
                                       EditorWorkspaceNodeId child)
    -> std::optional<EditorWorkspaceNodeId> {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node.content);
        if (split != nullptr && (split->first == child || split->second == child)) {
            return node.id;
        }
    }
    return std::nullopt;
}

struct WorkspaceSideColumn {
    SceneDockEdge edge = SceneDockEdge::Left;
    EditorWorkspaceNodeId root;
    std::optional<EditorWorkspaceNodeId> localSplit;
};

[[nodiscard]] auto CollectLocalSideColumns(const EditorWorkspaceAcceptedState& state)
    -> Result<std::vector<WorkspaceSideColumn>> {
    std::vector<WorkspaceSideColumn> columns;
    auto viewportBranch = state.anchors.viewportLeaf;
    while (viewportBranch != state.anchors.mainWorkAreaRoot) {
        const auto parentId = FindParentSplitNode(state.layout, viewportBranch);
        if (!parentId.has_value()) {
            return SessionError<std::vector<WorkspaceSideColumn>>(
                "Main Work Area lost the Viewport ancestor chain");
        }
        const auto* parentNode = FindNode(state.layout, *parentId);
        const auto* split = parentNode == nullptr
                                ? nullptr
                                : std::get_if<EditorWorkspaceBinarySplit>(&parentNode->content);
        if (split == nullptr) {
            return SessionError<std::vector<WorkspaceSideColumn>>(
                "Main Work Area Viewport ancestor is not a split");
        }
        const bool viewportIsFirst = split->first == viewportBranch;
        if (!viewportIsFirst && split->second != viewportBranch) {
            return SessionError<std::vector<WorkspaceSideColumn>>(
                "Main Work Area split lost its Viewport branch");
        }
        if (split->axis == EditorWorkspaceSplitAxis::LeftRight) {
            columns.push_back({
                .edge = viewportIsFirst ? SceneDockEdge::Right : SceneDockEdge::Left,
                .root = viewportIsFirst ? split->second : split->first,
                .localSplit = *parentId,
            });
        }
        viewportBranch = *parentId;
    }
    return Result<std::vector<WorkspaceSideColumn>>::Ok(std::move(columns));
}

[[nodiscard]] auto FindLocalSideBoundary(const EditorWorkspaceAcceptedState& state,
                                         EditorWorkspaceNodeId splitNode)
    -> Result<std::optional<WorkspaceSideColumn>> {
    DUCT_TRY_ASSIGN(const auto columns, CollectLocalSideColumns(state));
    const auto found = std::ranges::find_if(
        columns, [&](const auto& column) { return column.localSplit == splitNode; });
    if (found == columns.end()) {
        return Result<std::optional<WorkspaceSideColumn>>::Ok(std::nullopt);
    }
    return Result<std::optional<WorkspaceSideColumn>>::Ok(*found);
}

[[nodiscard]] auto SetSideRememberedWidth(SceneWorkspaceAnchors& anchors, SceneDockEdge edge,
                                          float logicalWidth) -> Result<void> {
    if (!std::isfinite(logicalWidth) || logicalWidth <= 0.0F) {
        return SessionError<void>("Workspace Side resize produced an invalid width");
    }
    if (edge == SceneDockEdge::Left) {
        anchors.leftSideRememberedWidth = logicalWidth;
        return Result<void>::Ok();
    }
    if (edge == SceneDockEdge::Right) {
        anchors.rightSideRememberedWidth = logicalWidth;
        return Result<void>::Ok();
    }
    return SessionError<void>("Workspace Side resize requires a horizontal edge");
}

[[nodiscard]] auto AdoptLocalSplit(EditorWorkspaceAcceptedState& candidate,
                                   EditorWorkspaceNodeId split) -> Result<void> {
    const auto currentRoot = candidate.anchors.mainWorkAreaRoot;
    DUCT_TRY_ASSIGN(const auto currentContainsSplit,
                    EditorWorkspaceSubtreeContainsNode(candidate.layout, currentRoot, split));
    if (currentContainsSplit) {
        return Result<void>::Ok();
    }

    DUCT_TRY_ASSIGN(const auto splitContainsCurrent,
                    EditorWorkspaceSubtreeContainsNode(candidate.layout, split, currentRoot));
    if (!splitContainsCurrent) {
        return SessionError<void>("Local dock must stay inside the main work area");
    }
    candidate.anchors.mainWorkAreaRoot = split;
    return Result<void>::Ok();
}

[[nodiscard]] auto AxisLength(const EditorWorkspaceLogicalRect& rect,
                              EditorWorkspaceSplitAxis axis) noexcept -> float {
    return axis == EditorWorkspaceSplitAxis::LeftRight ? rect.width : rect.height;
}

[[nodiscard]] auto AxisMinimum(const EditorWorkspaceSizeContract& contract,
                               EditorWorkspaceSplitAxis axis,
                               EditorWorkspaceSizeTier sizeTier) noexcept -> float {
    const auto& minimum = sizeTier == EditorWorkspaceSizeTier::UsableMinimum
                              ? contract.usableMinimum
                              : contract.emergencyMinimum;
    return axis == EditorWorkspaceSplitAxis::LeftRight ? minimum.width : minimum.height;
}

[[nodiscard]] auto FitAlignedAncestors(EditorWorkspaceAcceptedState& candidate,
                                        const EditorWorkspaceGeometry& solvedGeometry,
                                        EditorWorkspaceNodeId localSplit,
                                        EditorWorkspaceSplitAxis axis, float requiredAxisLength)
    -> Result<void> {
    if (!std::isfinite(requiredAxisLength) || requiredAxisLength <= 0.0F) {
        return SessionError<void>("Pane split reflow requires a finite positive axis length");
    }
    float branchRequirement = requiredAxisLength;
    auto current = localSplit;
    while (const auto parentId = FindParentSplitNode(candidate.layout, current)) {
        const auto* parentNode = FindNode(candidate.layout, *parentId);
        const auto* parent = parentNode == nullptr
                                 ? nullptr
                                 : std::get_if<EditorWorkspaceBinarySplit>(&parentNode->content);
        if (parent == nullptr) {
            return SessionError<void>("Pane split reflow requires a valid ancestor split");
        }
        if (parent->axis != axis) {
            current = *parentId;
            continue;
        }

        DUCT_TRY_ASSIGN(const auto parentRect, FindNodeGeometryRect(solvedGeometry, *parentId));
        DUCT_TRY_ASSIGN(const auto branchRect, FindNodeGeometryRect(solvedGeometry, current));
        const bool branchIsFirst = parent->first == current;
        const auto sibling = branchIsFirst ? parent->second : parent->first;
        DUCT_TRY_ASSIGN(const auto siblingContract, FindNodeContract(solvedGeometry, sibling));
        const float currentAvailable =
            AxisLength(parentRect, axis) - solvedGeometry.splitterThickness;
        const float currentBranchLength = AxisLength(branchRect, axis);
        const float siblingMinimum = AxisMinimum(siblingContract, axis, solvedGeometry.sizeTier);
        const float desiredBranchLength = std::max(currentBranchLength, branchRequirement);
        const float available =
            std::max(currentAvailable, desiredBranchLength + siblingMinimum);
        if (!std::isfinite(available) || available <= 0.0F) {
            return SessionError<void>("Pane split reflow produced invalid ancestor geometry");
        }
        const float firstLength =
            branchIsFirst ? desiredBranchLength : available - desiredBranchLength;
        const float ratio = firstLength / available;
        if (!std::isfinite(ratio) || ratio <= 0.0F || ratio >= 1.0F) {
            return SessionError<void>("Pane split reflow produced an invalid ancestor ratio");
        }
        DUCT_TRY(SetEditorWorkspaceSplitRatio(candidate.layout, *parentId, ratio));
        branchRequirement = available + solvedGeometry.splitterThickness;
        current = *parentId;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto FindPaneGroupAtPoint(const EditorWorkspaceLayout& layout,
                                        const EditorWorkspaceGeometry& geometry,
                                        EditorWorkspaceLogicalPoint point)
    -> std::optional<EditorWorkspaceNodeId> {
    std::optional<EditorWorkspaceNodeId> found;
    float foundArea = 0.0F;
    for (const auto& nodeGeometry : geometry.tree.nodes) {
        const auto* node = FindNode(layout, nodeGeometry.nodeId);
        if (node == nullptr || !std::holds_alternative<EditorWorkspacePaneGroup>(node->content) ||
            !PointInRect(nodeGeometry.rect, point)) {
            continue;
        }
        const float area = nodeGeometry.rect.width * nodeGeometry.rect.height;
        if (!found.has_value() || area < foundArea) {
            found = nodeGeometry.nodeId;
            foundArea = area;
        }
    }
    return found;
}

void ReplaceContainerRoot(SceneWorkspaceAnchors& anchors, EditorWorkspaceNodeId oldRoot,
                          EditorWorkspaceNodeId newRoot) {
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

[[nodiscard]] auto ApplyProductRootChange(SceneWorkspaceAnchors& anchors,
                                          const EditorWorkspaceRootChange& change) -> Result<void> {
    bool matched = false;
    if (anchors.mainWorkAreaRoot == change.previousRoot) {
        if (!change.replacementRoot.has_value()) {
            return SessionError<void>("Workspace command cannot remove the main work area root");
        }
        anchors.mainWorkAreaRoot = *change.replacementRoot;
        matched = true;
    }
    if (anchors.leftSideRoot == change.previousRoot) {
        anchors.leftSideRoot = change.replacementRoot;
        matched = true;
    }
    if (anchors.rightSideRoot == change.previousRoot) {
        anchors.rightSideRoot = change.replacementRoot;
        matched = true;
    }
    if (anchors.bottomStrip.root == change.previousRoot) {
        anchors.bottomStrip.root = change.replacementRoot;
        matched = true;
    }
    if (!matched) {
        return SessionError<void>("Workspace command could not resolve a changed product root");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ApplyPaneSplitRootChanges(SceneWorkspaceAnchors& anchors,
                                             const EditorWorkspacePaneSplit& split)
    -> Result<void> {
    if (split.vacatedRoot.has_value()) {
        DUCT_TRY(ApplyProductRootChange(anchors, *split.vacatedRoot));
    }
    if (split.occupiedRoot.has_value()) {
        DUCT_TRY(ApplyProductRootChange(anchors, *split.occupiedRoot));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CoverageAfterOuterDock(EditorBottomStripCoverage coverage, SceneDockEdge edge)
    -> Result<EditorBottomStripCoverage> {
    if (edge == SceneDockEdge::Bottom) {
        return Result<EditorBottomStripCoverage>::Ok(coverage);
    }
    if (edge == SceneDockEdge::Left) {
        if (coverage == EditorBottomStripCoverage::LeftAndMain) {
            return Result<EditorBottomStripCoverage>::Ok(EditorBottomStripCoverage::Main);
        }
        if (coverage == EditorBottomStripCoverage::Full) {
            return Result<EditorBottomStripCoverage>::Ok(EditorBottomStripCoverage::MainAndRight);
        }
        if (coverage == EditorBottomStripCoverage::Main ||
            coverage == EditorBottomStripCoverage::MainAndRight) {
            return Result<EditorBottomStripCoverage>::Ok(coverage);
        }
    }
    if (edge == SceneDockEdge::Right) {
        if (coverage == EditorBottomStripCoverage::MainAndRight) {
            return Result<EditorBottomStripCoverage>::Ok(EditorBottomStripCoverage::Main);
        }
        if (coverage == EditorBottomStripCoverage::Full) {
            return Result<EditorBottomStripCoverage>::Ok(EditorBottomStripCoverage::LeftAndMain);
        }
        if (coverage == EditorBottomStripCoverage::Main ||
            coverage == EditorBottomStripCoverage::LeftAndMain) {
            return Result<EditorBottomStripCoverage>::Ok(coverage);
        }
    }
    return SessionError<EditorBottomStripCoverage>(
        "Outer dock requires a valid edge and Bottom Strip coverage");
}

[[nodiscard]] auto ApplyOuterDock(EditorWorkspaceAcceptedState& candidate, SceneDockEdge edge,
                                  EditorWorkspaceNodeId root) -> Result<void> {
    auto* destination = DockOuterRoot(candidate.anchors, edge);
    if (destination == nullptr) {
        return SessionError<void>("Outer dock edge is invalid");
    }
    DUCT_TRY_ASSIGN(candidate.anchors.bottomStrip.coverage,
                    CoverageAfterOuterDock(candidate.anchors.bottomStrip.coverage, edge));
    *destination = root;
    return Result<void>::Ok();
}

[[nodiscard]] auto PaneGroupCategory(const EditorWorkspaceLayout& layout,
                                     const FrozenEditorPaneRegistry& paneRegistry,
                                     EditorWorkspaceNodeId paneGroup)
    -> std::optional<EditorPaneCategory> {
    const auto* node = FindNode(layout, paneGroup);
    const auto* group =
        node == nullptr ? nullptr : std::get_if<EditorWorkspacePaneGroup>(&node->content);
    if (group == nullptr || group->tabs.empty()) {
        return std::nullopt;
    }
    auto descriptor = paneRegistry.Find(group->tabs.front());
    if (descriptor.IsErr()) {
        return std::nullopt;
    }
    return descriptor.Unwrap().get().category;
}

[[nodiscard]] auto MovingPaneCategory(const FrozenEditorPaneRegistry& paneRegistry,
                                      const EditorPaneStableKey& pane)
    -> std::optional<EditorPaneCategory> {
    auto descriptor = paneRegistry.Find(pane);
    if (descriptor.IsErr()) {
        return std::nullopt;
    }
    return descriptor.Unwrap().get().category;
}

[[nodiscard]] auto FindMovedGroup(const EditorWorkspaceLayout& layout,
                                  const EditorPaneStableKey& pane)
    -> Result<EditorWorkspaceNodeId> {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node.content);
        if (group != nullptr && std::ranges::find(group->tabs, pane) != group->tabs.end()) {
            return Result<EditorWorkspaceNodeId>::Ok(node.id);
        }
    }
    return SessionError<EditorWorkspaceNodeId>(
        "Pane split lost the moving pane after normalization");
}

constexpr std::array kPaneLeafSplitPlacements{
    SceneDockPlacement::Left,
    SceneDockPlacement::Right,
    SceneDockPlacement::Top,
    SceneDockPlacement::Bottom,
};

[[nodiscard]] auto PaneLeafTargets(EditorWorkspaceNodeId paneGroup)
    -> std::array<SceneDockTarget, 5> {
    return {
        SceneDockPaneTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Tab},
        SceneDockPaneTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Left},
        SceneDockPaneTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Right},
        SceneDockPaneTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Top},
        SceneDockPaneTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Bottom},
    };
}

struct PreparedPaneDockSplit {
    EditorWorkspaceAcceptedState candidate;
    SceneDockTarget target;
    EditorWorkspaceDockPreviewGeometry preview;
};

struct DockTargetSelection {
    std::vector<EditorWorkspaceDockTargetGeometry> dockTargets;
    std::optional<EditorWorkspaceDockTargetGeometry> hitTarget;
};

[[nodiscard]] auto ResolveDockTargetSelection(const EditorWorkspaceGeometry& geometry,
                                              std::span<const SceneDockTarget> publishedTargets,
                                              std::span<const SceneDockTarget> approvedTargets,
                                              EditorWorkspaceLogicalPoint pointer)
    -> Result<DockTargetSelection> {
    auto resolvedTargets = ResolveWorkspaceDockTargets(geometry, publishedTargets);
    if (resolvedTargets.IsErr()) {
        return Result<DockTargetSelection>::Err(std::move(resolvedTargets).TakeError());
    }

    DockTargetSelection selection{
        .dockTargets = std::move(resolvedTargets).Unwrap(),
    };
    for (auto& target : selection.dockTargets) {
        target.enabled = std::ranges::find(approvedTargets, target.target) != approvedTargets.end();
    }
    if (const auto* hitTarget = FindDockTargetAtPoint(selection.dockTargets, pointer);
        hitTarget != nullptr) {
        selection.hitTarget = *hitTarget;
    }
    return Result<DockTargetSelection>::Ok(std::move(selection));
}

[[nodiscard]] auto TakePreparedDockSplit(std::vector<PreparedPaneDockSplit>& preparedSplits,
                                         const SceneDockTarget& target,
                                         std::string_view missingPreparedMessage)
    -> Result<PreparedPaneDockSplit> {
    const auto prepared = std::ranges::find(preparedSplits, target, &PreparedPaneDockSplit::target);
    if (prepared == preparedSplits.end()) {
        return SessionError<PreparedPaneDockSplit>(std::string(missingPreparedMessage));
    }
    return Result<PreparedPaneDockSplit>::Ok(std::move(*prepared));
}

[[nodiscard]] auto FinalizeWorkspaceCommand(EditorWorkspaceAcceptedState& candidate,
                                            const FrozenEditorPaneRegistry& paneRegistry)
    -> Result<void>;

[[nodiscard]] auto SolveCandidateGeometry(const EditorWorkspaceAcceptedState& candidate,
                                          const FrozenEditorPaneRegistry& paneRegistry,
                                          const EditorWorkspaceGeometry& currentGeometry)
    -> Result<EditorWorkspaceGeometry> {
    return SolveWorkspaceGeometry({
        .layout = candidate.layout,
        .paneRegistry = paneRegistry,
        .anchors = candidate.anchors,
        .toolStation = candidate.toolStation,
        .workspaceRect = currentGeometry.scopes.workspace,
        .viewportSizeContract = currentGeometry.viewportSizeContract,
        .splitterThickness = currentGeometry.splitterThickness,
        .uiScale = currentGeometry.uiScale,
        .sizeTier = currentGeometry.sizeTier,
        .paneTabHeight = currentGeometry.paneTabHeight,
    });
}

[[nodiscard]] auto PreserveEqualSplit(
    EditorWorkspaceAcceptedState& candidate, const FrozenEditorPaneRegistry& paneRegistry,
    const EditorWorkspaceGeometry& currentGeometry, EditorWorkspaceGeometry candidateGeometry,
    EditorWorkspaceNodeId incomingGroup, const EditorWorkspaceEqualPaneSplit& plan)
    -> Result<EditorWorkspaceGeometry> {
    if (!plan.requiresAlignedAncestorReflow) {
        return Result<EditorWorkspaceGeometry>::Ok(std::move(candidateGeometry));
    }

    const auto localSplit = FindParentSplitNode(candidate.layout, incomingGroup);
    if (!localSplit.has_value()) {
        return SessionError<EditorWorkspaceGeometry>(
            "Equal Pane split lost its committed split node");
    }
    DUCT_TRY(FitAlignedAncestors(candidate, candidateGeometry, *localSplit, plan.axis,
                                 plan.requiredAxisLength));
    DUCT_TRY_ASSIGN(candidateGeometry,
                    SolveCandidateGeometry(candidate, paneRegistry, currentGeometry));
    DUCT_TRY_ASSIGN(const auto splitRect, FindNodeGeometryRect(candidateGeometry, *localSplit));
    if (AxisLength(splitRect, plan.axis) + 0.01F < plan.requiredAxisLength) {
        return SessionError<EditorWorkspaceGeometry>(
            "Workspace capacity cannot preserve the requested equal Pane split");
    }
    return Result<EditorWorkspaceGeometry>::Ok(std::move(candidateGeometry));
}

[[nodiscard]] auto FindSideColumn(const EditorWorkspaceAcceptedState& candidate,
                                  EditorWorkspaceNodeId paneGroup)
    -> Result<std::optional<WorkspaceSideColumn>> {
    const std::array outerSides{
        std::pair{SceneDockEdge::Left, candidate.anchors.leftSideRoot},
        std::pair{SceneDockEdge::Right, candidate.anchors.rightSideRoot},
    };
    for (const auto& [edge, root] : outerSides) {
        if (!root.has_value()) {
            continue;
        }
        DUCT_TRY_ASSIGN(const bool contains,
                        EditorWorkspaceSubtreeContainsNode(candidate.layout, *root, paneGroup));
        if (contains) {
            return Result<std::optional<WorkspaceSideColumn>>::Ok(
                WorkspaceSideColumn{.edge = edge, .root = *root});
        }
    }

    DUCT_TRY_ASSIGN(const auto localColumns, CollectLocalSideColumns(candidate));
    for (const auto& column : localColumns) {
        DUCT_TRY_ASSIGN(const bool contains, EditorWorkspaceSubtreeContainsNode(
                                                 candidate.layout, column.root, paneGroup));
        if (contains) {
            return Result<std::optional<WorkspaceSideColumn>>::Ok(column);
        }
    }
    return Result<std::optional<WorkspaceSideColumn>>::Ok(std::nullopt);
}

[[nodiscard]] auto PrepareSideColumn(EditorWorkspaceAcceptedState& candidate,
                                     const FrozenEditorPaneRegistry& paneRegistry,
                                     const EditorWorkspaceGeometry& currentGeometry,
                                     const EditorPaneStableKey& anchorPane, bool alignColumn)
    -> Result<EditorWorkspaceGeometry> {
    DUCT_TRY_ASSIGN(auto candidateGeometry,
                    SolveCandidateGeometry(candidate, paneRegistry, currentGeometry));
    DUCT_TRY_ASSIGN(const auto paneGroup, FindMovedGroup(candidate.layout, anchorPane));
    DUCT_TRY_ASSIGN(const auto sideColumn, FindSideColumn(candidate, paneGroup));
    if (!sideColumn.has_value()) {
        return Result<EditorWorkspaceGeometry>::Ok(std::move(candidateGeometry));
    }

    DUCT_TRY_ASSIGN(const auto columnContract,
                    FindNodeContract(candidateGeometry, sideColumn->root));
    DUCT_TRY_ASSIGN(const float preferredWidth,
                    ResolveWorkspaceSidePreferredWidth(candidate.anchors, candidateGeometry,
                                                       sideColumn->edge, columnContract));
    const float scale = candidateGeometry.uiScale.Value();
    const float columnMinimum = AxisMinimum(columnContract, EditorWorkspaceSplitAxis::LeftRight,
                                            candidateGeometry.sizeTier);
    float& rememberedWidth = sideColumn->edge == SceneDockEdge::Left
                                 ? candidate.anchors.leftSideRememberedWidth
                                 : candidate.anchors.rightSideRememberedWidth;
    rememberedWidth = std::max(rememberedWidth, columnMinimum / scale);

    DUCT_TRY_ASSIGN(candidateGeometry,
                    SolveCandidateGeometry(candidate, paneRegistry, currentGeometry));
    if (!alignColumn) {
        return Result<EditorWorkspaceGeometry>::Ok(std::move(candidateGeometry));
    }

    float resolvedWidth = preferredWidth;

    if (sideColumn->localSplit.has_value()) {
        const auto* splitNode = FindNode(candidate.layout, *sideColumn->localSplit);
        const auto* split = splitNode == nullptr
                                ? nullptr
                                : std::get_if<EditorWorkspaceBinarySplit>(&splitNode->content);
        if (split == nullptr || split->axis != EditorWorkspaceSplitAxis::LeftRight) {
            return SessionError<EditorWorkspaceGeometry>(
                "Local Side column requires a horizontal split");
        }
        const bool columnIsFirst = split->first == sideColumn->root;
        if (!columnIsFirst && split->second != sideColumn->root) {
            return SessionError<EditorWorkspaceGeometry>("Local Side split lost its Side column");
        }
        const auto sibling = columnIsFirst ? split->second : split->first;
        DUCT_TRY_ASSIGN(const auto splitRect,
                        FindNodeGeometryRect(candidateGeometry, *sideColumn->localSplit));
        DUCT_TRY_ASSIGN(const auto siblingContract, FindNodeContract(candidateGeometry, sibling));
        const float available = splitRect.width - candidateGeometry.splitterThickness;
        const float siblingMinimum = AxisMinimum(
            siblingContract, EditorWorkspaceSplitAxis::LeftRight, candidateGeometry.sizeTier);
        const float maximumWidth = available - siblingMinimum;
        if (!std::isfinite(maximumWidth) || maximumWidth < columnMinimum) {
            return SessionError<EditorWorkspaceGeometry>(
                "Local Side column cannot satisfy adjacent minimum widths");
        }
        resolvedWidth = std::min(preferredWidth, maximumWidth);
        const float firstLength = columnIsFirst ? resolvedWidth : available - resolvedWidth;
        DUCT_TRY(SetEditorWorkspaceSplitRatio(candidate.layout, *sideColumn->localSplit,
                                              firstLength / available));
    } else {
        DUCT_TRY_ASSIGN(const auto columnRect,
                        FindNodeGeometryRect(candidateGeometry, sideColumn->root));
        resolvedWidth = columnRect.width;
        if (!std::isfinite(resolvedWidth) || resolvedWidth < columnMinimum) {
            return SessionError<EditorWorkspaceGeometry>(
                "Outer Side column cannot satisfy its minimum width");
        }
    }

    return SolveCandidateGeometry(candidate, paneRegistry, currentGeometry);
}

[[nodiscard]] auto SolveDockCandidate(
    EditorWorkspaceAcceptedState& candidate, const FrozenEditorPaneRegistry& paneRegistry,
    const EditorWorkspaceGeometry& currentGeometry, const EditorPaneStableKey& anchorPane,
    bool alignSideColumn = false,
    const EditorWorkspaceEqualPaneSplit* equalSplit = nullptr)
    -> Result<EditorWorkspaceGeometry> {
    DUCT_TRY_ASSIGN(auto geometry,
                    PrepareSideColumn(candidate, paneRegistry, currentGeometry, anchorPane,
                                      alignSideColumn));
    if (equalSplit == nullptr) {
        return Result<EditorWorkspaceGeometry>::Ok(std::move(geometry));
    }
    DUCT_TRY_ASSIGN(const auto incomingGroup, FindMovedGroup(candidate.layout, anchorPane));
    return PreserveEqualSplit(candidate, paneRegistry, currentGeometry, std::move(geometry),
                              incomingGroup, *equalSplit);
}

[[nodiscard]] auto SetLocalSideWidth(EditorWorkspaceAcceptedState& candidate,
                                     const FrozenEditorPaneRegistry& paneRegistry,
                                     const EditorWorkspaceGeometry& referenceGeometry,
                                     const WorkspaceSideColumn& column, float desiredWidth)
    -> Result<float> {
    if (!column.localSplit.has_value() || !std::isfinite(desiredWidth) || desiredWidth <= 0.0F) {
        return SessionError<float>("Local Side resize requires a finite positive width");
    }
    DUCT_TRY_ASSIGN(auto geometry,
                    SolveCandidateGeometry(candidate, paneRegistry, referenceGeometry));
    const auto* splitNode = FindNode(candidate.layout, *column.localSplit);
    const auto* split = splitNode == nullptr
                            ? nullptr
                            : std::get_if<EditorWorkspaceBinarySplit>(&splitNode->content);
    if (split == nullptr || split->axis != EditorWorkspaceSplitAxis::LeftRight) {
        return SessionError<float>("Local Side resize requires a horizontal boundary");
    }
    const bool columnIsFirst = split->first == column.root;
    if (!columnIsFirst && split->second != column.root) {
        return SessionError<float>("Local Side resize lost its Side column");
    }
    const auto sibling = columnIsFirst ? split->second : split->first;
    DUCT_TRY_ASSIGN(const auto splitRect,
                    FindNodeGeometryRect(geometry, *column.localSplit));
    DUCT_TRY_ASSIGN(const auto columnContract, FindNodeContract(geometry, column.root));
    DUCT_TRY_ASSIGN(const auto siblingContract, FindNodeContract(geometry, sibling));
    const float available = splitRect.width - geometry.splitterThickness;
    const float minimum =
        AxisMinimum(columnContract, EditorWorkspaceSplitAxis::LeftRight, geometry.sizeTier);
    const float siblingMinimum =
        AxisMinimum(siblingContract, EditorWorkspaceSplitAxis::LeftRight, geometry.sizeTier);
    const float maximum = available - siblingMinimum;
    if (!std::isfinite(available) || maximum < minimum) {
        return SessionError<float>("Local Side resize cannot satisfy adjacent minimum widths");
    }
    const float width = std::clamp(desiredWidth, minimum, maximum);
    const float firstWidth = columnIsFirst ? width : available - width;
    DUCT_TRY(SetEditorWorkspaceSplitRatio(candidate.layout, *column.localSplit,
                                          firstWidth / available));
    return Result<float>::Ok(width);
}

[[nodiscard]] auto SideExtentRange(const EditorWorkspaceGeometry& geometry, SceneDockEdge edge)
    -> const EditorWorkspaceShellExtentRange* {
    if (edge == SceneDockEdge::Left && geometry.shellExtentRanges.leftSideWidth.has_value()) {
        return &*geometry.shellExtentRanges.leftSideWidth;
    }
    if (edge == SceneDockEdge::Right && geometry.shellExtentRanges.rightSideWidth.has_value()) {
        return &*geometry.shellExtentRanges.rightSideWidth;
    }
    return nullptr;
}

[[nodiscard]] auto OuterSideWidth(const EditorWorkspaceGeometry& geometry, SceneDockEdge edge)
    -> Result<float> {
    const auto* rect = edge == SceneDockEdge::Left
                           ? (geometry.scopes.leftSide.has_value() ? &*geometry.scopes.leftSide
                                                                  : nullptr)
                           : (geometry.scopes.rightSide.has_value() ? &*geometry.scopes.rightSide
                                                                   : nullptr);
    if (rect == nullptr || !std::isfinite(rect->width) || rect->width <= 0.0F) {
        return SessionError<float>("Workspace resize requires an existing Outer Side");
    }
    return Result<float>::Ok(rect->width);
}

[[nodiscard]] auto SideDelta(SceneDockEdge edge, float deltaX) -> Result<float> {
    if (!std::isfinite(deltaX)) {
        return SessionError<float>("Workspace resize produced a non-finite pointer delta");
    }
    if (edge == SceneDockEdge::Left) {
        return Result<float>::Ok(deltaX);
    }
    if (edge == SceneDockEdge::Right) {
        return Result<float>::Ok(-deltaX);
    }
    return SessionError<float>("Workspace Side resize requires a horizontal edge");
}

[[nodiscard]] auto FinalizeEdgeDock(EditorWorkspaceAcceptedState candidate,
                                    const FrozenEditorPaneRegistry& paneRegistry,
                                    const EditorWorkspaceGeometry& currentGeometry,
                                    const EditorPaneStableKey& movingPane,
                                    SceneDockEdgeTarget edgeTarget)
    -> Result<PreparedPaneDockSplit> {
    const SceneDockTarget target{edgeTarget};

    DUCT_TRY(FinalizeWorkspaceCommand(candidate, paneRegistry));
    DUCT_TRY_ASSIGN(auto candidateGeometry,
                    SolveDockCandidate(candidate, paneRegistry, currentGeometry, movingPane, true));
    DUCT_TRY_ASSIGN(auto incomingGroup, FindMovedGroup(candidate.layout, movingPane));
    DUCT_TRY_ASSIGN(auto preview, ResolveWorkspaceDockPreviewGeometry(
                                      candidate.layout, candidateGeometry, incomingGroup));
    if (edgeTarget.scope == SceneDockScope::Outer &&
        (edgeTarget.edge == SceneDockEdge::Left || edgeTarget.edge == SceneDockEdge::Right) &&
        candidateGeometry.scopes.bottomStrip.has_value()) {
        preview.bottomStripRect = candidateGeometry.scopes.bottomStrip;
    }
    return Result<PreparedPaneDockSplit>::Ok({
        .candidate = std::move(candidate),
        .target = target,
        .preview = std::move(preview),
    });
}

[[nodiscard]] auto SourceIsInOuter(const EditorWorkspaceAcceptedState& accepted,
                                   EditorWorkspaceNodeId sourceGroup, SceneDockEdge edge)
    -> Result<bool> {
    const auto* root = DockOuterRoot(accepted.anchors, edge);
    if (root == nullptr) {
        return SessionError<bool>("Outer dock edge is invalid");
    }
    if (!root->has_value()) {
        return Result<bool>::Ok(false);
    }
    return EditorWorkspaceSubtreeContainsNode(accepted.layout, **root, sourceGroup);
}

[[nodiscard]] auto
PrepareTabPaneSplit(const EditorWorkspaceAcceptedState& accepted,
                    const FrozenEditorPaneRegistry& paneRegistry,
                    const EditorWorkspaceGeometry& geometry, EditorWorkspaceNodeId sourceGroup,
                    const EditorPaneStableKey& pane, const SceneDockTarget& target)
    -> Result<PreparedPaneDockSplit> {
    const auto* paneTarget = std::get_if<SceneDockPaneTarget>(&target);
    if (paneTarget == nullptr || paneTarget->placement == SceneDockPlacement::Tab) {
        return SessionError<PreparedPaneDockSplit>(
            "Pane split requires a directional pane-leaf target");
    }
    const std::array movingPanes{pane};
    DUCT_TRY(EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                     {.movingPanes = movingPanes, .target = target}));
    DUCT_TRY_ASSIGN(auto plan,
                    ResolveWorkspaceEqualPaneSplit(accepted.layout, geometry, paneRegistry, pane,
                                                   paneTarget->paneGroup, paneTarget->placement));

    EditorWorkspaceAcceptedState candidate = accepted;
    auto applied = SplitEditorWorkspacePaneTab(candidate.layout, sourceGroup, pane, plan.leafTarget,
                                               plan.axis, plan.leafPlacement, plan.firstChildRatio);
    if (applied.IsErr()) {
        return Result<PreparedPaneDockSplit>::Err(std::move(applied).TakeError());
    }
    ReplaceContainerRoot(candidate.anchors, paneTarget->paneGroup, applied.Unwrap().split);
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, paneRegistry));
    DUCT_TRY_ASSIGN(auto candidateGeometry,
                    SolveDockCandidate(candidate, paneRegistry, geometry, pane, false, &plan));
    DUCT_TRY_ASSIGN(auto incomingGroup, FindMovedGroup(candidate.layout, pane));
    DUCT_TRY_ASSIGN(auto preview, ResolveWorkspaceDockPreviewGeometry(
                                      candidate.layout, candidateGeometry, incomingGroup));
    return Result<PreparedPaneDockSplit>::Ok({
        .candidate = std::move(candidate),
        .target = target,
        .preview = std::move(preview),
    });
}

// Dock target geometry has no measured tab rectangles, so this normalized center-slot rule is
// deliberately separate from DuctPaneTabStrip insertion resolution.
[[nodiscard]] auto ResolveTabInsertIndex(const EditorWorkspaceLogicalRect& hitRect,
                                         EditorWorkspaceLogicalPoint pointer, std::size_t tabCount)
    -> std::size_t {
    if (tabCount == 0U || hitRect.width <= 0.0F) {
        return 0U;
    }
    const float t = std::clamp((pointer.x - hitRect.x) / hitRect.width, 0.0F, 1.0F);
    const auto slotCount = static_cast<float>(tabCount + 1U);
    auto index = static_cast<std::size_t>(t * slotCount);
    if (index > tabCount) {
        index = tabCount;
    }
    return index;
}

struct PreparedPaneTabInsertState {
    EditorWorkspaceAcceptedState candidate;
    EditorWorkspaceNodeId destinationPaneGroup;
    std::size_t destinationIndex = 0;
};

[[nodiscard]] auto PrepareTabInsert(const EditorWorkspaceAcceptedState& accepted,
                                    const FrozenEditorPaneRegistry& paneRegistry,
                                    const EditorWorkspaceGeometry& geometry,
                                    EditorWorkspaceNodeId sourceGroup,
                                    EditorWorkspaceNodeId destinationGroup,
                                    const EditorPaneStableKey& pane, std::size_t destinationIndex)
    -> Result<PreparedPaneTabInsertState> {
    if (sourceGroup == destinationGroup) {
        return SessionError<PreparedPaneTabInsertState>(
            "Pane tab insert requires a different destination group");
    }
    const std::array movingPanes{pane};
    const SceneDockTarget target{SceneDockPaneTarget{
        .paneGroup = destinationGroup,
        .placement = SceneDockPlacement::Tab,
    }};
    DUCT_TRY(EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                     {.movingPanes = movingPanes, .target = target}));
    EditorWorkspaceAcceptedState candidate = accepted;
    DUCT_TRY(TransferEditorWorkspacePaneTab(candidate.layout, sourceGroup, destinationGroup, pane,
                                            destinationIndex));
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, paneRegistry));
    DUCT_TRY_ASSIGN(auto candidateGeometry,
                    SolveDockCandidate(candidate, paneRegistry, geometry, pane));
    (void)candidateGeometry;
    return Result<PreparedPaneTabInsertState>::Ok({
        .candidate = std::move(candidate),
        .destinationPaneGroup = destinationGroup,
        .destinationIndex = destinationIndex,
    });
}

[[nodiscard]] auto CollectGroupTabs(const EditorWorkspaceLayout& layout,
                                    EditorWorkspaceNodeId paneGroup)
    -> Result<std::vector<EditorPaneStableKey>> {
    const auto* node = FindNode(layout, paneGroup);
    const auto* group =
        node == nullptr ? nullptr : std::get_if<EditorWorkspacePaneGroup>(&node->content);
    if (group == nullptr || group->tabs.size() < 2U) {
        return SessionError<std::vector<EditorPaneStableKey>>(
            "Pane group drag requires a group with two or more tabs");
    }
    return Result<std::vector<EditorPaneStableKey>>::Ok(group->tabs);
}

struct PreparedPaneGroupInsertState {
    EditorWorkspaceAcceptedState candidate;
    EditorWorkspaceNodeId destinationPaneGroup;
    std::size_t destinationIndex = 0;
};

[[nodiscard]] auto
PrepareGroupInsert(const EditorWorkspaceAcceptedState& accepted,
                   const FrozenEditorPaneRegistry& paneRegistry,
                   const EditorWorkspaceGeometry& geometry, EditorWorkspaceNodeId sourceGroup,
                   EditorWorkspaceNodeId destinationGroup, std::size_t destinationIndex)
    -> Result<PreparedPaneGroupInsertState> {
    if (sourceGroup == destinationGroup) {
        return SessionError<PreparedPaneGroupInsertState>(
            "Pane group insert requires a different destination group");
    }
    DUCT_TRY_ASSIGN(auto movingPanes, CollectGroupTabs(accepted.layout, sourceGroup));
    const SceneDockTarget target{SceneDockPaneTarget{
        .paneGroup = destinationGroup,
        .placement = SceneDockPlacement::Tab,
    }};
    DUCT_TRY(EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                     {.movingPanes = movingPanes, .target = target}));
    EditorWorkspaceAcceptedState candidate = accepted;
    DUCT_TRY(MergeEditorWorkspacePaneGroups(candidate.layout, sourceGroup, destinationGroup,
                                            destinationIndex));
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, paneRegistry));
    DUCT_TRY_ASSIGN(auto candidateGeometry,
                    SolveDockCandidate(candidate, paneRegistry, geometry, movingPanes.front()));
    (void)candidateGeometry;
    return Result<PreparedPaneGroupInsertState>::Ok({
        .candidate = std::move(candidate),
        .destinationPaneGroup = destinationGroup,
        .destinationIndex = destinationIndex,
    });
}

[[nodiscard]] auto PrepareGroupPaneSplit(const EditorWorkspaceAcceptedState& accepted,
                                         const FrozenEditorPaneRegistry& paneRegistry,
                                         const EditorWorkspaceGeometry& geometry,
                                         EditorWorkspaceNodeId sourceGroup,
                                         std::span<const EditorPaneStableKey> movingPanes,
                                         const SceneDockTarget& target)
    -> Result<PreparedPaneDockSplit> {
    const auto* paneTarget = std::get_if<SceneDockPaneTarget>(&target);
    if (paneTarget == nullptr || paneTarget->placement == SceneDockPlacement::Tab) {
        return SessionError<PreparedPaneDockSplit>(
            "Pane group split requires a directional pane-leaf target");
    }
    if (movingPanes.empty()) {
        return SessionError<PreparedPaneDockSplit>(
            "Pane group split requires at least one moving Pane");
    }
    DUCT_TRY(EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                     {.movingPanes = movingPanes, .target = target}));
    const auto& movingPane = movingPanes.front();
    DUCT_TRY_ASSIGN(auto plan, ResolveWorkspaceEqualPaneSplit(
                                   accepted.layout, geometry, paneRegistry, movingPane,
                                   paneTarget->paneGroup, paneTarget->placement, true));
    EditorWorkspaceAcceptedState candidate = accepted;
    auto applied =
        SplitEditorWorkspacePaneGroup(candidate.layout, sourceGroup, plan.leafTarget, plan.axis,
                                      plan.leafPlacement, plan.firstChildRatio);
    if (applied.IsErr()) {
        return Result<PreparedPaneDockSplit>::Err(std::move(applied).TakeError());
    }
    const auto appliedSplit = std::move(applied).Unwrap();
    DUCT_TRY(ApplyPaneSplitRootChanges(candidate.anchors, appliedSplit));
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, paneRegistry));
    DUCT_TRY_ASSIGN(auto candidateGeometry,
                    SolveDockCandidate(candidate, paneRegistry, geometry, movingPane, false,
                                       &plan));
    DUCT_TRY_ASSIGN(auto incomingGroup, FindMovedGroup(candidate.layout, movingPanes.front()));
    DUCT_TRY_ASSIGN(auto preview, ResolveWorkspaceDockPreviewGeometry(
                                      candidate.layout, candidateGeometry, incomingGroup));
    return Result<PreparedPaneDockSplit>::Ok({
        .candidate = std::move(candidate),
        .target = target,
        .preview = std::move(preview),
    });
}

[[nodiscard]] auto
PrepareTabEdgeDock(const EditorWorkspaceAcceptedState& accepted,
                   const FrozenEditorPaneRegistry& paneRegistry,
                   const EditorWorkspaceGeometry& geometry, EditorWorkspaceNodeId sourceGroup,
                   const EditorPaneStableKey& pane, SceneDockEdgeTarget edgeTarget)
    -> Result<PreparedPaneDockSplit> {
    const SceneDockTarget target{edgeTarget};
    const std::array movingPanes{pane};
    DUCT_TRY(EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                     {.movingPanes = movingPanes, .target = target}));

    if (edgeTarget.scope == SceneDockScope::Outer) {
        DUCT_TRY_ASSIGN(const bool alreadyInOuter,
                        SourceIsInOuter(accepted, sourceGroup, edgeTarget.edge));
        if (alreadyInOuter) {
            return SessionError<PreparedPaneDockSplit>(
                "Outer dock target cannot move a Pane inside its current container");
        }
        const auto* outerRoot = DockOuterRoot(accepted.anchors, edgeTarget.edge);
        if (outerRoot == nullptr) {
            return SessionError<PreparedPaneDockSplit>("Outer dock edge is invalid");
        }
        if (!outerRoot->has_value()) {
            EditorWorkspaceAcceptedState candidate = accepted;
            DUCT_TRY_ASSIGN(auto extracted,
                            ExtractEditorWorkspacePaneTab(candidate.layout, sourceGroup, pane));
            DUCT_TRY(ApplyOuterDock(candidate, edgeTarget.edge, extracted));
            return FinalizeEdgeDock(std::move(candidate), paneRegistry, geometry, pane, edgeTarget);
        }
    }

    DUCT_TRY_ASSIGN(auto split, ResolveWorkspaceEdgeSplit({
                                    .paneRegistry = paneRegistry,
                                    .anchors = accepted.anchors,
                                    .geometry = geometry,
                                    .sourceGroup = sourceGroup,
                                    .movingPane = pane,
                                    .target = edgeTarget,
                                }));
    const auto placement = DockPlacement(target);
    if (!placement.has_value()) {
        return SessionError<PreparedPaneDockSplit>("Edge dock placement is invalid");
    }
    DUCT_TRY_ASSIGN(auto splitPlacement, SplitPlacement(*placement));
    EditorWorkspaceAcceptedState candidate = accepted;
    DUCT_TRY_ASSIGN(auto applied, SplitEditorWorkspacePaneTab(
                                      candidate.layout, sourceGroup, pane, split.targetNode,
                                      split.axis, splitPlacement, split.firstChildRatio));
    if (edgeTarget.scope == SceneDockScope::Local) {
        DUCT_TRY(AdoptLocalSplit(candidate, applied.split));
    } else {
        DUCT_TRY(ApplyOuterDock(candidate, edgeTarget.edge, applied.split));
    }
    return FinalizeEdgeDock(std::move(candidate), paneRegistry, geometry, pane, edgeTarget);
}

[[nodiscard]] auto PrepareGroupEdgeDock(const EditorWorkspaceAcceptedState& accepted,
                                        const FrozenEditorPaneRegistry& paneRegistry,
                                        const EditorWorkspaceGeometry& geometry,
                                        EditorWorkspaceNodeId sourceGroup,
                                        std::span<const EditorPaneStableKey> movingPanes,
                                        SceneDockEdgeTarget edgeTarget)
    -> Result<PreparedPaneDockSplit> {
    if (movingPanes.empty()) {
        return SessionError<PreparedPaneDockSplit>("Viewport split requires moving panes");
    }
    const SceneDockTarget target{edgeTarget};
    DUCT_TRY(EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                     {.movingPanes = movingPanes, .target = target}));

    if (edgeTarget.scope == SceneDockScope::Outer) {
        DUCT_TRY_ASSIGN(const bool alreadyInOuter,
                        SourceIsInOuter(accepted, sourceGroup, edgeTarget.edge));
        if (alreadyInOuter) {
            return SessionError<PreparedPaneDockSplit>(
                "Outer dock target cannot move a Pane group inside its current container");
        }
        const auto* outerRoot = DockOuterRoot(accepted.anchors, edgeTarget.edge);
        if (outerRoot == nullptr) {
            return SessionError<PreparedPaneDockSplit>("Outer dock edge is invalid");
        }
        if (!outerRoot->has_value()) {
            EditorWorkspaceAcceptedState candidate = accepted;
            DUCT_TRY_ASSIGN(auto extracted,
                            ExtractEditorWorkspacePaneGroup(candidate.layout, sourceGroup));
            DUCT_TRY(ApplyOuterDock(candidate, edgeTarget.edge, extracted));
            return FinalizeEdgeDock(std::move(candidate), paneRegistry, geometry,
                                    movingPanes.front(), edgeTarget);
        }
    }

    DUCT_TRY_ASSIGN(auto split, ResolveWorkspaceEdgeSplit({
                                    .paneRegistry = paneRegistry,
                                    .anchors = accepted.anchors,
                                    .geometry = geometry,
                                    .sourceGroup = sourceGroup,
                                    .movingPane = movingPanes.front(),
                                    .target = edgeTarget,
                                    .moveEntireGroup = true,
                                }));
    const auto placement = DockPlacement(target);
    if (!placement.has_value()) {
        return SessionError<PreparedPaneDockSplit>("Edge dock placement is invalid");
    }
    DUCT_TRY_ASSIGN(auto splitPlacement, SplitPlacement(*placement));
    EditorWorkspaceAcceptedState candidate = accepted;
    DUCT_TRY_ASSIGN(auto applied, SplitEditorWorkspacePaneGroup(
                                      candidate.layout, sourceGroup, split.targetNode, split.axis,
                                      splitPlacement, split.firstChildRatio));
    DUCT_TRY(ApplyPaneSplitRootChanges(candidate.anchors, applied));
    if (edgeTarget.scope == SceneDockScope::Local) {
        DUCT_TRY(AdoptLocalSplit(candidate, applied.split));
    } else {
        DUCT_TRY(ApplyOuterDock(candidate, edgeTarget.edge, applied.split));
    }
    return FinalizeEdgeDock(std::move(candidate), paneRegistry, geometry, movingPanes.front(),
                            edgeTarget);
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

void RemapOptionalRoot(std::optional<EditorWorkspaceNodeId>& root,
                       const EditorWorkspaceNodeRemap& remap) {
    if (!root.has_value()) {
        return;
    }
    auto resolved = remap.Resolve(*root);
    root = resolved.IsOk() ? std::optional{resolved.Unwrap()} : std::nullopt;
}

[[nodiscard]] auto RemapAcceptedReferences(EditorWorkspaceAcceptedState& candidate,
                                           const EditorWorkspaceNodeRemap& remap) -> Result<void> {
    DUCT_TRY_ASSIGN(candidate.anchors.viewportLeaf,
                    RemapRequiredNode(remap, candidate.anchors.viewportLeaf, "viewport anchor"));
    DUCT_TRY_ASSIGN(
        candidate.anchors.mainWorkAreaRoot,
        RemapRequiredNode(remap, candidate.anchors.mainWorkAreaRoot, "main work area anchor"));
    RemapOptionalRoot(candidate.anchors.bottomStrip.root, remap);
    RemapOptionalRoot(candidate.anchors.leftSideRoot, remap);
    RemapOptionalRoot(candidate.anchors.rightSideRoot, remap);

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
                    } else if constexpr (std::is_same_v<Candidate,
                                                        EditorWorkspaceSplitRecoveryCandidate>) {
                        auto remapped = remap.Resolve(typedCandidate.targetNode);
                        if (remapped.IsErr()) {
                            return false;
                        }
                        typedCandidate.targetNode = remapped.Unwrap();
                        return FindNode(candidate.layout, typedCandidate.targetNode) != nullptr;
                    } else {
                        return true;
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

[[nodiscard]] auto FinalizeWorkspaceCommand(EditorWorkspaceAcceptedState& candidate,
                                            const FrozenEditorPaneRegistry& paneRegistry)
    -> Result<void> {
    const auto roots = SceneWorkspaceProductRoots(candidate.anchors);
    DUCT_TRY_ASSIGN(auto remap, NormalizeEditorWorkspaceLayout(candidate.layout, roots));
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

[[nodiscard]] constexpr auto HasCapability(EditorPaneCapabilities capabilities,
                                           EditorPaneCapabilities required) noexcept -> bool {
    return (static_cast<std::uint8_t>(capabilities) & static_cast<std::uint8_t>(required)) != 0U;
}

struct VisiblePaneLocation {
    EditorWorkspaceNodeId paneGroup;
    std::optional<std::size_t> floatingRootIndex;
};

[[nodiscard]] auto FindVisiblePaneLocation(const EditorWorkspaceLayout& layout,
                                           const EditorPaneStableKey& pane)
    -> Result<VisiblePaneLocation>;
[[nodiscard]] auto ValidateCommandGeometry(const EditorWorkspaceAcceptedState& candidate,
                                           const FrozenEditorPaneRegistry& paneRegistry,
                                           const EditorWorkspaceGeometry& geometry,
                                           EditorWorkspaceSizeTier sizeTier) -> Result<void>;

[[nodiscard]] auto ApplyBottomStripCollapsed(EditorWorkspaceAcceptedState candidate,
                                             const FrozenEditorPaneRegistry& paneRegistry,
                                             const EditorWorkspaceGeometry& geometry,
                                             bool collapsed,
                                             const std::optional<EditorPaneStableKey>& activatePane,
                                             EditorWorkspaceSizeTier sizeTier)
    -> Result<EditorWorkspaceAcceptedState> {
    if (!candidate.anchors.bottomStrip.root.has_value()) {
        return SessionError<EditorWorkspaceAcceptedState>(
            "Bottom Strip collapse requires a visible Bottom Strip");
    }
    auto& strip = candidate.anchors.bottomStrip;
    const float scale = geometry.uiScale.Value();
    if (collapsed && !strip.collapsed) {
        if (!geometry.scopes.bottomStrip.has_value()) {
            return SessionError<EditorWorkspaceAcceptedState>(
                "Bottom Strip collapse requires solved Bottom Strip geometry");
        }
        const float remembered = geometry.scopes.bottomStrip->height / scale;
        if (!std::isfinite(remembered) || remembered <= 0.0F) {
            return SessionError<EditorWorkspaceAcceptedState>(
                "Bottom Strip collapse requires a positive remembered height");
        }
        strip.rememberedHeight = remembered;
        strip.collapsed = true;
    } else if (!collapsed && strip.collapsed) {
        if (!std::isfinite(strip.rememberedHeight) || strip.rememberedHeight <= 0.0F) {
            return SessionError<EditorWorkspaceAcceptedState>(
                "Bottom Strip expand requires a positive remembered height");
        }
        strip.collapsed = false;
    }

    if (activatePane.has_value()) {
        DUCT_TRY_ASSIGN(auto location, FindVisiblePaneLocation(candidate.layout, *activatePane));
        DUCT_TRY_ASSIGN(const auto inStrip, EditorWorkspaceSubtreeContainsNode(
                                                candidate.layout, *strip.root, location.paneGroup));
        if (!inStrip) {
            return SessionError<EditorWorkspaceAcceptedState>(
                "Bottom Strip expand can only activate a Pane in the Bottom Strip");
        }
        DUCT_TRY(
            ActivateEditorWorkspacePaneTab(candidate.layout, location.paneGroup, *activatePane));
    }

    DUCT_TRY(FinalizeWorkspaceCommand(candidate, paneRegistry));
    DUCT_TRY(ValidateCommandGeometry(candidate, paneRegistry, geometry, sizeTier));
    return Result<EditorWorkspaceAcceptedState>::Ok(std::move(candidate));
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
        DUCT_TRY_ASSIGN(auto contains, EditorWorkspaceSubtreeContainsNode(
                                           layout, layout.floatingRoots[index].root, paneGroup));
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
    -> std::optional<SceneDockPlacement> {
    if (!IsSplitAxis(axis) || !IsSplitPlacement(placement)) {
        return std::nullopt;
    }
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
    if (!placement.has_value()) {
        return SessionError<SceneDockTarget>("Workspace Split recovery identity is invalid");
    }
    const auto* node = FindNode(accepted.layout, recovery.targetNode);
    if (node == nullptr) {
        return SessionError<SceneDockTarget>("Workspace Split recovery target no longer exists");
    }
    if (std::holds_alternative<EditorWorkspacePaneGroup>(node->content)) {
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
        return SessionError<SceneDockTarget>(
            "Workspace viewport recovery only accepts Left, Right, or Bottom");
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
                        .viewportSizeContract = geometry.viewportSizeContract,
                        .splitterThickness = geometry.splitterThickness,
                        .uiScale = geometry.uiScale,
                        .sizeTier = sizeTier,
                        .paneTabHeight = geometry.paneTabHeight,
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
    const SceneDockTarget target = SceneDockPaneTarget{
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
                          const FrozenEditorPaneRegistry& paneRegistry,
                          const EditorWorkspaceGeometry& geometry, EditorWorkspaceSizeTier sizeTier)
    -> Result<EditorWorkspaceAcceptedState> {
    const std::array movingPanes{pane};
    DUCT_TRY(EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                     {.movingPanes = movingPanes, .target = target}));
    const auto placement = DockPlacement(target);
    if (!placement.has_value()) {
        return SessionError<EditorWorkspaceAcceptedState>(
            "Workspace recovery placement is invalid");
    }
    const auto* paneTarget = std::get_if<SceneDockPaneTarget>(&target);
    if (paneTarget == nullptr) {
        return SessionError<EditorWorkspaceAcceptedState>(
            "Workspace recovery split requires a Pane target");
    }
    DUCT_TRY_ASSIGN(auto split, ResolveWorkspaceDetachedSplit(geometry, paneRegistry, pane,
                                                              paneTarget->paneGroup, *placement));
    DUCT_TRY_ASSIGN(auto splitPlacement, SplitPlacement(*placement));
    EditorWorkspaceAcceptedState candidate = accepted;
    RemoveHiddenPane(candidate, hiddenPaneIndex);
    DUCT_TRY_ASSIGN(auto applied,
                    SplitEditorWorkspacePane(candidate.layout, pane, split.targetNode, split.axis,
                                             splitPlacement, split.firstChildRatio));
    ReplaceContainerRoot(candidate.anchors, split.targetNode, applied.split);
    return FinalizeShowCandidate(std::move(candidate), paneRegistry, geometry, sizeTier);
}

[[nodiscard]] auto PrepareContainerShowCandidate(
    const EditorWorkspaceAcceptedState& accepted, std::size_t hiddenPaneIndex,
    const EditorPaneStableKey& pane, EditorWorkspaceContainer container,
    const FrozenEditorPaneRegistry& paneRegistry, const EditorWorkspaceGeometry& geometry,
    EditorWorkspaceSizeTier sizeTier) -> Result<EditorWorkspaceAcceptedState> {
    DUCT_TRY_ASSIGN(auto descriptor, paneRegistry.Find(pane));
    if (!IsWorkspaceContainer(container)) {
        return SessionError<EditorWorkspaceAcceptedState>(
            "Workspace Container recovery identity is invalid");
    }
    if ((container == EditorWorkspaceContainer::BottomStrip &&
         descriptor.get().category != EditorPaneCategory::Utility) ||
        container == EditorWorkspaceContainer::MainWorkArea) {
        return SessionError<EditorWorkspaceAcceptedState>(
            "Workspace Container recovery does not accept this Pane category");
    }
    EditorWorkspaceAcceptedState candidate = accepted;
    RemoveHiddenPane(candidate, hiddenPaneIndex);
    DUCT_TRY_ASSIGN(auto root, candidate.layout.nodes.AddNode(
                                   EditorWorkspacePaneGroup{.tabs = {pane}, .activePane = pane}));
    switch (container) {
    case EditorWorkspaceContainer::LeftSide:
        if (candidate.anchors.leftSideRoot.has_value()) {
            return SessionError<EditorWorkspaceAcceptedState>(
                "Workspace left side recovery requires an absent container");
        }
        candidate.anchors.leftSideRoot = root;
        break;
    case EditorWorkspaceContainer::RightSide:
        if (candidate.anchors.rightSideRoot.has_value()) {
            return SessionError<EditorWorkspaceAcceptedState>(
                "Workspace right side recovery requires an absent container");
        }
        candidate.anchors.rightSideRoot = root;
        break;
    case EditorWorkspaceContainer::BottomStrip:
        if (candidate.anchors.bottomStrip.root.has_value()) {
            return SessionError<EditorWorkspaceAcceptedState>(
                "Bottom Strip recovery requires an absent container");
        }
        candidate.anchors.bottomStrip.root = root;
        break;
    case EditorWorkspaceContainer::MainWorkArea:
    default:
        return SessionError<EditorWorkspaceAcceptedState>(
            "Workspace Container recovery identity is invalid");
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
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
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
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return SessionError<void>("Workspace Pane close requires an idle initialized Session");
    }
    DUCT_TRY_ASSIGN(auto descriptor, paneRegistry_->Find(intent.pane));
    if (!HasCapability(descriptor.get().capabilities, EditorPaneCapabilities::Close)) {
        return SessionError<void>("Workspace Pane does not have close capability");
    }
    DUCT_TRY_ASSIGN(auto location, FindVisiblePaneLocation(accepted_.layout, intent.pane));

    EditorWorkspaceAcceptedState candidate = accepted_;
    bool closesBottomStrip = false;
    bool closesLeftSide = false;
    bool closesRightSide = false;
    if (candidate.anchors.bottomStrip.root.has_value()) {
        DUCT_TRY_ASSIGN(auto paneBelongsToBottomStrip,
                        EditorWorkspaceSubtreeContainsNode(candidate.layout,
                                                           *candidate.anchors.bottomStrip.root,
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
                        EditorWorkspaceSubtreeContainsNode(
                            candidate.layout, *candidate.anchors.leftSideRoot, location.paneGroup));
        if (paneBelongsToLeftSide) {
            DUCT_TRY_ASSIGN(auto paneCount,
                            CountPanesInTree(candidate.layout, *candidate.anchors.leftSideRoot));
            closesLeftSide = paneCount == 1U;
        }
    }
    if (candidate.anchors.rightSideRoot.has_value()) {
        DUCT_TRY_ASSIGN(auto paneBelongsToRightSide,
                        EditorWorkspaceSubtreeContainsNode(candidate.layout,
                                                           *candidate.anchors.rightSideRoot,
                                                           location.paneGroup));
        if (paneBelongsToRightSide) {
            DUCT_TRY_ASSIGN(auto paneCount,
                            CountPanesInTree(candidate.layout, *candidate.anchors.rightSideRoot));
            closesRightSide = paneCount == 1U;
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
            });
        }
        if (closesBottomStrip) {
            recovery.candidates.emplace_back(EditorWorkspaceContainerRecoveryCandidate{
                .container = EditorWorkspaceContainer::BottomStrip});
        } else if (closesLeftSide) {
            recovery.candidates.emplace_back(EditorWorkspaceContainerRecoveryCandidate{
                .container = EditorWorkspaceContainer::LeftSide});
        } else if (closesRightSide) {
            recovery.candidates.emplace_back(EditorWorkspaceContainerRecoveryCandidate{
                .container = EditorWorkspaceContainer::RightSide});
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
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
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
                    if constexpr (std::is_same_v<Recovery, EditorWorkspaceTabRecoveryCandidate>) {
                        EditorWorkspaceAcceptedState candidate = accepted_;
                        RemoveHiddenPane(candidate, *hiddenPaneIndex);
                        const SceneDockTarget target = SceneDockPaneTarget{
                            .paneGroup = typedRecovery.paneGroup,
                            .placement = SceneDockPlacement::Tab,
                        };
                        DUCT_TRY(EvaluateSceneDockPolicy(
                            accepted_.layout, accepted_.anchors, *paneRegistry_,
                            {.movingPanes = movingPanes, .target = target}));
                        DUCT_TRY(InsertEditorWorkspacePaneTab(candidate.layout,
                                                              typedRecovery.paneGroup, intent.pane,
                                                              typedRecovery.tabIndex));
                        return FinalizeShowCandidate(std::move(candidate), *paneRegistry_, geometry,
                                                     intent.sizeTier);
                    } else if constexpr (std::is_same_v<Recovery,
                                                        EditorWorkspaceSplitRecoveryCandidate>) {
                        EditorWorkspaceAcceptedState candidate = accepted_;
                        RemoveHiddenPane(candidate, *hiddenPaneIndex);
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
                        ReplaceContainerRoot(candidate.anchors, typedRecovery.targetNode,
                                             applied.split);
                        return FinalizeShowCandidate(std::move(candidate), *paneRegistry_, geometry,
                                                     intent.sizeTier);
                    } else {
                        return PrepareContainerShowCandidate(
                            accepted_, *hiddenPaneIndex, intent.pane, typedRecovery.container,
                            *paneRegistry_, geometry, intent.sizeTier);
                    }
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
            const SceneDockTarget target = SceneDockPaneTarget{
                .paneGroup = counterpartLocation.Unwrap().paneGroup,
                .placement = isHierarchy ? SceneDockPlacement::Top : SceneDockPlacement::Bottom,
            };
            auto prepared =
                PrepareSplitShowCandidate(accepted_, *hiddenPaneIndex, intent.pane, target,
                                          *paneRegistry_, geometry, intent.sizeTier);
            if (prepared.IsOk()) {
                return AcceptCandidate(std::move(prepared).Unwrap());
            }
        }
    }

    if (descriptor.get().category == EditorPaneCategory::Utility &&
        accepted_.anchors.bottomStrip.root.has_value()) {
        auto targetGroup =
            FindFirstPaneGroupInTree(accepted_.layout, *accepted_.anchors.bottomStrip.root);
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

    if (descriptor.get().category == EditorPaneCategory::Panel &&
        accepted_.anchors.rightSideRoot.has_value()) {
        auto targetGroup =
            FindFirstPaneGroupInTree(accepted_.layout, *accepted_.anchors.rightSideRoot);
        if (targetGroup.IsOk()) {
            const auto* targetNode = FindNode(accepted_.layout, targetGroup.Unwrap());
            const auto& target = std::get<EditorWorkspacePaneGroup>(targetNode->content);
            auto prepared = PrepareTabShowCandidate(accepted_, *hiddenPaneIndex, intent.pane,
                                                    targetGroup.Unwrap(), target.tabs.size(),
                                                    *paneRegistry_, geometry, intent.sizeTier);
            if (prepared.IsOk()) {
                return AcceptCandidate(std::move(prepared).Unwrap());
            }
        }
    }

    const auto container = descriptor.get().category == EditorPaneCategory::Utility
                               ? EditorWorkspaceContainer::BottomStrip
                               : EditorWorkspaceContainer::RightSide;
    auto prepared =
        PrepareContainerShowCandidate(accepted_, *hiddenPaneIndex, intent.pane, container,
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
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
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

auto EditorWorkspaceSession::PressResize(const EditorPressWorkspaceResizeIntent& intent,
                                         const EditorWorkspaceGeometry& geometry) -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return SessionError<void>("Workspace resize press is based on stale geometry");
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr ||
        !PointIsFinite(intent.pointer)) {
        return SessionError<void>("Workspace resize press requires an idle initialized Session");
    }
    if (const auto* tree = std::get_if<EditorTreeSplitterTarget>(&intent.target)) {
        const auto splitter =
            std::ranges::find(geometry.tree.splitters, tree->splitNode,
                              &EditorWorkspaceSplitterGeometry::splitNodeId);
        if (splitter == geometry.tree.splitters.end()) {
            return SessionError<void>("Workspace resize references an absent tree splitter");
        }
        if (accepted_.anchors.bottomStrip.root.has_value() &&
            accepted_.anchors.bottomStrip.collapsed) {
            DUCT_TRY_ASSIGN(const bool inStrip,
                            EditorWorkspaceSubtreeContainsNode(
                                accepted_.layout, *accepted_.anchors.bottomStrip.root,
                                tree->splitNode));
            if (inStrip) {
                return SessionError<void>(
                    "Bottom Strip splitters are frozen while the strip is collapsed");
            }
        }
    } else if (const auto* shell = std::get_if<EditorShellSplitterTarget>(&intent.target)) {
        if (!IsShellSplitter(shell->splitter) ||
            std::ranges::find(geometry.shellSplitters, shell->splitter,
                              &EditorWorkspaceShellSplitterGeometry::splitter) ==
                geometry.shellSplitters.end()) {
            return SessionError<void>("Workspace resize references an absent shell splitter");
        }
        if (shell->splitter == EditorWorkspaceShellSplitter::BottomStrip &&
            accepted_.anchors.bottomStrip.collapsed) {
            return SessionError<void>("Collapsed Bottom Strip cannot be resized");
        }
    } else {
        return SessionError<void>("Workspace resize target is invalid");
    }
    gesture_ = ResizeGesture{
        .feedback = {.target = intent.target},
        .baseAccepted = accepted_,
        .baseGeometry = geometry,
        .pressPointer = intent.pointer,
        .sizeTier = intent.sizeTier,
    };
    return Result<void>::Ok();
}

auto EditorWorkspaceSession::MoveResize(const EditorMoveWorkspaceResizeIntent& intent)
    -> Result<void> {
    auto* gesture = std::get_if<ResizeGesture>(&gesture_);
    if (gesture == nullptr || intent.acceptedRevision != revision_ ||
        intent.geometryGeneration == 0) {
        CancelWorkspaceGesture();
        return SessionError<void>("Workspace resize move is based on stale state");
    }
    if (!PointIsFinite(intent.pointer) || paneRegistry_ == nullptr) {
        CancelWorkspaceGesture();
        return SessionError<void>("Workspace resize move requires a finite pointer");
    }

    EditorWorkspaceAcceptedState candidate = gesture->baseAccepted;
    const auto& geometry = gesture->baseGeometry;
    const float deltaX = intent.pointer.x - gesture->pressPointer.x;
    const float deltaY = intent.pointer.y - gesture->pressPointer.y;
    if (const auto* tree = std::get_if<EditorTreeSplitterTarget>(&gesture->feedback.target)) {
        DUCT_TRY_ASSIGN(const auto localSide,
                        FindLocalSideBoundary(gesture->baseAccepted, tree->splitNode));
        if (!localSide.has_value()) {
            DUCT_TRY_ASSIGN(auto ratio, ResolveWorkspaceSplitRatio({
                                            .layout = gesture->baseAccepted.layout,
                                            .geometry = geometry,
                                            .splitNode = tree->splitNode,
                                            .pointer = intent.pointer,
                                            .sizeTier = gesture->sizeTier,
                                        }));
            DUCT_TRY(SetEditorWorkspaceSplitRatio(candidate.layout, tree->splitNode, ratio));
        } else {
            DUCT_TRY_ASSIGN(const auto localRect,
                            FindNodeGeometryRect(geometry, localSide->root));
            DUCT_TRY_ASSIGN(const float sideDelta, SideDelta(localSide->edge, deltaX));
            const bool hasOuter = localSide->edge == SceneDockEdge::Left
                                      ? gesture->baseAccepted.anchors.leftSideRoot.has_value()
                                      : gesture->baseAccepted.anchors.rightSideRoot.has_value();
            float desiredWidth = localRect.width + sideDelta;
            if (hasOuter) {
                DUCT_TRY_ASSIGN(const float outerWidth,
                                OuterSideWidth(geometry, localSide->edge));
                desiredWidth = (localRect.width + outerWidth + sideDelta) * 0.5F;
                const auto* range = SideExtentRange(geometry, localSide->edge);
                if (range == nullptr) {
                    return SessionError<void>("Workspace resize lost its Outer Side range");
                }
                desiredWidth = std::clamp(desiredWidth, range->minimum, range->maximum);
            }
            DUCT_TRY(SetSideRememberedWidth(candidate.anchors, localSide->edge,
                                            desiredWidth / geometry.uiScale.Value()));
            DUCT_TRY_ASSIGN(const float resolvedWidth,
                            SetLocalSideWidth(candidate, *paneRegistry_, geometry, *localSide,
                                              desiredWidth));
            DUCT_TRY(SetSideRememberedWidth(candidate.anchors, localSide->edge,
                                            resolvedWidth / geometry.uiScale.Value()));
        }
    } else if (const auto* shell =
                   std::get_if<EditorShellSplitterTarget>(&gesture->feedback.target)) {
        if (shell->splitter == EditorWorkspaceShellSplitter::BottomStrip) {
            if (!geometry.scopes.bottomStrip.has_value()) {
                return SessionError<void>("Workspace resize lost the Bottom Strip");
            }
            const float desiredHeight = geometry.scopes.bottomStrip->height - deltaY;
            if (!std::isfinite(desiredHeight) || desiredHeight <= 0.0F) {
                return SessionError<void>("Bottom Strip resize produced an invalid height");
            }
            if (!geometry.shellExtentRanges.bottomStripHeight.has_value()) {
                return SessionError<void>("Workspace resize lost the Bottom Strip range");
            }
            const auto& range = *geometry.shellExtentRanges.bottomStripHeight;
            candidate.anchors.bottomStrip.rememberedHeight =
                std::clamp(desiredHeight, range.minimum, range.maximum) /
                geometry.uiScale.Value();
        } else {
            const SceneDockEdge edge = shell->splitter == EditorWorkspaceShellSplitter::LeftSide
                                           ? SceneDockEdge::Left
                                           : SceneDockEdge::Right;
            DUCT_TRY_ASSIGN(const float baseWidth, OuterSideWidth(geometry, edge));
            DUCT_TRY_ASSIGN(const float sideDelta, SideDelta(edge, deltaX));
            const auto* range = SideExtentRange(geometry, edge);
            if (range == nullptr) {
                return SessionError<void>("Workspace resize lost its Outer Side range");
            }
            float desiredWidth =
                std::clamp(baseWidth + sideDelta, range->minimum, range->maximum);
            DUCT_TRY(SetSideRememberedWidth(candidate.anchors, edge,
                                            desiredWidth / geometry.uiScale.Value()));
            DUCT_TRY_ASSIGN(const auto localColumns, CollectLocalSideColumns(candidate));
            for (const auto& column : localColumns) {
                if (column.edge == edge) {
                    DUCT_TRY_ASSIGN(desiredWidth,
                                    SetLocalSideWidth(candidate, *paneRegistry_, geometry, column,
                                                      desiredWidth));
                    DUCT_TRY(SetSideRememberedWidth(candidate.anchors, edge,
                                                    desiredWidth /
                                                        geometry.uiScale.Value()));
                }
            }
        }
    } else {
        return SessionError<void>("Workspace resize target is invalid");
    }

    DUCT_TRY(FinalizeWorkspaceCommand(candidate, *paneRegistry_));
    DUCT_TRY_ASSIGN([[maybe_unused]] auto solvedGeometry,
                    SolveCandidateGeometry(candidate, *paneRegistry_, geometry));
    return ApplyResizeCandidate(std::move(candidate));
}

auto EditorWorkspaceSession::ReleaseResize(const EditorReleaseWorkspaceResizeIntent& intent)
    -> Result<void> {
    if (!std::holds_alternative<ResizeGesture>(gesture_) ||
        intent.acceptedRevision != revision_) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    CancelWorkspaceGesture();
    return Result<void>::Ok();
}

auto EditorWorkspaceSession::ResolveDockGestureHit(const EditorWorkspaceLayout& layout,
                                                   const EditorWorkspaceGeometry& geometry,
                                                   EditorWorkspaceLogicalPoint pointer,
                                                   const FrozenEditorPaneRegistry& paneRegistry,
                                                   EditorPaneCategory movingCategory)
    -> std::optional<DockGestureHit> {
    if (PointInRect(geometry.scopes.viewportDockHost, pointer)) {
        return DockGestureHit{ViewportDockGestureHit{}};
    }
    const auto hovered = FindPaneGroupAtPoint(layout, geometry, pointer);
    if (hovered.has_value()) {
        const auto hoveredCategory = PaneGroupCategory(layout, paneRegistry, *hovered);
        if (hoveredCategory.has_value() && *hoveredCategory == movingCategory) {
            return DockGestureHit{PaneLeafDockGestureHit{.paneGroup = *hovered}};
        }
    }
    return std::nullopt;
}

auto EditorWorkspaceSession::PressPaneTab(const EditorPressPaneTabIntent& intent) -> Result<void> {
    if (intent.baseRevision != revision_) {
        return SessionError<void>("Pane Tab press is based on a stale revision");
    }
    if (!PointIsFinite(intent.pointer) || !std::isfinite(intent.dragThreshold) ||
        intent.dragThreshold <= 0.0F) {
        return SessionError<void>("Pane Tab press requires finite pointer and drag threshold");
    }
    if (paneRegistry_ == nullptr || paneRegistry_->Find(intent.pane).IsErr()) {
        return SessionError<void>("Pane Tab press references an unregistered Pane");
    }
    const auto* sourceNode = FindNode(accepted_.layout, intent.sourcePaneGroup);
    const auto* sourceGroup = sourceNode == nullptr
                                  ? nullptr
                                  : std::get_if<EditorWorkspacePaneGroup>(&sourceNode->content);
    if (sourceGroup == nullptr ||
        std::ranges::find(sourceGroup->tabs, intent.pane) == sourceGroup->tabs.end()) {
        return SessionError<void>("Pane Tab press Pane does not belong to its source group");
    }

    CancelWorkspaceGesture();
    gesture_ = PaneTabGesture{
        .feedback =
            {
                .state = EditorWorkspaceGestureState::Pressed,
                .pane = intent.pane,
                .sourcePaneGroup = intent.sourcePaneGroup,
                .pointer = intent.pointer,
            },
        .pressPointer = intent.pointer,
        .dragThreshold = intent.dragThreshold,
        .baseRevision = intent.baseRevision,
    };
    return Result<void>::Ok();
}

auto EditorWorkspaceSession::ResolveTabHostDock(const EditorWorkspaceGeometry& geometry,
                                                const PaneTabGesture& gesture,
                                                EditorWorkspaceLogicalPoint pointer) const
    -> Result<PaneTabProposal> {
    PaneTabProposal proposal{};
    std::vector<SceneDockTarget> approved;
    std::vector<PreparedPaneDockSplit> preparedSplits;
    approved.reserve(kHostDockTargets.size());
    preparedSplits.reserve(kHostDockTargets.size());
    for (const auto& target : kHostDockTargets) {
        const auto edgeTarget = std::get<SceneDockEdgeTarget>(target);
        auto prepared =
            PrepareTabEdgeDock(accepted_, *paneRegistry_, geometry,
                               gesture.feedback.sourcePaneGroup, gesture.feedback.pane, edgeTarget);
        if (prepared.IsErr()) {
            continue;
        }
        auto split = std::move(prepared).Unwrap();
        approved.push_back(split.target);
        preparedSplits.push_back(std::move(split));
    }
    auto resolvedSelection =
        ResolveDockTargetSelection(geometry, kHostDockTargets, approved, pointer);
    if (resolvedSelection.IsErr()) {
        return Result<PaneTabProposal>::Ok(std::move(proposal));
    }
    auto selection = std::move(resolvedSelection).Unwrap();
    proposal.dockTargets = std::move(selection.dockTargets);
    if (!selection.hitTarget.has_value()) {
        return Result<PaneTabProposal>::Ok(std::move(proposal));
    }
    DUCT_TRY_ASSIGN(auto split, TakePreparedDockSplit(
                                    preparedSplits, selection.hitTarget->target,
                                    "Directional Pane Target has no prepared Workspace candidate"));
    proposal.highlightedTarget = split.target;
    proposal.preview = split.preview;
    proposal.preparedAction = PreparedPaneTabAction{PreparedPaneTabSplit{
        .candidate = std::move(split.candidate),
        .target = split.target,
    }};
    return Result<PaneTabProposal>::Ok(std::move(proposal));
}

auto EditorWorkspaceSession::ResolveTabPaneDock(const EditorWorkspaceGeometry& geometry,
                                                const PaneTabGesture& gesture,
                                                EditorWorkspaceNodeId hoveredGroup,
                                                EditorWorkspaceLogicalPoint pointer) const
    -> Result<PaneTabProposal> {
    PaneTabProposal proposal{};
    const auto* hoveredNode = FindNode(accepted_.layout, hoveredGroup);
    const auto* hovered = hoveredNode == nullptr
                              ? nullptr
                              : std::get_if<EditorWorkspacePaneGroup>(&hoveredNode->content);
    if (hovered == nullptr ||
        (hoveredGroup == gesture.feedback.sourcePaneGroup && hovered->tabs.size() <= 1U)) {
        return Result<PaneTabProposal>::Ok(std::move(proposal));
    }

    const auto publishedTargets = PaneLeafTargets(hoveredGroup);
    std::optional<PreparedPaneTabInsertState> preparedInsert;
    std::vector<SceneDockTarget> approved;
    approved.reserve(kPaneLeafSplitPlacements.size() + 1U);
    if (hoveredGroup != gesture.feedback.sourcePaneGroup) {
        const SceneDockTarget tabTarget{SceneDockPaneTarget{
            .paneGroup = hoveredGroup,
            .placement = SceneDockPlacement::Tab,
        }};
        auto resolvedTabTarget = ResolveWorkspaceDockTargets(geometry, publishedTargets);
        if (resolvedTabTarget.IsOk()) {
            const auto targetGeometry = std::ranges::find(
                resolvedTabTarget.Unwrap(), tabTarget,
                &EditorWorkspaceDockTargetGeometry::target);
            if (targetGeometry != resolvedTabTarget.Unwrap().end()) {
                const auto insertion =
                    ResolveTabInsertIndex(targetGeometry->hitRect, pointer, hovered->tabs.size());
                auto prepared = PrepareTabInsert(
                    accepted_, *paneRegistry_, geometry, gesture.feedback.sourcePaneGroup,
                    hoveredGroup, gesture.feedback.pane, insertion);
                if (prepared.IsOk()) {
                    approved.push_back(tabTarget);
                    preparedInsert = std::move(prepared).Unwrap();
                }
            }
        }
    }

    std::vector<PreparedPaneDockSplit> preparedSplits;
    preparedSplits.reserve(kPaneLeafSplitPlacements.size());
    for (const auto placement : kPaneLeafSplitPlacements) {
        const SceneDockTarget target{SceneDockPaneTarget{
            .paneGroup = hoveredGroup,
            .placement = placement,
        }};
        auto prepared =
            PrepareTabPaneSplit(accepted_, *paneRegistry_, geometry,
                                gesture.feedback.sourcePaneGroup, gesture.feedback.pane, target);
        if (prepared.IsErr()) {
            continue;
        }
        auto split = std::move(prepared).Unwrap();
        approved.push_back(split.target);
        preparedSplits.push_back(std::move(split));
    }

    auto resolvedSelection =
        ResolveDockTargetSelection(geometry, publishedTargets, approved, pointer);
    if (resolvedSelection.IsErr()) {
        return Result<PaneTabProposal>::Ok(std::move(proposal));
    }
    auto selection = std::move(resolvedSelection).Unwrap();
    proposal.dockTargets = std::move(selection.dockTargets);
    if (!selection.hitTarget.has_value()) {
        return Result<PaneTabProposal>::Ok(std::move(proposal));
    }
    const auto& hitTarget = *selection.hitTarget;

    if (const auto* paneTarget = std::get_if<SceneDockPaneTarget>(&hitTarget.target);
        paneTarget != nullptr && paneTarget->placement == SceneDockPlacement::Tab) {
        if (!preparedInsert.has_value()) {
            return Result<PaneTabProposal>::Ok(std::move(proposal));
        }
        auto insert = std::move(*preparedInsert);
        proposal.destinationPaneGroup = insert.destinationPaneGroup;
        proposal.destinationIndex = insert.destinationIndex;
        proposal.highlightedTarget = hitTarget.target;
        proposal.preparedAction = PreparedPaneTabAction{PreparedPaneTabInsert{
            .candidate = std::move(insert.candidate),
            .destinationPaneGroup = insert.destinationPaneGroup,
            .destinationIndex = insert.destinationIndex,
        }};
        return Result<PaneTabProposal>::Ok(std::move(proposal));
    }

    DUCT_TRY_ASSIGN(auto split, TakePreparedDockSplit(
                                    preparedSplits, hitTarget.target,
                                    "Directional Pane Target has no prepared Workspace candidate"));
    proposal.highlightedTarget = split.target;
    proposal.preview = split.preview;
    proposal.preparedAction = PreparedPaneTabAction{PreparedPaneTabSplit{
        .candidate = std::move(split.candidate),
        .target = split.target,
    }};
    return Result<PaneTabProposal>::Ok(std::move(proposal));
}

auto EditorWorkspaceSession::ResolvePaneTabProposal(const EditorMovePaneTabIntent& intent,
                                                    const EditorWorkspaceGeometry* geometry,
                                                    const PaneTabGesture& gesture) const
    -> Result<PaneTabProposal> {
    PaneTabProposal proposal{.destinationIndex = intent.destinationIndex};

    if (intent.destinationPaneGroup.has_value()) {
        if (!intent.destinationIndex.has_value() || paneRegistry_ == nullptr ||
            geometry == nullptr ||
            gesture.feedback.state != EditorWorkspaceGestureState::Dragging) {
            return Result<PaneTabProposal>::Ok(std::move(proposal));
        }
        auto prepared = PrepareTabInsert(
            accepted_, *paneRegistry_, *geometry, gesture.feedback.sourcePaneGroup,
            *intent.destinationPaneGroup, gesture.feedback.pane, *intent.destinationIndex);
        if (prepared.IsErr()) {
            return Result<PaneTabProposal>::Ok(std::move(proposal));
        }
        auto insert = std::move(prepared).Unwrap();
        proposal.destinationPaneGroup = insert.destinationPaneGroup;
        proposal.destinationIndex = insert.destinationIndex;
        proposal.preparedAction = PreparedPaneTabAction{PreparedPaneTabInsert{
            .candidate = std::move(insert.candidate),
            .destinationPaneGroup = insert.destinationPaneGroup,
            .destinationIndex = insert.destinationIndex,
        }};
        return Result<PaneTabProposal>::Ok(std::move(proposal));
    }

    if (!intent.destinationIndex.has_value()) {
        if (geometry == nullptr || paneRegistry_ == nullptr ||
            gesture.feedback.state != EditorWorkspaceGestureState::Dragging) {
            return Result<PaneTabProposal>::Ok(std::move(proposal));
        }

        const auto movingCategory = MovingPaneCategory(*paneRegistry_, gesture.feedback.pane);
        if (!movingCategory.has_value()) {
            return Result<PaneTabProposal>::Ok(std::move(proposal));
        }
        const auto gestureHit = ResolveDockGestureHit(accepted_.layout, *geometry, intent.pointer,
                                                      *paneRegistry_, *movingCategory);
        if (!gestureHit.has_value()) {
            return Result<PaneTabProposal>::Ok(std::move(proposal));
        }

        if (std::holds_alternative<ViewportDockGestureHit>(*gestureHit)) {
            return ResolveTabHostDock(*geometry, gesture, intent.pointer);
        }
        return ResolveTabPaneDock(*geometry, gesture,
                                  std::get<PaneLeafDockGestureHit>(*gestureHit).paneGroup,
                                  intent.pointer);
    }

    const auto* sourceNode = FindNode(accepted_.layout, gesture.feedback.sourcePaneGroup);
    const auto* sourceGroup = sourceNode == nullptr
                                  ? nullptr
                                  : std::get_if<EditorWorkspacePaneGroup>(&sourceNode->content);
    if (sourceGroup == nullptr || *intent.destinationIndex >= sourceGroup->tabs.size()) {
        return SessionError<PaneTabProposal>("Pane Tab insertion is outside its source group");
    }
    const auto source = std::ranges::find(sourceGroup->tabs, gesture.feedback.pane);
    if (source == sourceGroup->tabs.end()) {
        return SessionError<PaneTabProposal>("Pane Tab insertion source is no longer available");
    }
    const auto sourceIndex = static_cast<std::size_t>(source - sourceGroup->tabs.begin());
    if (sourceIndex == *intent.destinationIndex) {
        return Result<PaneTabProposal>::Ok(std::move(proposal));
    }

    EditorWorkspaceAcceptedState candidate = accepted_;
    auto moved = MoveEditorWorkspacePaneTab(candidate.layout, gesture.feedback.sourcePaneGroup,
                                            gesture.feedback.pane, *intent.destinationIndex);
    if (moved.IsErr()) {
        return Result<PaneTabProposal>::Err(std::move(moved).TakeError());
    }
    auto finalized = FinalizeWorkspaceCommand(candidate, *paneRegistry_);
    if (finalized.IsErr()) {
        return Result<PaneTabProposal>::Err(std::move(finalized).TakeError());
    }
    proposal.preparedAction = PreparedPaneTabAction{PreparedPaneTabReorder{
        .candidate = std::move(candidate),
        .destinationIndex = *intent.destinationIndex,
    }};
    return Result<PaneTabProposal>::Ok(std::move(proposal));
}

auto EditorWorkspaceSession::MovePaneTab(const EditorMovePaneTabIntent& intent,
                                         const EditorWorkspaceGeometry* geometry) -> Result<void> {
    auto* paneTabGesture = std::get_if<PaneTabGesture>(&gesture_);
    if (paneTabGesture == nullptr || paneTabGesture->baseRevision != revision_ ||
        intent.acceptedRevision != revision_) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    if (!PointIsFinite(intent.pointer)) {
        CancelWorkspaceGesture();
        return SessionError<void>("Pane Tab pointer must be finite");
    }

    auto& gesture = *paneTabGesture;
    gesture.feedback.pointer = intent.pointer;
    if (gesture.feedback.state == EditorWorkspaceGestureState::Pressed) {
        const float deltaX = intent.pointer.x - gesture.pressPointer.x;
        const float deltaY = intent.pointer.y - gesture.pressPointer.y;
        const float threshold = gesture.dragThreshold;
        if (deltaX * deltaX + deltaY * deltaY <= threshold * threshold) {
            return Result<void>::Ok();
        }
        gesture.feedback.state = EditorWorkspaceGestureState::Dragging;
    }

    auto proposal = ResolvePaneTabProposal(intent, geometry, gesture);
    if (proposal.IsErr()) {
        CancelWorkspaceGesture();
        return Result<void>::Err(std::move(proposal).TakeError());
    }
    auto resolved = std::move(proposal).Unwrap();
    gesture.feedback.destinationIndex = resolved.destinationIndex;
    gesture.feedback.destinationPaneGroup = resolved.destinationPaneGroup;
    gesture.feedback.dockTargets = std::move(resolved.dockTargets);
    gesture.feedback.highlightedTarget = resolved.highlightedTarget;
    gesture.feedback.preview = std::move(resolved.preview);
    gesture.preparedAction = std::move(resolved.preparedAction);
    return Result<void>::Ok();
}

auto EditorWorkspaceSession::ReleasePaneTab(const EditorReleasePaneTabIntent& intent,
                                            const EditorWorkspaceGeometry* geometry)
    -> Result<void> {
    auto* paneTabGesture = std::get_if<PaneTabGesture>(&gesture_);
    if (paneTabGesture == nullptr || intent.baseRevision != revision_ ||
        intent.baseRevision != paneTabGesture->baseRevision) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }

    auto& gesture = *paneTabGesture;
    const auto feedback = gesture.feedback;
    if (feedback.state == EditorWorkspaceGestureState::Pressed) {
        CancelWorkspaceGesture();
        if (!intent.releasedOverSourceTab) {
            return Result<void>::Ok();
        }
        if (accepted_.anchors.bottomStrip.root.has_value() &&
            accepted_.anchors.bottomStrip.collapsed) {
            if (geometry == nullptr || paneRegistry_ == nullptr) {
                return SessionError<void>(
                    "Collapsed Bottom Strip Tab activation requires solved geometry");
            }
            DUCT_TRY_ASSIGN(const auto inStrip,
                            EditorWorkspaceSubtreeContainsNode(accepted_.layout,
                                                               *accepted_.anchors.bottomStrip.root,
                                                               feedback.sourcePaneGroup));
            if (inStrip) {
                DUCT_TRY_ASSIGN(auto candidate, ApplyBottomStripCollapsed(
                                                    accepted_, *paneRegistry_, *geometry, false,
                                                    feedback.pane, geometry->sizeTier));
                return AcceptCandidate(std::move(candidate));
            }
        }
        const auto* sourceNode = FindNode(accepted_.layout, feedback.sourcePaneGroup);
        const auto* sourceGroup = sourceNode == nullptr
                                      ? nullptr
                                      : std::get_if<EditorWorkspacePaneGroup>(&sourceNode->content);
        if (sourceGroup != nullptr && sourceGroup->activePane == feedback.pane) {
            return Result<void>::Ok();
        }
        return ActivatePaneTab({.paneGroup = feedback.sourcePaneGroup,
                                .pane = feedback.pane,
                                .baseRevision = intent.baseRevision});
    }

    if (gesture.preparedAction.has_value()) {
        if (const auto* insert = std::get_if<PreparedPaneTabInsert>(&*gesture.preparedAction);
            insert != nullptr && feedback.destinationPaneGroup.has_value() &&
            insert->destinationPaneGroup == *feedback.destinationPaneGroup &&
            feedback.destinationIndex.has_value() &&
            insert->destinationIndex == *feedback.destinationIndex) {
            return AcceptCandidate(std::move(insert->candidate));
        }
        if (const auto* split = std::get_if<PreparedPaneTabSplit>(&*gesture.preparedAction);
            split != nullptr && feedback.highlightedTarget.has_value() &&
            split->target == *feedback.highlightedTarget) {
            return AcceptCandidate(std::move(split->candidate));
        }
    }
    const auto* reorder = gesture.preparedAction.has_value()
                              ? std::get_if<PreparedPaneTabReorder>(&*gesture.preparedAction)
                              : nullptr;
    if (reorder == nullptr || !feedback.destinationIndex.has_value() ||
        reorder->destinationIndex != *feedback.destinationIndex) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    return AcceptCandidate(std::move(reorder->candidate));
}

auto EditorWorkspaceSession::PrepareBottomStripCoverage(
    EditorBottomStripCoverage coverage, const EditorWorkspaceGeometry& geometry) const
    -> Result<PreparedBottomStripCoverage> {
    if (paneRegistry_ == nullptr || !accepted_.anchors.bottomStrip.root.has_value()) {
        return SessionError<PreparedBottomStripCoverage>(
            "Bottom Strip coverage requires an initialized visible Bottom Strip");
    }

    EditorWorkspaceAcceptedState candidate = accepted_;
    auto& bottomStrip = candidate.anchors.bottomStrip;
    bottomStrip.coverage = coverage;
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, *paneRegistry_));
    DUCT_TRY_ASSIGN(auto candidateGeometry,
                    SolveCandidateGeometry(candidate, *paneRegistry_, geometry));
    if (!candidateGeometry.scopes.bottomStrip.has_value()) {
        return SessionError<PreparedBottomStripCoverage>(
            "Bottom Strip coverage candidate requires solved container geometry");
    }
    const auto bottomStripRect = *candidateGeometry.scopes.bottomStrip;
    EditorWorkspaceDockPreviewGeometry preview{
        .affectedRect = bottomStripRect,
        .incomingRect = bottomStripRect,
    };
    return Result<PreparedBottomStripCoverage>::Ok({
        .coverage = coverage,
        .candidate = std::move(candidate),
        .preview = std::move(preview),
    });
}

auto EditorWorkspaceSession::PressBottomStripSpanGrip(
    const EditorPressBottomStripSpanGripIntent& intent) -> Result<void> {
    if (intent.baseRevision != revision_) {
        return SessionError<void>("Bottom Strip Span Grip press is based on stale Workspace state");
    }
    if (!accepted_.anchors.bottomStrip.root.has_value() || !PointIsFinite(intent.pointer) ||
        !std::isfinite(intent.dragThreshold) || intent.dragThreshold <= 0.0F) {
        return SessionError<void>(
            "Bottom Strip Span Grip press requires a visible strip and finite input");
    }
    CancelWorkspaceGesture();
    gesture_ = BottomStripSpanGesture{
        .feedback = {.state = EditorWorkspaceGestureState::Pressed, .pointer = intent.pointer},
        .pressPointer = intent.pointer,
        .dragThreshold = intent.dragThreshold,
        .baseRevision = intent.baseRevision,
    };
    return Result<void>::Ok();
}

auto EditorWorkspaceSession::MoveBottomStripSpanGrip(
    const EditorMoveBottomStripSpanGripIntent& intent, const EditorWorkspaceGeometry& geometry)
    -> Result<void> {
    auto* gesture = std::get_if<BottomStripSpanGesture>(&gesture_);
    if (gesture == nullptr || gesture->baseRevision != revision_ ||
        intent.acceptedRevision != revision_) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    if (!PointIsFinite(intent.pointer) || !std::isfinite(intent.frameDeltaSeconds) ||
        intent.frameDeltaSeconds <= 0.0F) {
        CancelWorkspaceGesture();
        return SessionError<void>("Bottom Strip Span Grip movement requires finite frame input");
    }

    gesture->feedback.pointer = intent.pointer;
    gesture->holdDurationSeconds += intent.frameDeltaSeconds;
    if (gesture->feedback.state == EditorWorkspaceGestureState::Pressed) {
        const float deltaX = intent.pointer.x - gesture->pressPointer.x;
        const float deltaY = intent.pointer.y - gesture->pressPointer.y;
        const bool movedPastThreshold =
            deltaX * deltaX + deltaY * deltaY > gesture->dragThreshold * gesture->dragThreshold;
        const bool heldLongEnough =
            gesture->holdDurationSeconds >= kBottomStripSpanHoldDurationSeconds;
        if (!movedPastThreshold && !heldLongEnough) {
            return Result<void>::Ok();
        }
        gesture->feedback.state = EditorWorkspaceGestureState::Dragging;
    }

    std::vector<PreparedBottomStripCoverage> prepared;
    const auto currentCoverage = accepted_.anchors.bottomStrip.coverage;
    prepared.reserve(kEditorBottomStripCoverages.size() - 1U);
    for (const auto coverage : kEditorBottomStripCoverages) {
        if (coverage == currentCoverage) {
            continue;
        }
        auto candidate = PrepareBottomStripCoverage(coverage, geometry);
        if (candidate.IsErr()) {
            continue;
        }
        prepared.push_back(std::move(candidate).Unwrap());
    }
    DUCT_TRY_ASSIGN(gesture->feedback.targets,
                    ResolveBottomStripCoverageTargets(geometry, kEditorBottomStripCoverages));
    for (auto& target : gesture->feedback.targets) {
        const bool preparedTarget =
            target.coverage == currentCoverage ||
            std::ranges::find(prepared, target.coverage, &PreparedBottomStripCoverage::coverage) !=
                prepared.end();
        target.enabled = target.enabled && preparedTarget;
    }
    gesture->feedback.highlightedCoverage.reset();
    gesture->feedback.preview.reset();
    gesture->preparedCoverage.reset();
    for (const auto& target : gesture->feedback.targets) {
        if (!target.enabled || !PointInRect(target.hitRect, intent.pointer)) {
            continue;
        }
        gesture->feedback.highlightedCoverage = target.coverage;
        if (target.coverage == currentCoverage) {
            break;
        }
        const auto candidate =
            std::ranges::find(prepared, target.coverage, &PreparedBottomStripCoverage::coverage);
        if (candidate != prepared.end()) {
            gesture->feedback.preview = candidate->preview;
            gesture->preparedCoverage = std::move(*candidate);
        }
        break;
    }
    return Result<void>::Ok();
}

auto EditorWorkspaceSession::ReleaseBottomStripSpanGrip(
    const EditorReleaseBottomStripSpanGripIntent& intent) -> Result<void> {
    auto* gesture = std::get_if<BottomStripSpanGesture>(&gesture_);
    if (gesture == nullptr || intent.baseRevision != revision_ ||
        gesture->baseRevision != revision_) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    if (gesture->feedback.state != EditorWorkspaceGestureState::Dragging ||
        !gesture->feedback.highlightedCoverage.has_value() ||
        !gesture->preparedCoverage.has_value() ||
        gesture->preparedCoverage->coverage != *gesture->feedback.highlightedCoverage) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    return AcceptCandidate(std::move(gesture->preparedCoverage->candidate));
}

auto EditorWorkspaceSession::PressPaneGroupDrag(const EditorPressPaneGroupDragIntent& intent)
    -> Result<void> {
    if (intent.baseRevision != revision_) {
        return SessionError<void>("Pane group drag press is based on a stale revision");
    }
    if (!PointIsFinite(intent.pointer) || !std::isfinite(intent.dragThreshold) ||
        intent.dragThreshold <= 0.0F) {
        return SessionError<void>("Pane group drag press requires finite pointer and threshold");
    }
    DUCT_TRY_ASSIGN(auto tabs, CollectGroupTabs(accepted_.layout, intent.sourcePaneGroup));
    (void)tabs;
    CancelWorkspaceGesture();
    gesture_ = PaneGroupDragGesture{
        .feedback =
            {
                .state = EditorWorkspaceGestureState::Pressed,
                .sourcePaneGroup = intent.sourcePaneGroup,
                .pointer = intent.pointer,
            },
        .pressPointer = intent.pointer,
        .dragThreshold = intent.dragThreshold,
        .baseRevision = intent.baseRevision,
    };
    return Result<void>::Ok();
}

auto EditorWorkspaceSession::ResolveGroupHostDock(const EditorWorkspaceGeometry& geometry,
                                                  const PaneGroupDragGesture& gesture,
                                                  std::span<const EditorPaneStableKey> movingPanes,
                                                  EditorWorkspaceLogicalPoint pointer) const
    -> Result<PaneGroupProposal> {
    PaneGroupProposal proposal{};
    std::vector<SceneDockTarget> approved;
    std::vector<PreparedPaneDockSplit> preparedSplits;
    approved.reserve(kHostDockTargets.size());
    preparedSplits.reserve(kHostDockTargets.size());
    for (const auto& target : kHostDockTargets) {
        const auto edgeTarget = std::get<SceneDockEdgeTarget>(target);
        auto prepared =
            PrepareGroupEdgeDock(accepted_, *paneRegistry_, geometry,
                                 gesture.feedback.sourcePaneGroup, movingPanes, edgeTarget);
        if (prepared.IsErr()) {
            continue;
        }
        auto split = std::move(prepared).Unwrap();
        approved.push_back(split.target);
        preparedSplits.push_back(std::move(split));
    }
    auto resolvedSelection =
        ResolveDockTargetSelection(geometry, kHostDockTargets, approved, pointer);
    if (resolvedSelection.IsErr()) {
        return Result<PaneGroupProposal>::Ok(std::move(proposal));
    }
    auto selection = std::move(resolvedSelection).Unwrap();
    proposal.dockTargets = std::move(selection.dockTargets);
    if (!selection.hitTarget.has_value()) {
        return Result<PaneGroupProposal>::Ok(std::move(proposal));
    }
    DUCT_TRY_ASSIGN(
        auto split,
        TakePreparedDockSplit(preparedSplits, selection.hitTarget->target,
                              "Directional Pane Group Target has no prepared Workspace candidate"));
    proposal.highlightedTarget = split.target;
    proposal.preview = split.preview;
    proposal.preparedAction = PreparedPaneGroupAction{PreparedPaneGroupSplit{
        .candidate = std::move(split.candidate),
        .target = split.target,
    }};
    return Result<PaneGroupProposal>::Ok(std::move(proposal));
}

auto EditorWorkspaceSession::ResolveGroupPaneDock(const EditorWorkspaceGeometry& geometry,
                                                  const PaneGroupDragGesture& gesture,
                                                  std::span<const EditorPaneStableKey> movingPanes,
                                                  EditorWorkspaceNodeId hoveredGroup,
                                                  EditorWorkspaceLogicalPoint pointer) const
    -> Result<PaneGroupProposal> {
    PaneGroupProposal proposal{};
    if (hoveredGroup == gesture.feedback.sourcePaneGroup) {
        return Result<PaneGroupProposal>::Ok(std::move(proposal));
    }
    const auto* hoveredNode = FindNode(accepted_.layout, hoveredGroup);
    const auto* hovered = hoveredNode == nullptr
                              ? nullptr
                              : std::get_if<EditorWorkspacePaneGroup>(&hoveredNode->content);
    if (hovered == nullptr) {
        return Result<PaneGroupProposal>::Ok(std::move(proposal));
    }

    const auto publishedTargets = PaneLeafTargets(hoveredGroup);
    std::optional<PreparedPaneGroupInsertState> preparedInsert;
    std::vector<SceneDockTarget> approved;
    approved.reserve(kPaneLeafSplitPlacements.size() + 1U);
    const SceneDockTarget tabTarget{SceneDockPaneTarget{
        .paneGroup = hoveredGroup,
        .placement = SceneDockPlacement::Tab,
    }};
    auto resolvedTabTarget = ResolveWorkspaceDockTargets(geometry, publishedTargets);
    if (resolvedTabTarget.IsOk()) {
        const auto targetGeometry =
            std::ranges::find(resolvedTabTarget.Unwrap(), tabTarget,
                              &EditorWorkspaceDockTargetGeometry::target);
        if (targetGeometry != resolvedTabTarget.Unwrap().end()) {
            const auto insertion =
                ResolveTabInsertIndex(targetGeometry->hitRect, pointer, hovered->tabs.size());
            auto prepared = PrepareGroupInsert(accepted_, *paneRegistry_, geometry,
                                               gesture.feedback.sourcePaneGroup, hoveredGroup,
                                               insertion);
            if (prepared.IsOk()) {
                approved.push_back(tabTarget);
                preparedInsert = std::move(prepared).Unwrap();
            }
        }
    }

    std::vector<PreparedPaneDockSplit> preparedSplits;
    preparedSplits.reserve(kPaneLeafSplitPlacements.size());
    for (const auto placement : kPaneLeafSplitPlacements) {
        const SceneDockTarget target{SceneDockPaneTarget{
            .paneGroup = hoveredGroup,
            .placement = placement,
        }};
        auto prepared =
            PrepareGroupPaneSplit(accepted_, *paneRegistry_, geometry,
                                  gesture.feedback.sourcePaneGroup, movingPanes, target);
        if (prepared.IsErr()) {
            continue;
        }
        auto split = std::move(prepared).Unwrap();
        approved.push_back(split.target);
        preparedSplits.push_back(std::move(split));
    }

    auto resolvedSelection =
        ResolveDockTargetSelection(geometry, publishedTargets, approved, pointer);
    if (resolvedSelection.IsErr()) {
        return Result<PaneGroupProposal>::Ok(std::move(proposal));
    }
    auto selection = std::move(resolvedSelection).Unwrap();
    proposal.dockTargets = std::move(selection.dockTargets);
    if (!selection.hitTarget.has_value()) {
        return Result<PaneGroupProposal>::Ok(std::move(proposal));
    }
    const auto& hitTarget = *selection.hitTarget;

    if (const auto* paneTarget = std::get_if<SceneDockPaneTarget>(&hitTarget.target);
        paneTarget != nullptr && paneTarget->placement == SceneDockPlacement::Tab) {
        if (!preparedInsert.has_value()) {
            return Result<PaneGroupProposal>::Ok(std::move(proposal));
        }
        auto insert = std::move(*preparedInsert);
        proposal.destinationPaneGroup = insert.destinationPaneGroup;
        proposal.destinationIndex = insert.destinationIndex;
        proposal.highlightedTarget = hitTarget.target;
        proposal.preparedAction = PreparedPaneGroupAction{PreparedPaneGroupInsert{
            .candidate = std::move(insert.candidate),
            .destinationPaneGroup = insert.destinationPaneGroup,
            .destinationIndex = insert.destinationIndex,
        }};
        return Result<PaneGroupProposal>::Ok(std::move(proposal));
    }

    DUCT_TRY_ASSIGN(
        auto split,
        TakePreparedDockSplit(preparedSplits, hitTarget.target,
                              "Directional Pane Group Target has no prepared Workspace candidate"));
    proposal.highlightedTarget = split.target;
    proposal.preview = split.preview;
    proposal.preparedAction = PreparedPaneGroupAction{PreparedPaneGroupSplit{
        .candidate = std::move(split.candidate),
        .target = split.target,
    }};
    return Result<PaneGroupProposal>::Ok(std::move(proposal));
}

auto EditorWorkspaceSession::ResolvePaneGroupProposal(const EditorMovePaneGroupDragIntent& intent,
                                                      const EditorWorkspaceGeometry* geometry,
                                                      const PaneGroupDragGesture& gesture) const
    -> Result<PaneGroupProposal> {
    PaneGroupProposal proposal{.destinationIndex = intent.destinationIndex};
    if (paneRegistry_ == nullptr) {
        return Result<PaneGroupProposal>::Ok(std::move(proposal));
    }
    DUCT_TRY_ASSIGN(auto movingPanes,
                    CollectGroupTabs(accepted_.layout, gesture.feedback.sourcePaneGroup));

    if (intent.destinationPaneGroup.has_value()) {
        if (!intent.destinationIndex.has_value() ||
            gesture.feedback.state != EditorWorkspaceGestureState::Dragging ||
            *intent.destinationPaneGroup == gesture.feedback.sourcePaneGroup ||
            geometry == nullptr) {
            return Result<PaneGroupProposal>::Ok(std::move(proposal));
        }
        auto prepared = PrepareGroupInsert(accepted_, *paneRegistry_, *geometry,
                                           gesture.feedback.sourcePaneGroup,
                                           *intent.destinationPaneGroup, *intent.destinationIndex);
        if (prepared.IsErr()) {
            return Result<PaneGroupProposal>::Ok(std::move(proposal));
        }
        auto insert = std::move(prepared).Unwrap();
        proposal.destinationPaneGroup = insert.destinationPaneGroup;
        proposal.destinationIndex = insert.destinationIndex;
        proposal.preparedAction = PreparedPaneGroupAction{PreparedPaneGroupInsert{
            .candidate = std::move(insert.candidate),
            .destinationPaneGroup = insert.destinationPaneGroup,
            .destinationIndex = insert.destinationIndex,
        }};
        return Result<PaneGroupProposal>::Ok(std::move(proposal));
    }

    if (geometry == nullptr || gesture.feedback.state != EditorWorkspaceGestureState::Dragging) {
        return Result<PaneGroupProposal>::Ok(std::move(proposal));
    }

    const auto movingCategory = MovingPaneCategory(*paneRegistry_, movingPanes.front());
    if (!movingCategory.has_value()) {
        return Result<PaneGroupProposal>::Ok(std::move(proposal));
    }
    const auto gestureHit = ResolveDockGestureHit(accepted_.layout, *geometry, intent.pointer,
                                                  *paneRegistry_, *movingCategory);
    if (!gestureHit.has_value()) {
        return Result<PaneGroupProposal>::Ok(std::move(proposal));
    }

    if (std::holds_alternative<ViewportDockGestureHit>(*gestureHit)) {
        return ResolveGroupHostDock(*geometry, gesture, movingPanes, intent.pointer);
    }
    return ResolveGroupPaneDock(*geometry, gesture, movingPanes,
                                std::get<PaneLeafDockGestureHit>(*gestureHit).paneGroup,
                                intent.pointer);
}

auto EditorWorkspaceSession::MovePaneGroupDrag(const EditorMovePaneGroupDragIntent& intent,
                                               const EditorWorkspaceGeometry* geometry)
    -> Result<void> {
    auto* groupGesture = std::get_if<PaneGroupDragGesture>(&gesture_);
    if (groupGesture == nullptr || groupGesture->baseRevision != revision_ ||
        intent.acceptedRevision != revision_) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    if (!PointIsFinite(intent.pointer)) {
        CancelWorkspaceGesture();
        return SessionError<void>("Pane group drag pointer must be finite");
    }

    auto& gesture = *groupGesture;
    gesture.feedback.pointer = intent.pointer;
    if (gesture.feedback.state == EditorWorkspaceGestureState::Pressed) {
        const float deltaX = intent.pointer.x - gesture.pressPointer.x;
        const float deltaY = intent.pointer.y - gesture.pressPointer.y;
        const float threshold = gesture.dragThreshold;
        if (deltaX * deltaX + deltaY * deltaY <= threshold * threshold) {
            return Result<void>::Ok();
        }
        gesture.feedback.state = EditorWorkspaceGestureState::Dragging;
    }

    auto proposal = ResolvePaneGroupProposal(intent, geometry, gesture);
    if (proposal.IsErr()) {
        CancelWorkspaceGesture();
        return Result<void>::Err(std::move(proposal).TakeError());
    }
    auto resolved = std::move(proposal).Unwrap();
    gesture.feedback.destinationIndex = resolved.destinationIndex;
    gesture.feedback.destinationPaneGroup = resolved.destinationPaneGroup;
    gesture.feedback.dockTargets = std::move(resolved.dockTargets);
    gesture.feedback.highlightedTarget = resolved.highlightedTarget;
    gesture.feedback.preview = std::move(resolved.preview);
    gesture.preparedAction = std::move(resolved.preparedAction);
    return Result<void>::Ok();
}

auto EditorWorkspaceSession::ReleasePaneGroupDrag(const EditorReleasePaneGroupDragIntent& intent)
    -> Result<void> {
    auto* groupGesture = std::get_if<PaneGroupDragGesture>(&gesture_);
    if (groupGesture == nullptr || intent.baseRevision != revision_ ||
        intent.baseRevision != groupGesture->baseRevision) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }

    auto& gesture = *groupGesture;
    if (gesture.feedback.state == EditorWorkspaceGestureState::Pressed) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    if (gesture.preparedAction.has_value()) {
        if (const auto* insert = std::get_if<PreparedPaneGroupInsert>(&*gesture.preparedAction);
            insert != nullptr && gesture.feedback.destinationPaneGroup.has_value() &&
            insert->destinationPaneGroup == *gesture.feedback.destinationPaneGroup &&
            gesture.feedback.destinationIndex.has_value() &&
            insert->destinationIndex == *gesture.feedback.destinationIndex) {
            return AcceptCandidate(std::move(insert->candidate));
        }
        if (const auto* split = std::get_if<PreparedPaneGroupSplit>(&*gesture.preparedAction);
            split != nullptr && gesture.feedback.highlightedTarget.has_value() &&
            split->target == *gesture.feedback.highlightedTarget) {
            return AcceptCandidate(std::move(split->candidate));
        }
    }
    CancelWorkspaceGesture();
    return Result<void>::Ok();
}

void EditorWorkspaceSession::CancelWorkspaceGesture() noexcept {
    gesture_ = std::monostate{};
}

auto EditorWorkspaceSession::SetBottomStripCollapsed(
    const EditorSetBottomStripCollapsedIntent& intent, const EditorWorkspaceGeometry& geometry)
    -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return SessionError<void>("Bottom Strip collapse is based on stale geometry");
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return SessionError<void>("Bottom Strip collapse requires an idle initialized Session");
    }
    if (accepted_.anchors.bottomStrip.root.has_value() &&
        accepted_.anchors.bottomStrip.collapsed == intent.collapsed) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto candidate,
                    ApplyBottomStripCollapsed(accepted_, *paneRegistry_, geometry, intent.collapsed,
                                              std::nullopt, intent.sizeTier));
    return AcceptCandidate(std::move(candidate));
}

auto EditorWorkspaceSession::SetContextDeckExpanded(
    const EditorSetContextDeckExpandedIntent& intent, const EditorWorkspaceGeometry& geometry)
    -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return SessionError<void>("Context Deck expand is based on stale geometry");
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return SessionError<void>("Context Deck expand requires an idle initialized Session");
    }
    if (accepted_.toolStation.contextDeckExpanded == intent.expanded) {
        return Result<void>::Ok();
    }

    EditorWorkspaceAcceptedState candidate = accepted_;
    candidate.toolStation.contextDeckExpanded = intent.expanded;
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, *paneRegistry_));
    DUCT_TRY(ValidateCommandGeometry(candidate, *paneRegistry_, geometry, intent.sizeTier));
    return AcceptCandidate(std::move(candidate));
}

auto EditorWorkspaceSession::AcceptCandidate(EditorWorkspaceAcceptedState candidate)
    -> Result<void> {
    if (revision_ == std::numeric_limits<std::uint64_t>::max()) {
        CancelWorkspaceGesture();
        return SessionError<void>("Workspace revision cannot advance past its maximum value");
    }
    accepted_ = std::move(candidate);
    ++revision_;
    persistenceDirty_ = true;
    CancelWorkspaceGesture();
    return Result<void>::Ok();
}

auto EditorWorkspaceSession::ApplyResizeCandidate(EditorWorkspaceAcceptedState candidate)
    -> Result<void> {
    if (revision_ == std::numeric_limits<std::uint64_t>::max()) {
        CancelWorkspaceGesture();
        return SessionError<void>("Workspace revision cannot advance past its maximum value");
    }
    accepted_ = std::move(candidate);
    ++revision_;
    persistenceDirty_ = true;
    return Result<void>::Ok();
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
