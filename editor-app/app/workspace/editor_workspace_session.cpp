#include "editor_workspace_session.h"

#include "editor_pane_registry.h"
#include "editor_scene_pane_keys.h"
#include "editor_scene_workspace_layout_defaults.h"
#include "editor_scene_workspace_policy.h"
#include "editor_workspace_candidate_solver.h"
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
constexpr float kFloatingWindowPointerOffsetX = 80.0F;
constexpr float kFloatingWindowPointerOffsetY = 16.0F;
constexpr float kFloatingWindowPointerWidthRatio = 0.2F;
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

[[nodiscard]] auto PointIsFinite(WorkspaceLogicalPoint point) noexcept -> bool {
    return std::isfinite(point.x) && std::isfinite(point.y);
}

[[nodiscard]] auto FindNodeGeometryRect(const WorkspaceGeometry& geometry,
                                        WorkspaceNodeId nodeId)
    -> Result<WorkspaceLogicalRect> {
    const auto found =
        std::ranges::find(geometry.tree.nodes, nodeId, &WorkspaceNodeGeometry::nodeId);
    if (found == geometry.tree.nodes.end()) {
        return SessionError<WorkspaceLogicalRect>(
            "Workspace geometry is missing a required node rectangle");
    }
    return Result<WorkspaceLogicalRect>::Ok(found->rect);
}

[[nodiscard]] auto FindNodeContract(const WorkspaceGeometry& geometry,
                                    WorkspaceNodeId nodeId)
    -> Result<WorkspaceSizeContract> {
    const auto found = std::ranges::find(geometry.nodeSizeContracts, nodeId,
                                         &WorkspaceNodeSizeContract::nodeId);
    if (found == geometry.nodeSizeContracts.end()) {
        return SessionError<WorkspaceSizeContract>(
            "Workspace geometry is missing a required node size contract");
    }
    return Result<WorkspaceSizeContract>::Ok(found->contract);
}

[[nodiscard]] auto ResolveDetachedFloatingWindowRect(
    const WorkspaceLogicalRect& source, WorkspaceLogicalPoint pointer,
    const WorkspaceSizeContract& sizeContract) -> WorkspaceLogicalRect {
    const float width =
        std::clamp(source.width, sizeContract.emergencyMinimum.width, sizeContract.ideal.width);
    const float height =
        std::clamp(source.height, sizeContract.emergencyMinimum.height, sizeContract.ideal.height);
    return {
        .x = pointer.x -
             (std::min)(kFloatingWindowPointerOffsetX, width * kFloatingWindowPointerWidthRatio),
        .y = pointer.y - kFloatingWindowPointerOffsetY,
        .width = width,
        .height = height,
    };
}

[[nodiscard]] auto SplitPlacement(SceneDockPlacement placement)
    -> Result<WorkspaceSplitPlacement>;

[[nodiscard]] auto PointInRect(const WorkspaceLogicalRect& rect,
                               WorkspaceLogicalPoint point) noexcept -> bool {
    return point.x >= rect.x && point.x <= rect.x + rect.width && point.y >= rect.y &&
           point.y <= rect.y + rect.height;
}

[[nodiscard]] auto FindDockTargetAtPoint(std::span<const WorkspaceDockTargetGeometry> targets,
                                         WorkspaceLogicalPoint point) noexcept
    -> const WorkspaceDockTargetGeometry* {
    const auto found = std::ranges::find_if(targets, [&](const auto& target) {
        return target.enabled && PointInRect(target.hitRect, point);
    });
    return found == targets.end() ? nullptr : &*found;
}

[[nodiscard]] auto FindNode(const WorkspaceLayout& layout, WorkspaceNodeId nodeId)
    -> const WorkspaceNode* {
    const auto found = std::ranges::find(layout.nodes.Nodes(), nodeId, &WorkspaceNode::id);
    return found == layout.nodes.Nodes().end() ? nullptr : &*found;
}

[[nodiscard]] auto FindParentSplitNode(const WorkspaceLayout& layout,
                                       WorkspaceNodeId child)
    -> std::optional<WorkspaceNodeId> {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* split = std::get_if<WorkspaceBinarySplit>(&node.content);
        if (split != nullptr && (split->first == child || split->second == child)) {
            return node.id;
        }
    }
    return std::nullopt;
}

struct WorkspaceSideColumn {
    SceneDockEdge edge = SceneDockEdge::Left;
    WorkspaceNodeId root;
    std::optional<WorkspaceNodeId> localSplit;
};

[[nodiscard]] auto CollectLocalSideColumns(const WorkspaceAcceptedState& state)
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
                                : std::get_if<WorkspaceBinarySplit>(&parentNode->content);
        if (split == nullptr) {
            return SessionError<std::vector<WorkspaceSideColumn>>(
                "Main Work Area Viewport ancestor is not a split");
        }
        const bool viewportIsFirst = split->first == viewportBranch;
        if (!viewportIsFirst && split->second != viewportBranch) {
            return SessionError<std::vector<WorkspaceSideColumn>>(
                "Main Work Area split lost its Viewport branch");
        }
        if (split->axis == WorkspaceSplitAxis::LeftRight) {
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

[[nodiscard]] auto FindLocalSideBoundary(const WorkspaceAcceptedState& state,
                                         WorkspaceNodeId splitNode)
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

[[nodiscard]] auto AdoptLocalSplit(WorkspaceAcceptedState& candidate,
                                   WorkspaceNodeId split) -> Result<void> {
    const auto currentRoot = candidate.anchors.mainWorkAreaRoot;
    DUCT_TRY_ASSIGN(const auto currentContainsSplit,
                    WorkspaceSubtreeContainsNode(candidate.layout, currentRoot, split));
    if (currentContainsSplit) {
        return Result<void>::Ok();
    }

    DUCT_TRY_ASSIGN(const auto splitContainsCurrent,
                    WorkspaceSubtreeContainsNode(candidate.layout, split, currentRoot));
    if (!splitContainsCurrent) {
        return SessionError<void>("Local dock must stay inside the main work area");
    }
    candidate.anchors.mainWorkAreaRoot = split;
    return Result<void>::Ok();
}

[[nodiscard]] auto AxisMinimum(const WorkspaceSizeContract& contract,
                               WorkspaceSplitAxis axis,
                               WorkspaceSizeTier sizeTier) noexcept -> float {
    const auto& minimum = sizeTier == WorkspaceSizeTier::UsableMinimum
                              ? contract.usableMinimum
                              : contract.emergencyMinimum;
    return axis == WorkspaceSplitAxis::LeftRight ? minimum.width : minimum.height;
}

void ReplaceContainerRoot(SceneWorkspaceAnchors& anchors, WorkspaceNodeId oldRoot,
                          WorkspaceNodeId newRoot) {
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
                                          const WorkspaceRootChange& change) -> Result<void> {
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
                                             const WorkspacePaneSplit& split)
    -> Result<void> {
    if (split.vacatedRoot.has_value()) {
        DUCT_TRY(ApplyProductRootChange(anchors, *split.vacatedRoot));
    }
    if (split.occupiedRoot.has_value()) {
        DUCT_TRY(ApplyProductRootChange(anchors, *split.occupiedRoot));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CoverageAfterOuterDock(BottomStripCoverage coverage, SceneDockEdge edge)
    -> Result<BottomStripCoverage> {
    if (edge == SceneDockEdge::Bottom) {
        return Result<BottomStripCoverage>::Ok(coverage);
    }
    if (edge == SceneDockEdge::Left) {
        if (coverage == BottomStripCoverage::LeftAndMain) {
            return Result<BottomStripCoverage>::Ok(BottomStripCoverage::Main);
        }
        if (coverage == BottomStripCoverage::Full) {
            return Result<BottomStripCoverage>::Ok(BottomStripCoverage::MainAndRight);
        }
        if (coverage == BottomStripCoverage::Main ||
            coverage == BottomStripCoverage::MainAndRight) {
            return Result<BottomStripCoverage>::Ok(coverage);
        }
    }
    if (edge == SceneDockEdge::Right) {
        if (coverage == BottomStripCoverage::MainAndRight) {
            return Result<BottomStripCoverage>::Ok(BottomStripCoverage::Main);
        }
        if (coverage == BottomStripCoverage::Full) {
            return Result<BottomStripCoverage>::Ok(BottomStripCoverage::LeftAndMain);
        }
        if (coverage == BottomStripCoverage::Main ||
            coverage == BottomStripCoverage::LeftAndMain) {
            return Result<BottomStripCoverage>::Ok(coverage);
        }
    }
    return SessionError<BottomStripCoverage>(
        "Outer dock requires a valid edge and Bottom Strip coverage");
}

[[nodiscard]] auto ApplyOuterDock(WorkspaceAcceptedState& candidate, SceneDockEdge edge,
                                  WorkspaceNodeId root) -> Result<void> {
    auto* destination = DockOuterRoot(candidate.anchors, edge);
    if (destination == nullptr) {
        return SessionError<void>("Outer dock edge is invalid");
    }
    DUCT_TRY_ASSIGN(candidate.anchors.bottomStrip.coverage,
                    CoverageAfterOuterDock(candidate.anchors.bottomStrip.coverage, edge));
    *destination = root;
    return Result<void>::Ok();
}

[[nodiscard]] auto PaneGroupCategory(const WorkspaceLayout& layout,
                                     const FrozenPaneRegistry& paneRegistry,
                                     WorkspaceNodeId paneGroup)
    -> Result<PaneCategory> {
    const auto* node = FindNode(layout, paneGroup);
    const auto* group =
        node == nullptr ? nullptr : std::get_if<WorkspacePaneGroup>(&node->content);
    if (group == nullptr || group->tabs.empty()) {
        return SessionError<PaneCategory>("Pane drag hover requires a non-empty Pane group");
    }
    DUCT_TRY_ASSIGN(auto descriptor, paneRegistry.Find(group->tabs.front()));
    return Result<PaneCategory>::Ok(descriptor.get().category);
}

[[nodiscard]] auto MovingPaneCategory(const FrozenPaneRegistry& paneRegistry,
                                      const PaneStableKey& pane)
    -> Result<PaneCategory> {
    DUCT_TRY_ASSIGN(auto descriptor, paneRegistry.Find(pane));
    return Result<PaneCategory>::Ok(descriptor.get().category);
}

constexpr std::array kPaneLeafSplitPlacements{
    SceneDockPlacement::Left,
    SceneDockPlacement::Right,
    SceneDockPlacement::Top,
    SceneDockPlacement::Bottom,
};

[[nodiscard]] auto PaneLeafTargets(WorkspaceNodeId paneGroup)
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
    WorkspaceAcceptedState candidate;
    SceneDockTarget target;
    WorkspaceDockPreviewGeometry preview;
};

[[nodiscard]] auto DockCandidateAllowed(const WorkspaceAcceptedState& accepted,
                                        const FrozenPaneRegistry& paneRegistry,
                                        std::span<const PaneStableKey> movingPanes,
                                        const SceneDockTarget& target) -> Result<bool> {
    DUCT_TRY_ASSIGN(auto availability,
                    EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                            {.movingPanes = movingPanes, .target = target}));
    return Result<bool>::Ok(availability == SceneDockAvailability::Available);
}

struct DockTargetSelection {
    std::vector<WorkspaceDockTargetGeometry> dockTargets{};
    std::optional<WorkspaceDockTargetGeometry> hitTarget{};
};

[[nodiscard]] auto ResolveDockTargetSelection(const WorkspaceGeometry& geometry,
                                              std::span<const SceneDockTarget> publishedTargets,
                                              std::span<const SceneDockTarget> approvedTargets,
                                              WorkspaceLogicalPoint pointer)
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

[[nodiscard]] auto FinalizeWorkspaceCommand(
    WorkspaceAcceptedState& candidate, const FrozenPaneRegistry& paneRegistry,
    std::span<const WorkspaceNodeId> discardedEmptyPaneTrees = {}) -> Result<void>;

[[nodiscard]] auto SolveCandidateGeometry(const WorkspaceAcceptedState& candidate,
                                          const FrozenPaneRegistry& paneRegistry,
                                          const WorkspaceGeometry& currentGeometry)
    -> Result<WorkspaceGeometry> {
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

[[nodiscard]] auto SetLocalSideWidth(WorkspaceAcceptedState& candidate,
                                     const FrozenPaneRegistry& paneRegistry,
                                     const WorkspaceGeometry& referenceGeometry,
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
                            : std::get_if<WorkspaceBinarySplit>(&splitNode->content);
    if (split == nullptr || split->axis != WorkspaceSplitAxis::LeftRight) {
        return SessionError<float>("Local Side resize requires a horizontal boundary");
    }
    const bool columnIsFirst = split->first == column.root;
    if (!columnIsFirst && split->second != column.root) {
        return SessionError<float>("Local Side resize lost its Side column");
    }
    const auto sibling = columnIsFirst ? split->second : split->first;
    DUCT_TRY_ASSIGN(const auto splitRect, FindNodeGeometryRect(geometry, *column.localSplit));
    DUCT_TRY_ASSIGN(const auto columnContract, FindNodeContract(geometry, column.root));
    DUCT_TRY_ASSIGN(const auto siblingContract, FindNodeContract(geometry, sibling));
    const float available = splitRect.width - geometry.splitterThickness;
    const float minimum =
        AxisMinimum(columnContract, WorkspaceSplitAxis::LeftRight, geometry.sizeTier);
    const float siblingMinimum =
        AxisMinimum(siblingContract, WorkspaceSplitAxis::LeftRight, geometry.sizeTier);
    const float maximum = available - siblingMinimum;
    if (!std::isfinite(available) || maximum < minimum) {
        return SessionError<float>("Local Side resize cannot satisfy adjacent minimum widths");
    }
    const float width = std::clamp(desiredWidth, minimum, maximum);
    const float firstWidth = columnIsFirst ? width : available - width;
    DUCT_TRY(
        SetWorkspaceSplitRatio(candidate.layout, *column.localSplit, firstWidth / available));
    return Result<float>::Ok(width);
}

[[nodiscard]] auto SideExtentRange(const WorkspaceGeometry& geometry, SceneDockEdge edge)
    -> const WorkspaceShellExtentRange* {
    if (edge == SceneDockEdge::Left && geometry.shellExtentRanges.leftSideWidth.has_value()) {
        return &*geometry.shellExtentRanges.leftSideWidth;
    }
    if (edge == SceneDockEdge::Right && geometry.shellExtentRanges.rightSideWidth.has_value()) {
        return &*geometry.shellExtentRanges.rightSideWidth;
    }
    return nullptr;
}

[[nodiscard]] auto OuterSideWidth(const WorkspaceGeometry& geometry, SceneDockEdge edge)
    -> Result<float> {
    const auto* rect =
        edge == SceneDockEdge::Left
            ? (geometry.scopes.leftSide.has_value() ? &*geometry.scopes.leftSide : nullptr)
            : (geometry.scopes.rightSide.has_value() ? &*geometry.scopes.rightSide : nullptr);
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

[[nodiscard]] auto FinalizeEdgeDock(WorkspaceAcceptedState candidate,
                                    const FrozenPaneRegistry& paneRegistry,
                                    const WorkspaceGeometry& currentGeometry,
                                    const PaneStableKey& movingPane,
                                    SceneDockEdgeTarget edgeTarget)
    -> Result<std::optional<PreparedPaneDockSplit>> {
    const SceneDockTarget target{edgeTarget};

    DUCT_TRY(FinalizeWorkspaceCommand(candidate, paneRegistry));
    DUCT_TRY_ASSIGN(auto outcome, SolveWorkspaceDockCandidate(std::move(candidate), paneRegistry,
                                                              currentGeometry, movingPane, true));
    if (std::holds_alternative<WorkspaceCandidateUnavailable>(outcome)) {
        return Result<std::optional<PreparedPaneDockSplit>>::Ok(std::nullopt);
    }
    auto solved = std::move(std::get<WorkspaceDockCandidate>(outcome));
    DUCT_TRY_ASSIGN(auto preview,
                    ResolveWorkspaceDockPreviewGeometry(solved.accepted.layout, solved.geometry,
                                                        solved.incomingGroup));
    if (edgeTarget.scope == SceneDockScope::Outer &&
        (edgeTarget.edge == SceneDockEdge::Left || edgeTarget.edge == SceneDockEdge::Right) &&
        solved.geometry.scopes.bottomStrip.has_value()) {
        preview.bottomStripRect = solved.geometry.scopes.bottomStrip;
    }
    return Result<std::optional<PreparedPaneDockSplit>>::Ok(PreparedPaneDockSplit{
        .candidate = std::move(solved.accepted),
        .target = target,
        .preview = std::move(preview),
    });
}

[[nodiscard]] auto SourceIsInOuter(const WorkspaceAcceptedState& accepted,
                                   WorkspaceNodeId sourceGroup, SceneDockEdge edge)
    -> Result<bool> {
    const auto* root = DockOuterRoot(accepted.anchors, edge);
    if (root == nullptr) {
        return SessionError<bool>("Outer dock edge is invalid");
    }
    if (!root->has_value()) {
        return Result<bool>::Ok(false);
    }
    return WorkspaceSubtreeContainsNode(accepted.layout, **root, sourceGroup);
}

enum class PaneDragKind : std::uint8_t {
    Tab,
    Group,
};

struct PaneDragPayload {
    PaneDragKind kind = PaneDragKind::Tab;
    WorkspaceNodeId sourceGroup;
    std::span<const PaneStableKey> panes;
};

[[nodiscard]] auto ValidatePaneDrag(const PaneDragPayload& payload) -> Result<void> {
    if (payload.panes.empty()) {
        return SessionError<void>("Pane drag requires at least one moving Pane");
    }
    if (payload.kind == PaneDragKind::Tab && payload.panes.size() != 1U) {
        return SessionError<void>("Pane Tab drag requires exactly one moving Pane");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto PreparePaneSplit(const WorkspaceAcceptedState& accepted,
                                    const FrozenPaneRegistry& paneRegistry,
                                    const WorkspaceGeometry& geometry,
                                    const PaneDragPayload& payload, const SceneDockTarget& target)
    -> Result<std::optional<PreparedPaneDockSplit>> {
    DUCT_TRY(ValidatePaneDrag(payload));
    const auto* paneTarget = std::get_if<SceneDockPaneTarget>(&target);
    if (paneTarget == nullptr || paneTarget->placement == SceneDockPlacement::Tab) {
        return SessionError<std::optional<PreparedPaneDockSplit>>(
            "Pane split requires a directional pane-leaf target");
    }
    DUCT_TRY_ASSIGN(const bool allowed,
                    DockCandidateAllowed(accepted, paneRegistry, payload.panes, target));
    if (!allowed) {
        return Result<std::optional<PreparedPaneDockSplit>>::Ok(std::nullopt);
    }
    const auto& anchorPane = payload.panes.front();
    const bool moveGroup = payload.kind == PaneDragKind::Group;
    DUCT_TRY_ASSIGN(auto planCandidate,
                    ResolveWorkspaceEqualPaneSplit(accepted.layout, geometry, paneRegistry,
                                                   anchorPane, paneTarget->paneGroup,
                                                   paneTarget->placement, moveGroup));
    if (std::holds_alternative<WorkspaceCandidateUnavailable>(planCandidate)) {
        return Result<std::optional<PreparedPaneDockSplit>>::Ok(std::nullopt);
    }
    const auto plan = std::get<WorkspaceEqualPaneSplit>(planCandidate);

    WorkspaceAcceptedState candidate = accepted;
    if (moveGroup) {
        DUCT_TRY_ASSIGN(auto applied, SplitWorkspacePaneGroup(
                                          candidate.layout, payload.sourceGroup, plan.leafTarget,
                                          plan.axis, plan.leafPlacement, plan.firstChildRatio));
        DUCT_TRY(ApplyPaneSplitRootChanges(candidate.anchors, applied));
    } else {
        DUCT_TRY_ASSIGN(auto applied,
                        SplitWorkspacePaneTab(candidate.layout, payload.sourceGroup,
                                                    anchorPane, plan.leafTarget, plan.axis,
                                                    plan.leafPlacement, plan.firstChildRatio));
        ReplaceContainerRoot(candidate.anchors, paneTarget->paneGroup, applied.split);
    }
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, paneRegistry));
    DUCT_TRY_ASSIGN(auto outcome, SolveWorkspaceDockCandidate(std::move(candidate), paneRegistry,
                                                              geometry, anchorPane, false, &plan));
    if (std::holds_alternative<WorkspaceCandidateUnavailable>(outcome)) {
        return Result<std::optional<PreparedPaneDockSplit>>::Ok(std::nullopt);
    }
    auto solved = std::move(std::get<WorkspaceDockCandidate>(outcome));
    DUCT_TRY_ASSIGN(auto preview,
                    ResolveWorkspaceDockPreviewGeometry(solved.accepted.layout, solved.geometry,
                                                        solved.incomingGroup));
    return Result<std::optional<PreparedPaneDockSplit>>::Ok(PreparedPaneDockSplit{
        .candidate = std::move(solved.accepted),
        .target = target,
        .preview = std::move(preview),
    });
}

// Dock target geometry has no measured tab rectangles, so this normalized center-slot rule is
// deliberately separate from PaneTabStrip insertion resolution.
[[nodiscard]] auto ResolveTabInsertIndex(const WorkspaceLogicalRect& hitRect,
                                         WorkspaceLogicalPoint pointer, std::size_t tabCount)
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

struct PreparedPaneInsertState {
    WorkspaceAcceptedState candidate;
    WorkspaceNodeId destinationPaneGroup;
    std::size_t destinationIndex = 0;
};

[[nodiscard]] auto
PreparePaneInsert(const WorkspaceAcceptedState& accepted,
                  const FrozenPaneRegistry& paneRegistry,
                  const WorkspaceGeometry& geometry, const PaneDragPayload& payload,
                  WorkspaceNodeId destinationGroup, std::size_t destinationIndex)
    -> Result<std::optional<PreparedPaneInsertState>> {
    DUCT_TRY(ValidatePaneDrag(payload));
    if (payload.sourceGroup == destinationGroup) {
        return Result<std::optional<PreparedPaneInsertState>>::Ok(std::nullopt);
    }
    const SceneDockTarget target{SceneDockPaneTarget{
        .paneGroup = destinationGroup,
        .placement = SceneDockPlacement::Tab,
    }};
    DUCT_TRY_ASSIGN(const bool allowed,
                    DockCandidateAllowed(accepted, paneRegistry, payload.panes, target));
    if (!allowed) {
        return Result<std::optional<PreparedPaneInsertState>>::Ok(std::nullopt);
    }
    WorkspaceAcceptedState candidate = accepted;
    if (payload.kind == PaneDragKind::Group) {
        DUCT_TRY(MergeWorkspacePaneGroups(candidate.layout, payload.sourceGroup,
                                                destinationGroup, destinationIndex));
    } else {
        DUCT_TRY(TransferWorkspacePaneTab(candidate.layout, payload.sourceGroup,
                                                destinationGroup, payload.panes.front(),
                                                destinationIndex));
    }
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, paneRegistry));
    DUCT_TRY_ASSIGN(auto outcome, SolveWorkspaceDockCandidate(std::move(candidate), paneRegistry,
                                                              geometry, payload.panes.front()));
    if (std::holds_alternative<WorkspaceCandidateUnavailable>(outcome)) {
        return Result<std::optional<PreparedPaneInsertState>>::Ok(std::nullopt);
    }
    auto solved = std::move(std::get<WorkspaceDockCandidate>(outcome));
    return Result<std::optional<PreparedPaneInsertState>>::Ok(PreparedPaneInsertState{
        .candidate = std::move(solved.accepted),
        .destinationPaneGroup = destinationGroup,
        .destinationIndex = destinationIndex,
    });
}

[[nodiscard]] auto CollectGroupTabs(const WorkspaceLayout& layout,
                                    WorkspaceNodeId paneGroup)
    -> Result<std::vector<PaneStableKey>> {
    const auto* node = FindNode(layout, paneGroup);
    const auto* group =
        node == nullptr ? nullptr : std::get_if<WorkspacePaneGroup>(&node->content);
    if (group == nullptr || group->tabs.size() < 2U) {
        return SessionError<std::vector<PaneStableKey>>(
            "Pane group drag requires a group with two or more tabs");
    }
    return Result<std::vector<PaneStableKey>>::Ok(group->tabs);
}

[[nodiscard]] auto PreparePaneEdgeDock(const WorkspaceAcceptedState& accepted,
                                       const FrozenPaneRegistry& paneRegistry,
                                       const WorkspaceGeometry& geometry,
                                       const PaneDragPayload& payload,
                                       SceneDockEdgeTarget edgeTarget)
    -> Result<std::optional<PreparedPaneDockSplit>> {
    DUCT_TRY(ValidatePaneDrag(payload));
    const SceneDockTarget target{edgeTarget};
    DUCT_TRY_ASSIGN(const bool allowed,
                    DockCandidateAllowed(accepted, paneRegistry, payload.panes, target));
    if (!allowed) {
        return Result<std::optional<PreparedPaneDockSplit>>::Ok(std::nullopt);
    }

    if (edgeTarget.scope == SceneDockScope::Outer) {
        DUCT_TRY_ASSIGN(const bool alreadyInOuter,
                        SourceIsInOuter(accepted, payload.sourceGroup, edgeTarget.edge));
        if (alreadyInOuter) {
            return Result<std::optional<PreparedPaneDockSplit>>::Ok(std::nullopt);
        }
        const auto* outerRoot = DockOuterRoot(accepted.anchors, edgeTarget.edge);
        if (outerRoot == nullptr) {
            return SessionError<std::optional<PreparedPaneDockSplit>>("Outer dock edge is invalid");
        }
        if (!outerRoot->has_value()) {
            WorkspaceAcceptedState candidate = accepted;
            WorkspaceNodeId extracted;
            if (payload.kind == PaneDragKind::Group) {
                DUCT_TRY_ASSIGN(extracted, ExtractWorkspacePaneGroup(candidate.layout,
                                                                           payload.sourceGroup));
            } else {
                DUCT_TRY_ASSIGN(extracted,
                                ExtractWorkspacePaneTab(candidate.layout, payload.sourceGroup,
                                                              payload.panes.front()));
            }
            DUCT_TRY(ApplyOuterDock(candidate, edgeTarget.edge, extracted));
            return FinalizeEdgeDock(std::move(candidate), paneRegistry, geometry,
                                    payload.panes.front(), edgeTarget);
        }
    }

    DUCT_TRY_ASSIGN(auto splitCandidate, ResolveWorkspaceEdgeSplit({
                                             .paneRegistry = paneRegistry,
                                             .anchors = accepted.anchors,
                                             .geometry = geometry,
                                             .sourceGroup = payload.sourceGroup,
                                             .movingPane = payload.panes.front(),
                                             .target = edgeTarget,
                                             .moveEntireGroup = payload.kind == PaneDragKind::Group,
                                         }));
    if (std::holds_alternative<WorkspaceCandidateUnavailable>(splitCandidate)) {
        return Result<std::optional<PreparedPaneDockSplit>>::Ok(std::nullopt);
    }
    const auto split = std::get<WorkspaceSplitPlan>(splitCandidate);
    const auto placement = DockPlacement(target);
    if (!placement.has_value()) {
        return SessionError<std::optional<PreparedPaneDockSplit>>("Edge dock placement is invalid");
    }
    DUCT_TRY_ASSIGN(auto splitPlacement, SplitPlacement(*placement));
    WorkspaceAcceptedState candidate = accepted;
    WorkspaceNodeId appliedSplit;
    if (payload.kind == PaneDragKind::Group) {
        DUCT_TRY_ASSIGN(auto applied, SplitWorkspacePaneGroup(
                                          candidate.layout, payload.sourceGroup, split.targetNode,
                                          split.axis, splitPlacement, split.firstChildRatio));
        appliedSplit = applied.split;
        DUCT_TRY(ApplyPaneSplitRootChanges(candidate.anchors, applied));
    } else {
        DUCT_TRY_ASSIGN(auto applied,
                        SplitWorkspacePaneTab(
                            candidate.layout, payload.sourceGroup, payload.panes.front(),
                            split.targetNode, split.axis, splitPlacement, split.firstChildRatio));
        appliedSplit = applied.split;
    }
    if (edgeTarget.scope == SceneDockScope::Local) {
        DUCT_TRY(AdoptLocalSplit(candidate, appliedSplit));
    } else {
        DUCT_TRY(ApplyOuterDock(candidate, edgeTarget.edge, appliedSplit));
    }
    return FinalizeEdgeDock(std::move(candidate), paneRegistry, geometry, payload.panes.front(),
                            edgeTarget);
}

[[nodiscard]] auto RemapRequiredNode(const WorkspaceNodeRemap& remap,
                                     WorkspaceNodeId source, std::string_view name)
    -> Result<WorkspaceNodeId> {
    auto resolved = remap.Resolve(source);
    if (resolved.IsErr()) {
        return Result<WorkspaceNodeId>::Err(
            ErrorCode::InvalidState, "Workspace transaction lost required " + std::string(name),
            ErrorSubsystem::Editor);
    }
    return resolved;
}

void RemapOptionalRoot(std::optional<WorkspaceNodeId>& root,
                       const WorkspaceNodeRemap& remap) {
    if (!root.has_value()) {
        return;
    }
    auto resolved = remap.Resolve(*root);
    root = resolved.IsOk() ? std::optional{resolved.Unwrap()} : std::nullopt;
}

[[nodiscard]] auto RemapAcceptedReferences(WorkspaceAcceptedState& candidate,
                                           const WorkspaceNodeRemap& remap) -> Result<void> {
    DUCT_TRY_ASSIGN(candidate.anchors.viewportLeaf,
                    RemapRequiredNode(remap, candidate.anchors.viewportLeaf, "viewport anchor"));
    DUCT_TRY_ASSIGN(
        candidate.anchors.mainWorkAreaRoot,
        RemapRequiredNode(remap, candidate.anchors.mainWorkAreaRoot, "main work area anchor"));
    RemapOptionalRoot(candidate.anchors.bottomStrip.root, remap);
    RemapOptionalRoot(candidate.anchors.leftSideRoot, remap);
    RemapOptionalRoot(candidate.anchors.rightSideRoot, remap);

    for (auto& hiddenPane : candidate.hidden.panes) {
        auto* docked = std::get_if<WorkspaceDockedPaneRecovery>(&hiddenPane.recovery);
        if (docked == nullptr) {
            continue;
        }
        std::vector<WorkspaceRecoveryCandidate> retainedCandidates;
        retainedCandidates.reserve(docked->candidates.size());
        for (auto recoveryCandidate : docked->candidates) {
            bool retained = std::visit(
                [&](auto& typedCandidate) {
                    using Candidate = std::decay_t<decltype(typedCandidate)>;
                    if constexpr (std::is_same_v<Candidate, WorkspaceTabRecoveryCandidate>) {
                        auto remapped = remap.Resolve(typedCandidate.paneGroup);
                        if (remapped.IsErr()) {
                            return false;
                        }
                        typedCandidate.paneGroup = remapped.Unwrap();
                        const auto* node = FindNode(candidate.layout, typedCandidate.paneGroup);
                        const auto* group =
                            node == nullptr ? nullptr
                                            : std::get_if<WorkspacePaneGroup>(&node->content);
                        return group != nullptr && typedCandidate.tabIndex <= group->tabs.size();
                    } else if constexpr (std::is_same_v<Candidate,
                                                        WorkspaceSplitRecoveryCandidate>) {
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
            std::get_if<WorkspaceVisibleFloatingRecoveryPlacement>(&group.placement);
        if (visible == nullptr) {
            continue;
        }
        DUCT_TRY_ASSIGN(visible->root,
                        RemapRequiredNode(remap, visible->root, "visible floating recovery root"));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto FinalizeWorkspaceCommand(
    WorkspaceAcceptedState& candidate, const FrozenPaneRegistry& paneRegistry,
    std::span<const WorkspaceNodeId> discardedEmptyPaneTrees) -> Result<void> {
    const auto roots = SceneWorkspaceProductRoots(candidate.anchors);
    DUCT_TRY_ASSIGN(auto remap, NormalizeWorkspaceLayout(candidate.layout, roots,
                                                               discardedEmptyPaneTrees));
    DUCT_TRY(RemapAcceptedReferences(candidate, remap));
    return ValidateWorkspaceAcceptedState(candidate, paneRegistry);
}

[[nodiscard]] auto SplitPlacement(SceneDockPlacement placement)
    -> Result<WorkspaceSplitPlacement> {
    if (placement == SceneDockPlacement::Left || placement == SceneDockPlacement::Top) {
        return Result<WorkspaceSplitPlacement>::Ok(WorkspaceSplitPlacement::Before);
    }
    if (placement == SceneDockPlacement::Right || placement == SceneDockPlacement::Bottom) {
        return Result<WorkspaceSplitPlacement>::Ok(WorkspaceSplitPlacement::After);
    }
    return SessionError<WorkspaceSplitPlacement>(
        "Workspace split intent requires a directional placement");
}

[[nodiscard]] constexpr auto HasCapability(PaneCapabilities capabilities,
                                           PaneCapabilities required) noexcept -> bool {
    return (static_cast<std::uint8_t>(capabilities) & static_cast<std::uint8_t>(required)) != 0U;
}

struct VisiblePaneLocation {
    WorkspaceNodeId paneGroup;
    std::optional<std::size_t> floatingRootIndex;
};

[[nodiscard]] auto FindVisiblePaneLocation(const WorkspaceLayout& layout,
                                           const PaneStableKey& pane)
    -> Result<VisiblePaneLocation>;
[[nodiscard]] auto ValidateCommandGeometry(const WorkspaceAcceptedState& candidate,
                                           const FrozenPaneRegistry& paneRegistry,
                                           const WorkspaceGeometry& geometry,
                                           WorkspaceSizeTier sizeTier) -> Result<void>;

[[nodiscard]] auto ApplyBottomStripCollapsed(WorkspaceAcceptedState candidate,
                                             const FrozenPaneRegistry& paneRegistry,
                                             const WorkspaceGeometry& geometry,
                                             bool collapsed,
                                             const std::optional<PaneStableKey>& activatePane,
                                             WorkspaceSizeTier sizeTier)
    -> Result<WorkspaceAcceptedState> {
    if (!candidate.anchors.bottomStrip.root.has_value()) {
        return SessionError<WorkspaceAcceptedState>(
            "Bottom Strip collapse requires a visible Bottom Strip");
    }
    auto& strip = candidate.anchors.bottomStrip;
    const float scale = geometry.uiScale.Value();
    if (collapsed && !strip.collapsed) {
        if (!geometry.scopes.bottomStrip.has_value()) {
            return SessionError<WorkspaceAcceptedState>(
                "Bottom Strip collapse requires solved Bottom Strip geometry");
        }
        const float remembered = geometry.scopes.bottomStrip->height / scale;
        if (!std::isfinite(remembered) || remembered <= 0.0F) {
            return SessionError<WorkspaceAcceptedState>(
                "Bottom Strip collapse requires a positive remembered height");
        }
        strip.rememberedHeight = remembered;
        strip.collapsed = true;
    } else if (!collapsed && strip.collapsed) {
        if (!std::isfinite(strip.rememberedHeight) || strip.rememberedHeight <= 0.0F) {
            return SessionError<WorkspaceAcceptedState>(
                "Bottom Strip expand requires a positive remembered height");
        }
        strip.collapsed = false;
    }

    if (activatePane.has_value()) {
        DUCT_TRY_ASSIGN(auto location, FindVisiblePaneLocation(candidate.layout, *activatePane));
        DUCT_TRY_ASSIGN(const auto inStrip, WorkspaceSubtreeContainsNode(
                                                candidate.layout, *strip.root, location.paneGroup));
        if (!inStrip) {
            return SessionError<WorkspaceAcceptedState>(
                "Bottom Strip expand can only activate a Pane in the Bottom Strip");
        }
        DUCT_TRY(
            ActivateWorkspacePaneTab(candidate.layout, location.paneGroup, *activatePane));
    }

    DUCT_TRY(FinalizeWorkspaceCommand(candidate, paneRegistry));
    DUCT_TRY(ValidateCommandGeometry(candidate, paneRegistry, geometry, sizeTier));
    return Result<WorkspaceAcceptedState>::Ok(std::move(candidate));
}

[[nodiscard]] auto FindVisiblePaneLocation(const WorkspaceLayout& layout,
                                           const PaneStableKey& pane)
    -> Result<VisiblePaneLocation> {
    WorkspaceNodeId paneGroup;
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<WorkspacePaneGroup>(&node.content);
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
        DUCT_TRY_ASSIGN(auto contains, WorkspaceSubtreeContainsNode(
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

[[nodiscard]] auto CountPanesInTree(const WorkspaceLayout& layout, WorkspaceNodeId root)
    -> Result<std::size_t> {
    std::size_t paneCount = 0;
    std::unordered_set<std::uint32_t> visited;
    std::vector<WorkspaceNodeId> pending{root};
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
        if (const auto* group = std::get_if<WorkspacePaneGroup>(&node->content)) {
            paneCount += group->tabs.size();
        } else if (const auto* split = std::get_if<WorkspaceBinarySplit>(&node->content)) {
            pending.push_back(split->second);
            pending.push_back(split->first);
        }
    }
    return Result<std::size_t>::Ok(paneCount);
}

[[nodiscard]] auto FindFirstPaneGroupInTree(const WorkspaceLayout& layout,
                                            WorkspaceNodeId root)
    -> Result<WorkspaceNodeId> {
    std::unordered_set<std::uint32_t> visited;
    std::vector<WorkspaceNodeId> pending{root};
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        if (!visited.insert(current.Value()).second) {
            return SessionError<WorkspaceNodeId>(
                "Workspace Pane group lookup found an invalid product tree");
        }
        const auto* node = FindNode(layout, current);
        if (node == nullptr) {
            return SessionError<WorkspaceNodeId>(
                "Workspace Pane group lookup references an unknown node");
        }
        if (std::holds_alternative<WorkspacePaneGroup>(node->content)) {
            return Result<WorkspaceNodeId>::Ok(current);
        }
        if (const auto* split = std::get_if<WorkspaceBinarySplit>(&node->content)) {
            pending.push_back(split->second);
            pending.push_back(split->first);
        }
    }
    return SessionError<WorkspaceNodeId>(
        "Workspace product subtree does not contain a Pane group");
}

[[nodiscard]] auto
CloneFloatingRecoveryNode(const WorkspaceLayout& layout, WorkspaceNodeId source,
                          std::vector<WorkspaceNodeId>& clonedNodeIds,
                          std::vector<bool>& visiting, WorkspaceNodeArena& clonedNodes)
    -> Result<WorkspaceNodeId> {
    if (!source.IsValid() || static_cast<std::size_t>(source.Value()) > clonedNodeIds.size()) {
        return SessionError<WorkspaceNodeId>(
            "Workspace floating recovery references an unknown source node");
    }
    const auto index = static_cast<std::size_t>(source.Value() - 1U);
    if (clonedNodeIds[index].IsValid()) {
        return Result<WorkspaceNodeId>::Ok(clonedNodeIds[index]);
    }
    if (visiting[index]) {
        return SessionError<WorkspaceNodeId>(
            "Workspace floating recovery cannot clone a cyclic product tree");
    }
    const auto* sourceNode = FindNode(layout, source);
    if (sourceNode == nullptr) {
        return SessionError<WorkspaceNodeId>(
            "Workspace floating recovery source node does not exist");
    }

    visiting[index] = true;
    WorkspaceNodeContent content;
    if (const auto* group = std::get_if<WorkspacePaneGroup>(&sourceNode->content)) {
        content = *group;
    } else if (const auto* split = std::get_if<WorkspaceBinarySplit>(&sourceNode->content)) {
        DUCT_TRY_ASSIGN(auto first, CloneFloatingRecoveryNode(layout, split->first, clonedNodeIds,
                                                              visiting, clonedNodes));
        DUCT_TRY_ASSIGN(auto second, CloneFloatingRecoveryNode(layout, split->second, clonedNodeIds,
                                                               visiting, clonedNodes));
        content = WorkspaceBinarySplit{
            .axis = split->axis,
            .first = first,
            .second = second,
            .ratio = split->ratio,
        };
    } else {
        return SessionError<WorkspaceNodeId>(
            "Workspace floating recovery cannot contain the Viewport");
    }
    DUCT_TRY_ASSIGN(auto cloned, clonedNodes.AddNode(std::move(content)));
    visiting[index] = false;
    clonedNodeIds[index] = cloned;
    return Result<WorkspaceNodeId>::Ok(cloned);
}

[[nodiscard]] auto BuildFloatingRecoveryBlueprint(const WorkspaceLayout& layout,
                                                  WorkspaceNodeId root)
    -> Result<WorkspaceRecoveryTreeBlueprint> {
    std::vector<WorkspaceNodeId> clonedNodeIds(layout.nodes.Nodes().size());
    std::vector<bool> visiting(layout.nodes.Nodes().size(), false);
    WorkspaceNodeArena clonedNodes;
    DUCT_TRY_ASSIGN(auto clonedRoot,
                    CloneFloatingRecoveryNode(layout, root, clonedNodeIds, visiting, clonedNodes));
    return Result<WorkspaceRecoveryTreeBlueprint>::Ok(
        {.root = clonedRoot, .nodes = std::move(clonedNodes)});
}

[[nodiscard]] auto CollectRecoveryPanes(const WorkspaceRecoveryTreeBlueprint& blueprint)
    -> Result<std::vector<PaneStableKey>> {
    std::vector<PaneStableKey> panes;
    for (const auto& node : blueprint.nodes.Nodes()) {
        if (const auto* group = std::get_if<WorkspacePaneGroup>(&node.content)) {
            panes.insert(panes.end(), group->tabs.begin(), group->tabs.end());
        }
    }
    if (panes.empty()) {
        return SessionError<std::vector<PaneStableKey>>(
            "Workspace floating recovery must contain at least one Pane");
    }
    return Result<std::vector<PaneStableKey>>::Ok(std::move(panes));
}

[[nodiscard]] auto NextFloatingRecoveryGroupId(const WorkspaceHiddenState& hidden)
    -> Result<WorkspaceRecoveryGroupId> {
    std::uint32_t maximumId = 0;
    for (const auto& group : hidden.floatingGroups) {
        maximumId = std::max(maximumId, group.id.Value());
    }
    if (maximumId == std::numeric_limits<std::uint32_t>::max()) {
        return SessionError<WorkspaceRecoveryGroupId>(
            "Workspace floating recovery group identity is exhausted");
    }
    return Result<WorkspaceRecoveryGroupId>::Ok(
        WorkspaceRecoveryGroupId{maximumId + 1U});
}

[[nodiscard]] auto FindFloatingRecoveryGroup(WorkspaceHiddenState& hidden,
                                             WorkspaceNodeId visibleRoot)
    -> std::optional<std::size_t> {
    for (std::size_t index = 0; index < hidden.floatingGroups.size(); ++index) {
        const auto* visible = std::get_if<WorkspaceVisibleFloatingRecoveryPlacement>(
            &hidden.floatingGroups[index].placement);
        if (visible != nullptr && visible->root == visibleRoot) {
            return index;
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto FindFloatingRecoveryGroup(const WorkspaceHiddenState& hidden,
                                             WorkspaceRecoveryGroupId groupId)
    -> std::optional<std::size_t> {
    for (std::size_t index = 0; index < hidden.floatingGroups.size(); ++index) {
        if (hidden.floatingGroups[index].id == groupId) {
            return index;
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto FindHiddenPane(const WorkspaceHiddenState& hidden,
                                  const PaneStableKey& pane) -> std::optional<std::size_t> {
    const auto found = std::ranges::find(hidden.panes, pane, &WorkspaceHiddenPaneState::pane);
    if (found == hidden.panes.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(found - hidden.panes.begin());
}

void RemoveHiddenPane(WorkspaceAcceptedState& candidate, std::size_t hiddenPaneIndex) {
    candidate.hidden.panes.erase(candidate.hidden.panes.begin() +
                                 static_cast<std::ptrdiff_t>(hiddenPaneIndex));
}

[[nodiscard]] constexpr auto RecoveryPlacement(WorkspaceSplitAxis axis,
                                               WorkspaceSplitPlacement placement)
    -> std::optional<SceneDockPlacement> {
    if (!IsSplitAxis(axis) || !IsSplitPlacement(placement)) {
        return std::nullopt;
    }
    if (axis == WorkspaceSplitAxis::LeftRight) {
        return placement == WorkspaceSplitPlacement::Before ? SceneDockPlacement::Left
                                                                  : SceneDockPlacement::Right;
    }
    return placement == WorkspaceSplitPlacement::Before ? SceneDockPlacement::Top
                                                              : SceneDockPlacement::Bottom;
}

[[nodiscard]] auto ClassifyRecoveryTarget(const WorkspaceAcceptedState& accepted,
                                          const WorkspaceSplitRecoveryCandidate& recovery)
    -> Result<SceneDockTarget> {
    const auto placement = RecoveryPlacement(recovery.axis, recovery.placement);
    if (!placement.has_value()) {
        return SessionError<SceneDockTarget>("Workspace Split recovery identity is invalid");
    }
    const auto* node = FindNode(accepted.layout, recovery.targetNode);
    if (node == nullptr) {
        return SessionError<SceneDockTarget>("Workspace Split recovery target no longer exists");
    }
    if (std::holds_alternative<WorkspacePaneGroup>(node->content)) {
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
    const WorkspaceRecoveryTreeBlueprint& blueprint, WorkspaceNodeId source,
    const std::unordered_set<std::string>& hiddenPaneKeys, const PaneStableKey& activatedPane,
    std::unordered_set<std::uint32_t>& visiting, WorkspaceNodeArena& destination)
    -> Result<std::optional<WorkspaceNodeId>> {
    if (!visiting.insert(source.Value()).second) {
        return SessionError<std::optional<WorkspaceNodeId>>(
            "Workspace floating recovery blueprint contains a cycle");
    }
    const auto sourceNodeIterator =
        std::ranges::find(blueprint.nodes.Nodes(), source, &WorkspaceNode::id);
    const auto* sourceNode =
        sourceNodeIterator == blueprint.nodes.Nodes().end() ? nullptr : &*sourceNodeIterator;
    if (sourceNode == nullptr) {
        return SessionError<std::optional<WorkspaceNodeId>>(
            "Workspace floating recovery blueprint references an unknown node");
    }

    if (const auto* group = std::get_if<WorkspacePaneGroup>(&sourceNode->content)) {
        WorkspacePaneGroup projected;
        for (const auto& pane : group->tabs) {
            if (!hiddenPaneKeys.contains(pane.value)) {
                projected.tabs.push_back(pane);
            }
        }
        visiting.erase(source.Value());
        if (projected.tabs.empty()) {
            return Result<std::optional<WorkspaceNodeId>>::Ok(std::nullopt);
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
        return Result<std::optional<WorkspaceNodeId>>::Ok(projectedNode);
    }

    const auto* split = std::get_if<WorkspaceBinarySplit>(&sourceNode->content);
    if (split == nullptr) {
        return SessionError<std::optional<WorkspaceNodeId>>(
            "Workspace floating recovery blueprint cannot contain the Viewport");
    }
    DUCT_TRY_ASSIGN(auto first, ProjectFloatingRecoveryNode(blueprint, split->first, hiddenPaneKeys,
                                                            activatedPane, visiting, destination));
    DUCT_TRY_ASSIGN(auto second,
                    ProjectFloatingRecoveryNode(blueprint, split->second, hiddenPaneKeys,
                                                activatedPane, visiting, destination));
    visiting.erase(source.Value());
    if (!first.has_value()) {
        return Result<std::optional<WorkspaceNodeId>>::Ok(second);
    }
    if (!second.has_value()) {
        return Result<std::optional<WorkspaceNodeId>>::Ok(first);
    }
    DUCT_TRY_ASSIGN(auto projectedNode, destination.AddNode(WorkspaceBinarySplit{
                                            .axis = split->axis,
                                            .first = *first,
                                            .second = *second,
                                            .ratio = split->ratio,
                                        }));
    return Result<std::optional<WorkspaceNodeId>>::Ok(projectedNode);
}

[[nodiscard]] auto ValidateCommandGeometry(const WorkspaceAcceptedState& candidate,
                                           const FrozenPaneRegistry& paneRegistry,
                                           const WorkspaceGeometry& geometry,
                                           WorkspaceSizeTier sizeTier) -> Result<void> {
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

[[nodiscard]] auto
FinalizeShowCandidate(WorkspaceAcceptedState candidate,
                      const FrozenPaneRegistry& paneRegistry,
                      const WorkspaceGeometry& geometry, WorkspaceSizeTier sizeTier,
                      std::span<const WorkspaceNodeId> discardedEmptyPaneTrees = {})
    -> Result<WorkspaceAcceptedState> {
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, paneRegistry, discardedEmptyPaneTrees));
    DUCT_TRY(ValidateCommandGeometry(candidate, paneRegistry, geometry, sizeTier));
    return Result<WorkspaceAcceptedState>::Ok(std::move(candidate));
}

[[nodiscard]] auto
PrepareTabShowCandidate(const WorkspaceAcceptedState& accepted, std::size_t hiddenPaneIndex,
                        const PaneStableKey& pane, WorkspaceNodeId paneGroup,
                        std::size_t destinationIndex, const FrozenPaneRegistry& paneRegistry,
                        const WorkspaceGeometry& geometry, WorkspaceSizeTier sizeTier)
    -> Result<WorkspaceAcceptedState> {
    const std::array movingPanes{pane};
    const SceneDockTarget target = SceneDockPaneTarget{
        .paneGroup = paneGroup,
        .placement = SceneDockPlacement::Tab,
    };
    DUCT_TRY_ASSIGN(const auto availability,
                    EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                            {.movingPanes = movingPanes, .target = target}));
    if (availability == SceneDockAvailability::Unavailable) {
        return SessionError<WorkspaceAcceptedState>(
            "Workspace recovery Tab target is unavailable");
    }
    WorkspaceAcceptedState candidate = accepted;
    RemoveHiddenPane(candidate, hiddenPaneIndex);
    DUCT_TRY(InsertWorkspacePaneTab(candidate.layout, paneGroup, pane, destinationIndex));
    return FinalizeShowCandidate(std::move(candidate), paneRegistry, geometry, sizeTier);
}

[[nodiscard]] auto
PrepareSplitShowCandidate(const WorkspaceAcceptedState& accepted, std::size_t hiddenPaneIndex,
                          const PaneStableKey& pane, const SceneDockTarget& target,
                          const FrozenPaneRegistry& paneRegistry,
                          const WorkspaceGeometry& geometry, WorkspaceSizeTier sizeTier)
    -> Result<WorkspaceAcceptedState> {
    const std::array movingPanes{pane};
    DUCT_TRY_ASSIGN(const auto availability,
                    EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                            {.movingPanes = movingPanes, .target = target}));
    if (availability == SceneDockAvailability::Unavailable) {
        return SessionError<WorkspaceAcceptedState>(
            "Workspace recovery split target is unavailable");
    }
    const auto placement = DockPlacement(target);
    if (!placement.has_value()) {
        return SessionError<WorkspaceAcceptedState>(
            "Workspace recovery placement is invalid");
    }
    const auto* paneTarget = std::get_if<SceneDockPaneTarget>(&target);
    if (paneTarget == nullptr) {
        return SessionError<WorkspaceAcceptedState>(
            "Workspace recovery split requires a Pane target");
    }
    DUCT_TRY_ASSIGN(auto split, ResolveWorkspaceDetachedSplit(geometry, paneRegistry, pane,
                                                              paneTarget->paneGroup, *placement));
    DUCT_TRY_ASSIGN(auto splitPlacement, SplitPlacement(*placement));
    WorkspaceAcceptedState candidate = accepted;
    RemoveHiddenPane(candidate, hiddenPaneIndex);
    DUCT_TRY_ASSIGN(auto applied,
                    SplitWorkspacePane(candidate.layout, pane, split.targetNode, split.axis,
                                             splitPlacement, split.firstChildRatio));
    ReplaceContainerRoot(candidate.anchors, split.targetNode, applied.split);
    return FinalizeShowCandidate(std::move(candidate), paneRegistry, geometry, sizeTier);
}

[[nodiscard]] auto PrepareContainerShowCandidate(
    const WorkspaceAcceptedState& accepted, std::size_t hiddenPaneIndex,
    const PaneStableKey& pane, WorkspaceContainer container,
    const FrozenPaneRegistry& paneRegistry, const WorkspaceGeometry& geometry,
    WorkspaceSizeTier sizeTier) -> Result<WorkspaceAcceptedState> {
    DUCT_TRY_ASSIGN(auto descriptor, paneRegistry.Find(pane));
    if (!IsWorkspaceContainer(container)) {
        return SessionError<WorkspaceAcceptedState>(
            "Workspace Container recovery identity is invalid");
    }
    if ((container == WorkspaceContainer::BottomStrip &&
         descriptor.get().category != PaneCategory::Utility) ||
        container == WorkspaceContainer::MainWorkArea) {
        return SessionError<WorkspaceAcceptedState>(
            "Workspace Container recovery does not accept this Pane category");
    }
    WorkspaceAcceptedState candidate = accepted;
    RemoveHiddenPane(candidate, hiddenPaneIndex);
    DUCT_TRY_ASSIGN(auto root, candidate.layout.nodes.AddNode(
                                   WorkspacePaneGroup{.tabs = {pane}, .activePane = pane}));
    switch (container) {
    case WorkspaceContainer::LeftSide:
        if (candidate.anchors.leftSideRoot.has_value()) {
            return SessionError<WorkspaceAcceptedState>(
                "Workspace left side recovery requires an absent container");
        }
        candidate.anchors.leftSideRoot = root;
        break;
    case WorkspaceContainer::RightSide:
        if (candidate.anchors.rightSideRoot.has_value()) {
            return SessionError<WorkspaceAcceptedState>(
                "Workspace right side recovery requires an absent container");
        }
        candidate.anchors.rightSideRoot = root;
        break;
    case WorkspaceContainer::BottomStrip:
        if (candidate.anchors.bottomStrip.root.has_value()) {
            return SessionError<WorkspaceAcceptedState>(
                "Bottom Strip recovery requires an absent container");
        }
        candidate.anchors.bottomStrip.root = root;
        break;
    case WorkspaceContainer::MainWorkArea:
    default:
        return SessionError<WorkspaceAcceptedState>(
            "Workspace Container recovery identity is invalid");
    }
    return FinalizeShowCandidate(std::move(candidate), paneRegistry, geometry, sizeTier);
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

} // namespace

WorkspaceSession::WorkspaceSession(WorkspaceAcceptedState accepted,
                                               const FrozenPaneRegistry& paneRegistry)
    : paneRegistry_(&paneRegistry), accepted_(std::move(accepted)) {}

auto WorkspaceSession::Create(WorkspaceAcceptedState accepted,
                                    const FrozenPaneRegistry& paneRegistry)
    -> Result<WorkspaceSession> {
    DUCT_TRY(ValidateWorkspaceAcceptedState(accepted, paneRegistry));
    WorkspaceSession session(std::move(accepted), paneRegistry);
    for (auto& floatingRoot : session.accepted_.layout.floatingRoots) {
        if (floatingRoot.windowId.IsValid()) {
            if (floatingRoot.windowId.Value() == std::numeric_limits<std::uint64_t>::max()) {
                return SessionError<WorkspaceSession>(
                    "Workspace floating Window identity exhausted the process-local range");
            }
            session.nextFloatingWindowId_ =
                std::max(session.nextFloatingWindowId_, floatingRoot.windowId.Value() + 1U);
            continue;
        }
        DUCT_TRY_ASSIGN(floatingRoot.windowId, session.AllocateFloatingWindowId());
    }
    DUCT_TRY(ValidateWorkspaceAcceptedState(session.accepted_, paneRegistry));
    return Result<WorkspaceSession>::Ok(std::move(session));
}

auto WorkspaceSession::AllocateFloatingWindowId() -> Result<FloatingWindowId> {
    if (nextFloatingWindowId_ == 0 ||
        nextFloatingWindowId_ == std::numeric_limits<std::uint64_t>::max()) {
        return SessionError<FloatingWindowId>(
            "Workspace floating Window identity range is exhausted");
    }
    return Result<FloatingWindowId>::Ok(FloatingWindowId{nextFloatingWindowId_++});
}

auto WorkspaceSession::ActivatePaneTab(const ActivatePaneTabIntent& intent)
    -> Result<void> {
    if (intent.baseRevision != revision_) {
        return SessionError<void>("Workspace Pane activation is based on a stale revision");
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return SessionError<void>("Workspace Pane activation requires an idle initialized Session");
    }
    WorkspaceAcceptedState candidate = accepted_;
    DUCT_TRY(ActivateWorkspacePaneTab(candidate.layout, intent.paneGroup, intent.pane));
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, *paneRegistry_));
    return AcceptCandidate(std::move(candidate));
}

auto WorkspaceSession::ClosePane(const ClosePaneIntent& intent,
                                       const WorkspaceGeometry& geometry) -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return SessionError<void>("Workspace Pane close is based on stale geometry");
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return SessionError<void>("Workspace Pane close requires an idle initialized Session");
    }
    DUCT_TRY_ASSIGN(auto descriptor, paneRegistry_->Find(intent.pane));
    if (!HasCapability(descriptor.get().capabilities, PaneCapabilities::Close)) {
        return SessionError<void>("Workspace Pane does not have close capability");
    }
    DUCT_TRY_ASSIGN(auto location, FindVisiblePaneLocation(accepted_.layout, intent.pane));

    WorkspaceAcceptedState candidate = accepted_;
    bool closesBottomStrip = false;
    bool closesLeftSide = false;
    bool closesRightSide = false;
    if (candidate.anchors.bottomStrip.root.has_value()) {
        DUCT_TRY_ASSIGN(auto paneBelongsToBottomStrip,
                        WorkspaceSubtreeContainsNode(candidate.layout,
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
                        WorkspaceSubtreeContainsNode(
                            candidate.layout, *candidate.anchors.leftSideRoot, location.paneGroup));
        if (paneBelongsToLeftSide) {
            DUCT_TRY_ASSIGN(auto paneCount,
                            CountPanesInTree(candidate.layout, *candidate.anchors.leftSideRoot));
            closesLeftSide = paneCount == 1U;
        }
    }
    if (candidate.anchors.rightSideRoot.has_value()) {
        DUCT_TRY_ASSIGN(auto paneBelongsToRightSide,
                        WorkspaceSubtreeContainsNode(candidate.layout,
                                                           *candidate.anchors.rightSideRoot,
                                                           location.paneGroup));
        if (paneBelongsToRightSide) {
            DUCT_TRY_ASSIGN(auto paneCount,
                            CountPanesInTree(candidate.layout, *candidate.anchors.rightSideRoot));
            closesRightSide = paneCount == 1U;
        }
    }
    if (!location.floatingRootIndex.has_value()) {
        DUCT_TRY_ASSIGN(auto removal, RemoveWorkspacePaneTab(
                                          candidate.layout, location.paneGroup, intent.pane));
        WorkspaceDockedPaneRecovery recovery;
        recovery.candidates.emplace_back(WorkspaceTabRecoveryCandidate{
            .paneGroup = removal.sourceGroup,
            .tabIndex = removal.sourceIndex,
        });
        if (removal.parentSplit.has_value()) {
            recovery.candidates.emplace_back(WorkspaceSplitRecoveryCandidate{
                .targetNode = removal.parentSplit->siblingNode,
                .axis = removal.parentSplit->axis,
                .placement = removal.parentSplit->placement,
                .firstChildRatio = removal.parentSplit->firstChildRatio,
            });
        }
        if (closesBottomStrip) {
            recovery.candidates.emplace_back(WorkspaceContainerRecoveryCandidate{
                .container = WorkspaceContainer::BottomStrip});
        } else if (closesLeftSide) {
            recovery.candidates.emplace_back(WorkspaceContainerRecoveryCandidate{
                .container = WorkspaceContainer::LeftSide});
        } else if (closesRightSide) {
            recovery.candidates.emplace_back(WorkspaceContainerRecoveryCandidate{
                .container = WorkspaceContainer::RightSide});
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
                    WorkspaceVisibleFloatingRecoveryPlacement{.root = floatingRoot.root},
            });
            recoveryGroupIndex = candidate.hidden.floatingGroups.size() - 1U;
        }
        const auto recoveryGroupId = candidate.hidden.floatingGroups[*recoveryGroupIndex].id;
        DUCT_TRY_ASSIGN(auto removal, RemoveWorkspacePaneTab(
                                          candidate.layout, location.paneGroup, intent.pane));
        (void)removal;
        candidate.hidden.panes.push_back({
            .pane = intent.pane,
            .recovery = WorkspaceFloatingPaneRecovery{.group = recoveryGroupId},
        });
        if (visiblePaneCount == 1U) {
            candidate.hidden.floatingGroups[*recoveryGroupIndex].placement =
                WorkspaceStoredFloatingRecoveryPlacement{
                    .logicalRect = floatingRoot.logicalRect,
                };
        }
    }

    DUCT_TRY(FinalizeWorkspaceCommand(candidate, *paneRegistry_));
    DUCT_TRY(ValidateCommandGeometry(candidate, *paneRegistry_, geometry, intent.sizeTier));
    return AcceptCandidate(std::move(candidate));
}

auto WorkspaceSession::ShowPane(const ShowPaneIntent& intent,
                                      const WorkspaceGeometry& geometry,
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

    if (const auto* docked = std::get_if<WorkspaceDockedPaneRecovery>(&recovery)) {
        for (const auto& recoveryCandidate : docked->candidates) {
            auto prepared = std::visit(
                [&](const auto& typedRecovery) -> Result<WorkspaceAcceptedState> {
                    using Recovery = std::decay_t<decltype(typedRecovery)>;
                    if constexpr (std::is_same_v<Recovery, WorkspaceTabRecoveryCandidate>) {
                        WorkspaceAcceptedState candidate = accepted_;
                        RemoveHiddenPane(candidate, *hiddenPaneIndex);
                        const SceneDockTarget target = SceneDockPaneTarget{
                            .paneGroup = typedRecovery.paneGroup,
                            .placement = SceneDockPlacement::Tab,
                        };
                        DUCT_TRY_ASSIGN(const auto availability,
                                        EvaluateSceneDockPolicy(
                                            accepted_.layout, accepted_.anchors, *paneRegistry_,
                                            {.movingPanes = movingPanes, .target = target}));
                        if (availability == SceneDockAvailability::Unavailable) {
                            return SessionError<WorkspaceAcceptedState>(
                                "Workspace recovery Tab target is unavailable");
                        }
                        DUCT_TRY(InsertWorkspacePaneTab(candidate.layout,
                                                              typedRecovery.paneGroup, intent.pane,
                                                              typedRecovery.tabIndex));
                        return FinalizeShowCandidate(std::move(candidate), *paneRegistry_, geometry,
                                                     intent.sizeTier);
                    } else if constexpr (std::is_same_v<Recovery,
                                                        WorkspaceSplitRecoveryCandidate>) {
                        WorkspaceAcceptedState candidate = accepted_;
                        RemoveHiddenPane(candidate, *hiddenPaneIndex);
                        DUCT_TRY_ASSIGN(auto target,
                                        ClassifyRecoveryTarget(accepted_, typedRecovery));
                        DUCT_TRY_ASSIGN(const auto availability,
                                        EvaluateSceneDockPolicy(
                                            accepted_.layout, accepted_.anchors, *paneRegistry_,
                                            {.movingPanes = movingPanes, .target = target}));
                        if (availability == SceneDockAvailability::Unavailable) {
                            return SessionError<WorkspaceAcceptedState>(
                                "Workspace recovery split target is unavailable");
                        }
                        DUCT_TRY_ASSIGN(auto applied,
                                        SplitWorkspacePane(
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
        const auto& floating = std::get<WorkspaceFloatingPaneRecovery>(recovery);
        if (HasCapability(descriptor.get().capabilities, PaneCapabilities::Float)) {
            const auto recoveryGroupIndex =
                FindFloatingRecoveryGroup(accepted_.hidden, floating.group);
            if (recoveryGroupIndex.has_value()) {
                WorkspaceAcceptedState candidate = accepted_;
                RemoveHiddenPane(candidate, *hiddenPaneIndex);
                std::array<WorkspaceNodeId, 1> discardedEmptyPaneTrees{};
                std::span<const WorkspaceNodeId> discardedEmptyPaneTreeSpan;
                auto& recoveryGroup = candidate.hidden.floatingGroups[*recoveryGroupIndex];
                std::unordered_set<std::string> hiddenPaneKeys;
                for (const auto& hiddenPane : candidate.hidden.panes) {
                    const auto* paneRecovery =
                        std::get_if<WorkspaceFloatingPaneRecovery>(&hiddenPane.recovery);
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
                        std::get_if<WorkspaceStoredFloatingRecoveryPlacement>(
                            &recoveryGroup.placement)) {
                    DUCT_TRY_ASSIGN(auto windowId, AllocateFloatingWindowId());
                    candidate.layout.floatingRoots.push_back({
                        .windowId = windowId,
                        .root = *projectedRoot,
                        .logicalRect = stored->logicalRect,
                    });
                } else {
                    const auto* visible =
                        std::get_if<WorkspaceVisibleFloatingRecoveryPlacement>(
                            &recoveryGroup.placement);
                    const auto floatingRoot =
                        visible == nullptr
                            ? candidate.layout.floatingRoots.end()
                            : std::ranges::find(candidate.layout.floatingRoots, visible->root,
                                                &WorkspaceFloatingRoot::root);
                    if (floatingRoot == candidate.layout.floatingRoots.end()) {
                        return SessionError<void>(
                            "Workspace floating recovery visible root no longer exists");
                    }
                    const auto oldRoot = floatingRoot->root;
                    DUCT_TRY(ClearWorkspacePaneTree(candidate.layout, oldRoot));
                    floatingRoot->root = *projectedRoot;
                    discardedEmptyPaneTrees.front() = oldRoot;
                    discardedEmptyPaneTreeSpan = discardedEmptyPaneTrees;
                }

                if (hiddenPaneKeys.empty()) {
                    candidate.hidden.floatingGroups.erase(
                        candidate.hidden.floatingGroups.begin() +
                        static_cast<std::ptrdiff_t>(*recoveryGroupIndex));
                } else {
                    recoveryGroup.placement =
                        WorkspaceVisibleFloatingRecoveryPlacement{.root = *projectedRoot};
                }
                auto prepared =
                    FinalizeShowCandidate(std::move(candidate), *paneRegistry_, geometry,
                                          intent.sizeTier, discardedEmptyPaneTreeSpan);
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

    if (descriptor.get().category == PaneCategory::Utility &&
        accepted_.anchors.bottomStrip.root.has_value()) {
        auto targetGroup =
            FindFirstPaneGroupInTree(accepted_.layout, *accepted_.anchors.bottomStrip.root);
        if (targetGroup.IsOk()) {
            const auto* targetNode = FindNode(accepted_.layout, targetGroup.Unwrap());
            const auto& target = std::get<WorkspacePaneGroup>(targetNode->content);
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

    if (descriptor.get().category == PaneCategory::Panel &&
        accepted_.anchors.rightSideRoot.has_value()) {
        auto targetGroup =
            FindFirstPaneGroupInTree(accepted_.layout, *accepted_.anchors.rightSideRoot);
        if (targetGroup.IsOk()) {
            const auto* targetNode = FindNode(accepted_.layout, targetGroup.Unwrap());
            const auto& target = std::get<WorkspacePaneGroup>(targetNode->content);
            auto prepared = PrepareTabShowCandidate(accepted_, *hiddenPaneIndex, intent.pane,
                                                    targetGroup.Unwrap(), target.tabs.size(),
                                                    *paneRegistry_, geometry, intent.sizeTier);
            if (prepared.IsOk()) {
                return AcceptCandidate(std::move(prepared).Unwrap());
            }
        }
    }

    const auto container = descriptor.get().category == PaneCategory::Utility
                               ? WorkspaceContainer::BottomStrip
                               : WorkspaceContainer::RightSide;
    auto prepared =
        PrepareContainerShowCandidate(accepted_, *hiddenPaneIndex, intent.pane, container,
                                      *paneRegistry_, geometry, intent.sizeTier);
    if (prepared.IsErr()) {
        return Result<void>::Err(std::move(prepared).TakeError());
    }
    return AcceptCandidate(std::move(prepared).Unwrap());
}

auto WorkspaceSession::ResetWorkspace(const ResetWorkspaceLayoutIntent& intent,
                                            const WorkspaceGeometry& geometry,
                                            const SceneWorkspacePaneKeys& paneKeys,
                                            const SceneWorkspaceLayoutMetrics& metrics)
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
    WorkspaceAcceptedState candidate{
        .layout = std::move(defaults.layout),
        .anchors = defaults.anchors,
        .toolStation = WorkspaceToolStationState{},
    };
    const auto isBuiltInPane = [&](const PaneStableKey& pane) {
        return pane == paneKeys.hierarchy || pane == paneKeys.inspector ||
               pane == paneKeys.assetBrowser || pane == paneKeys.console || pane == paneKeys.output;
    };
    for (const auto& descriptor : paneRegistry_->Descriptors()) {
        if (!isBuiltInPane(descriptor.stableKey)) {
            candidate.hidden.panes.push_back({
                .pane = descriptor.stableKey,
                .recovery = WorkspaceDockedPaneRecovery{},
            });
        }
    }

    DUCT_TRY(FinalizeWorkspaceCommand(candidate, *paneRegistry_));
    DUCT_TRY(ValidateCommandGeometry(candidate, *paneRegistry_, geometry, intent.sizeTier));
    return AcceptCandidate(std::move(candidate));
}

auto WorkspaceSession::PressResize(const PressWorkspaceResizeIntent& intent,
                                         const WorkspaceGeometry& geometry) -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return SessionError<void>("Workspace resize press is based on stale geometry");
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr ||
        !PointIsFinite(intent.pointer)) {
        return SessionError<void>("Workspace resize press requires an idle initialized Session");
    }
    if (const auto* tree = std::get_if<TreeSplitterTarget>(&intent.target)) {
        const auto splitter = std::ranges::find(geometry.tree.splitters, tree->splitNode,
                                                &WorkspaceSplitterGeometry::splitNodeId);
        if (splitter == geometry.tree.splitters.end()) {
            return SessionError<void>("Workspace resize references an absent tree splitter");
        }
        if (accepted_.anchors.bottomStrip.root.has_value() &&
            accepted_.anchors.bottomStrip.collapsed) {
            DUCT_TRY_ASSIGN(const bool inStrip,
                            WorkspaceSubtreeContainsNode(accepted_.layout,
                                                               *accepted_.anchors.bottomStrip.root,
                                                               tree->splitNode));
            if (inStrip) {
                return SessionError<void>(
                    "Bottom Strip splitters are frozen while the strip is collapsed");
            }
        }
    } else if (const auto* shell = std::get_if<ShellSplitterTarget>(&intent.target)) {
        if (!IsShellSplitter(shell->splitter) ||
            std::ranges::find(geometry.shellSplitters, shell->splitter,
                              &WorkspaceShellSplitterGeometry::splitter) ==
                geometry.shellSplitters.end()) {
            return SessionError<void>("Workspace resize references an absent shell splitter");
        }
        if (shell->splitter == WorkspaceShellSplitter::BottomStrip &&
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

auto WorkspaceSession::MoveResize(const MoveWorkspaceResizeIntent& intent)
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

    WorkspaceAcceptedState candidate = gesture->baseAccepted;
    const auto& geometry = gesture->baseGeometry;
    const float deltaX = intent.pointer.x - gesture->pressPointer.x;
    const float deltaY = intent.pointer.y - gesture->pressPointer.y;
    if (const auto* tree = std::get_if<TreeSplitterTarget>(&gesture->feedback.target)) {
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
            DUCT_TRY(SetWorkspaceSplitRatio(candidate.layout, tree->splitNode, ratio));
        } else {
            DUCT_TRY_ASSIGN(const auto localRect, FindNodeGeometryRect(geometry, localSide->root));
            DUCT_TRY_ASSIGN(const float sideDelta, SideDelta(localSide->edge, deltaX));
            const bool hasOuter = localSide->edge == SceneDockEdge::Left
                                      ? gesture->baseAccepted.anchors.leftSideRoot.has_value()
                                      : gesture->baseAccepted.anchors.rightSideRoot.has_value();
            float desiredWidth = localRect.width + sideDelta;
            if (hasOuter) {
                DUCT_TRY_ASSIGN(const float outerWidth, OuterSideWidth(geometry, localSide->edge));
                desiredWidth = (localRect.width + outerWidth + sideDelta) * 0.5F;
                const auto* range = SideExtentRange(geometry, localSide->edge);
                if (range == nullptr) {
                    return SessionError<void>("Workspace resize lost its Outer Side range");
                }
                desiredWidth = std::clamp(desiredWidth, range->minimum, range->maximum);
            }
            DUCT_TRY(SetSideRememberedWidth(candidate.anchors, localSide->edge,
                                            desiredWidth / geometry.uiScale.Value()));
            DUCT_TRY_ASSIGN(
                const float resolvedWidth,
                SetLocalSideWidth(candidate, *paneRegistry_, geometry, *localSide, desiredWidth));
            DUCT_TRY(SetSideRememberedWidth(candidate.anchors, localSide->edge,
                                            resolvedWidth / geometry.uiScale.Value()));
        }
    } else if (const auto* shell =
                   std::get_if<ShellSplitterTarget>(&gesture->feedback.target)) {
        if (shell->splitter == WorkspaceShellSplitter::BottomStrip) {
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
                std::clamp(desiredHeight, range.minimum, range.maximum) / geometry.uiScale.Value();
        } else {
            const SceneDockEdge edge = shell->splitter == WorkspaceShellSplitter::LeftSide
                                           ? SceneDockEdge::Left
                                           : SceneDockEdge::Right;
            DUCT_TRY_ASSIGN(const float baseWidth, OuterSideWidth(geometry, edge));
            DUCT_TRY_ASSIGN(const float sideDelta, SideDelta(edge, deltaX));
            const auto* range = SideExtentRange(geometry, edge);
            if (range == nullptr) {
                return SessionError<void>("Workspace resize lost its Outer Side range");
            }
            float desiredWidth = std::clamp(baseWidth + sideDelta, range->minimum, range->maximum);
            DUCT_TRY(SetSideRememberedWidth(candidate.anchors, edge,
                                            desiredWidth / geometry.uiScale.Value()));
            DUCT_TRY_ASSIGN(const auto localColumns, CollectLocalSideColumns(candidate));
            for (const auto& column : localColumns) {
                if (column.edge == edge) {
                    DUCT_TRY_ASSIGN(desiredWidth,
                                    SetLocalSideWidth(candidate, *paneRegistry_, geometry, column,
                                                      desiredWidth));
                    DUCT_TRY(SetSideRememberedWidth(candidate.anchors, edge,
                                                    desiredWidth / geometry.uiScale.Value()));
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

auto WorkspaceSession::ReleaseResize(const ReleaseWorkspaceResizeIntent& intent)
    -> Result<void> {
    if (!std::holds_alternative<ResizeGesture>(gesture_) || intent.acceptedRevision != revision_) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    CancelWorkspaceGesture();
    return Result<void>::Ok();
}

auto WorkspaceSession::ResolveDockGestureHit(const WorkspaceLayout& layout,
                                                   const WorkspaceGeometry& geometry,
                                                   WorkspaceLogicalPoint pointer,
                                                   WorkspaceHostId pointerHost,
                                                   const FrozenPaneRegistry& paneRegistry,
                                                   PaneCategory movingCategory)
    -> Result<std::optional<DockGestureHit>> {
    if (pointerHost.kind == WorkspaceHostKind::Primary &&
        PointInRect(geometry.scopes.viewportDockHost, pointer)) {
        return Result<std::optional<DockGestureHit>>::Ok(DockGestureHit{ViewportDockGestureHit{}});
    }
    if (pointerHost.kind == WorkspaceHostKind::Outside) {
        return Result<std::optional<DockGestureHit>>::Ok(std::nullopt);
    }

    const auto belongsToHost = [&](WorkspaceNodeId node) -> Result<bool> {
        std::optional<FloatingWindowId> floatingOwner;
        for (const auto& floatingRoot : layout.floatingRoots) {
            DUCT_TRY_ASSIGN(const auto contains,
                            WorkspaceSubtreeContainsNode(layout, floatingRoot.root, node));
            if (contains) {
                floatingOwner = floatingRoot.windowId;
                break;
            }
        }
        if (pointerHost.kind == WorkspaceHostKind::Primary) {
            return Result<bool>::Ok(!floatingOwner.has_value());
        }
        if (pointerHost.kind == WorkspaceHostKind::Floating) {
            return Result<bool>::Ok(pointerHost.floatingWindow.IsValid() &&
                                    floatingOwner == pointerHost.floatingWindow);
        }
        return Result<bool>::Ok(false);
    };

    std::optional<WorkspaceNodeId> hovered;
    float hoveredArea = 0.0F;
    for (const auto& nodeGeometry : geometry.tree.nodes) {
        const auto* node = FindNode(layout, nodeGeometry.nodeId);
        if (node == nullptr || !std::holds_alternative<WorkspacePaneGroup>(node->content) ||
            !PointInRect(nodeGeometry.rect, pointer)) {
            continue;
        }
        DUCT_TRY_ASSIGN(const auto belongs, belongsToHost(nodeGeometry.nodeId));
        if (!belongs) {
            continue;
        }
        const float area = nodeGeometry.rect.width * nodeGeometry.rect.height;
        if (!hovered.has_value() || area < hoveredArea) {
            hovered = nodeGeometry.nodeId;
            hoveredArea = area;
        }
    }
    if (hovered.has_value()) {
        DUCT_TRY_ASSIGN(const auto hoveredCategory,
                        PaneGroupCategory(layout, paneRegistry, *hovered));
        if (hoveredCategory == movingCategory) {
            return Result<std::optional<DockGestureHit>>::Ok(
                DockGestureHit{PaneLeafDockGestureHit{.paneGroup = *hovered}});
        }
    }
    return Result<std::optional<DockGestureHit>>::Ok(std::nullopt);
}

auto WorkspaceSession::PressPaneTab(const PressPaneTabIntent& intent) -> Result<void> {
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
                                  : std::get_if<WorkspacePaneGroup>(&sourceNode->content);
    if (sourceGroup == nullptr ||
        std::ranges::find(sourceGroup->tabs, intent.pane) == sourceGroup->tabs.end()) {
        return SessionError<void>("Pane Tab press Pane does not belong to its source group");
    }

    CancelWorkspaceGesture();
    gesture_ = PaneTabGesture{
        .feedback =
            {
                .state = WorkspaceGestureState::Pressed,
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

auto WorkspaceSession::ResolveHostDock(const WorkspaceGeometry& geometry,
                                             WorkspaceNodeId sourceGroup,
                                             std::span<const PaneStableKey> movingPanes,
                                             bool moveGroup,
                                             WorkspaceLogicalPoint pointer) const
    -> Result<PaneDragProposal> {
    PaneDragProposal proposal{};
    const PaneDragPayload payload{
        .kind = moveGroup ? PaneDragKind::Group : PaneDragKind::Tab,
        .sourceGroup = sourceGroup,
        .panes = movingPanes,
    };
    std::vector<SceneDockTarget> approved;
    std::vector<PreparedPaneDockSplit> preparedSplits;
    approved.reserve(kHostDockTargets.size());
    preparedSplits.reserve(kHostDockTargets.size());
    for (const auto& target : kHostDockTargets) {
        const auto edgeTarget = std::get<SceneDockEdgeTarget>(target);
        DUCT_TRY_ASSIGN(auto prepared, PreparePaneEdgeDock(accepted_, *paneRegistry_, geometry,
                                                           payload, edgeTarget));
        if (!prepared.has_value()) {
            continue;
        }
        auto split = std::move(*prepared);
        approved.push_back(split.target);
        preparedSplits.push_back(std::move(split));
    }
    DUCT_TRY_ASSIGN(auto selection,
                    ResolveDockTargetSelection(geometry, kHostDockTargets, approved, pointer));
    proposal.dockTargets = std::move(selection.dockTargets);
    if (!selection.hitTarget.has_value()) {
        return Result<PaneDragProposal>::Ok(std::move(proposal));
    }
    DUCT_TRY_ASSIGN(auto split, TakePreparedDockSplit(
                                    preparedSplits, selection.hitTarget->target,
                                    "Directional Pane Target has no prepared Workspace candidate"));
    proposal.highlightedTarget = split.target;
    proposal.preview = split.preview;
    proposal.preparedAction = PreparedPaneAction{PreparedPaneSplit{
        .candidate = std::move(split.candidate),
        .target = split.target,
    }};
    return Result<PaneDragProposal>::Ok(std::move(proposal));
}

auto WorkspaceSession::ResolvePaneDock(const WorkspaceGeometry& geometry,
                                             WorkspaceNodeId sourceGroup,
                                             std::span<const PaneStableKey> movingPanes,
                                             bool moveGroup, WorkspaceNodeId hoveredGroup,
                                             WorkspaceLogicalPoint pointer) const
    -> Result<PaneDragProposal> {
    PaneDragProposal proposal{};
    const PaneDragPayload payload{
        .kind = moveGroup ? PaneDragKind::Group : PaneDragKind::Tab,
        .sourceGroup = sourceGroup,
        .panes = movingPanes,
    };
    DUCT_TRY(ValidatePaneDrag(payload));
    const auto* hoveredNode = FindNode(accepted_.layout, hoveredGroup);
    const auto* hovered = hoveredNode == nullptr
                              ? nullptr
                              : std::get_if<WorkspacePaneGroup>(&hoveredNode->content);
    if (hovered == nullptr ||
        (hoveredGroup == sourceGroup && (moveGroup || hovered->tabs.size() <= 1U))) {
        return Result<PaneDragProposal>::Ok(std::move(proposal));
    }

    const auto publishedTargets = PaneLeafTargets(hoveredGroup);
    std::optional<PreparedPaneInsertState> preparedInsert;
    std::vector<SceneDockTarget> approved;
    approved.reserve(kPaneLeafSplitPlacements.size() + 1U);
    if (hoveredGroup != sourceGroup) {
        const SceneDockTarget tabTarget{SceneDockPaneTarget{
            .paneGroup = hoveredGroup,
            .placement = SceneDockPlacement::Tab,
        }};
        DUCT_TRY_ASSIGN(auto resolvedTabTarget,
                        ResolveWorkspaceDockTargets(geometry, publishedTargets));
        const auto targetGeometry = std::ranges::find(resolvedTabTarget, tabTarget,
                                                      &WorkspaceDockTargetGeometry::target);
        if (targetGeometry != resolvedTabTarget.end()) {
            const auto insertion =
                ResolveTabInsertIndex(targetGeometry->hitRect, pointer, hovered->tabs.size());
            DUCT_TRY_ASSIGN(auto prepared, PreparePaneInsert(accepted_, *paneRegistry_, geometry,
                                                             payload, hoveredGroup, insertion));
            if (prepared.has_value()) {
                approved.push_back(tabTarget);
                preparedInsert = std::move(*prepared);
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
        DUCT_TRY_ASSIGN(auto prepared,
                        PreparePaneSplit(accepted_, *paneRegistry_, geometry, payload, target));
        if (!prepared.has_value()) {
            continue;
        }
        auto split = std::move(*prepared);
        approved.push_back(split.target);
        preparedSplits.push_back(std::move(split));
    }

    DUCT_TRY_ASSIGN(auto selection,
                    ResolveDockTargetSelection(geometry, publishedTargets, approved, pointer));
    proposal.dockTargets = std::move(selection.dockTargets);
    if (!selection.hitTarget.has_value()) {
        return Result<PaneDragProposal>::Ok(std::move(proposal));
    }
    const auto& hitTarget = *selection.hitTarget;

    if (const auto* paneTarget = std::get_if<SceneDockPaneTarget>(&hitTarget.target);
        paneTarget != nullptr && paneTarget->placement == SceneDockPlacement::Tab) {
        if (!preparedInsert.has_value()) {
            return Result<PaneDragProposal>::Ok(std::move(proposal));
        }
        auto insert = std::move(*preparedInsert);
        proposal.destinationPaneGroup = insert.destinationPaneGroup;
        proposal.destinationIndex = insert.destinationIndex;
        proposal.highlightedTarget = hitTarget.target;
        proposal.preparedAction = PreparedPaneAction{PreparedPaneInsert{
            .candidate = std::move(insert.candidate),
            .destinationPaneGroup = insert.destinationPaneGroup,
            .destinationIndex = insert.destinationIndex,
        }};
        return Result<PaneDragProposal>::Ok(std::move(proposal));
    }

    DUCT_TRY_ASSIGN(auto split, TakePreparedDockSplit(
                                    preparedSplits, hitTarget.target,
                                    "Directional Pane Target has no prepared Workspace candidate"));
    proposal.highlightedTarget = split.target;
    proposal.preview = split.preview;
    proposal.preparedAction = PreparedPaneAction{PreparedPaneSplit{
        .candidate = std::move(split.candidate),
        .target = split.target,
    }};
    return Result<PaneDragProposal>::Ok(std::move(proposal));
}

auto WorkspaceSession::ResolvePaneTabProposal(const MovePaneTabIntent& intent,
                                                    const WorkspaceGeometry* geometry,
                                                    const PaneTabGesture& gesture) const
    -> Result<PaneDragProposal> {
    PaneDragProposal proposal{.destinationIndex = intent.destinationIndex};
    const std::array movingPanes{gesture.feedback.pane};
    const PaneDragPayload payload{
        .kind = PaneDragKind::Tab,
        .sourceGroup = gesture.feedback.sourcePaneGroup,
        .panes = movingPanes,
    };

    if (intent.destinationPaneGroup.has_value()) {
        if (!intent.destinationIndex.has_value() || paneRegistry_ == nullptr ||
            geometry == nullptr ||
            gesture.feedback.state != WorkspaceGestureState::Dragging) {
            return Result<PaneDragProposal>::Ok(std::move(proposal));
        }
        DUCT_TRY_ASSIGN(auto prepared,
                        PreparePaneInsert(accepted_, *paneRegistry_, *geometry, payload,
                                          *intent.destinationPaneGroup, *intent.destinationIndex));
        if (!prepared.has_value()) {
            return Result<PaneDragProposal>::Ok(std::move(proposal));
        }
        auto insert = std::move(*prepared);
        proposal.destinationPaneGroup = insert.destinationPaneGroup;
        proposal.destinationIndex = insert.destinationIndex;
        proposal.preparedAction = PreparedPaneAction{PreparedPaneInsert{
            .candidate = std::move(insert.candidate),
            .destinationPaneGroup = insert.destinationPaneGroup,
            .destinationIndex = insert.destinationIndex,
        }};
        return Result<PaneDragProposal>::Ok(std::move(proposal));
    }

    if (!intent.destinationIndex.has_value()) {
        if (geometry == nullptr || paneRegistry_ == nullptr ||
            gesture.feedback.state != WorkspaceGestureState::Dragging) {
            return Result<PaneDragProposal>::Ok(std::move(proposal));
        }

        DUCT_TRY_ASSIGN(const auto movingCategory,
                        MovingPaneCategory(*paneRegistry_, gesture.feedback.pane));
        DUCT_TRY_ASSIGN(auto gestureHit,
                        ResolveDockGestureHit(accepted_.layout, *geometry, intent.pointer,
                                              intent.pointerHost, *paneRegistry_, movingCategory));
        if (!gestureHit.has_value()) {
            return Result<PaneDragProposal>::Ok(std::move(proposal));
        }

        if (std::holds_alternative<ViewportDockGestureHit>(*gestureHit)) {
            return ResolveHostDock(*geometry, gesture.feedback.sourcePaneGroup, movingPanes, false,
                                   intent.pointer);
        }
        return ResolvePaneDock(*geometry, gesture.feedback.sourcePaneGroup, movingPanes, false,
                               std::get<PaneLeafDockGestureHit>(*gestureHit).paneGroup,
                               intent.pointer);
    }

    const auto* sourceNode = FindNode(accepted_.layout, gesture.feedback.sourcePaneGroup);
    const auto* sourceGroup = sourceNode == nullptr
                                  ? nullptr
                                  : std::get_if<WorkspacePaneGroup>(&sourceNode->content);
    if (sourceGroup == nullptr || *intent.destinationIndex >= sourceGroup->tabs.size()) {
        return SessionError<PaneDragProposal>("Pane Tab insertion is outside its source group");
    }
    const auto source = std::ranges::find(sourceGroup->tabs, gesture.feedback.pane);
    if (source == sourceGroup->tabs.end()) {
        return SessionError<PaneDragProposal>("Pane Tab insertion source is no longer available");
    }
    const auto sourceIndex = static_cast<std::size_t>(source - sourceGroup->tabs.begin());
    if (sourceIndex == *intent.destinationIndex) {
        return Result<PaneDragProposal>::Ok(std::move(proposal));
    }

    WorkspaceAcceptedState candidate = accepted_;
    auto moved = MoveWorkspacePaneTab(candidate.layout, gesture.feedback.sourcePaneGroup,
                                            gesture.feedback.pane, *intent.destinationIndex);
    if (moved.IsErr()) {
        return Result<PaneDragProposal>::Err(std::move(moved).TakeError());
    }
    auto finalized = FinalizeWorkspaceCommand(candidate, *paneRegistry_);
    if (finalized.IsErr()) {
        return Result<PaneDragProposal>::Err(std::move(finalized).TakeError());
    }
    proposal.preparedAction = PreparedPaneAction{PreparedPaneTabReorder{
        .candidate = std::move(candidate),
        .destinationIndex = *intent.destinationIndex,
    }};
    return Result<PaneDragProposal>::Ok(std::move(proposal));
}

auto WorkspaceSession::MovePaneTab(const MovePaneTabIntent& intent,
                                         const WorkspaceGeometry* geometry) -> Result<void> {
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
    if (gesture.feedback.state == WorkspaceGestureState::Pressed) {
        const float deltaX = intent.pointer.x - gesture.pressPointer.x;
        const float deltaY = intent.pointer.y - gesture.pressPointer.y;
        const float threshold = gesture.dragThreshold;
        if (deltaX * deltaX + deltaY * deltaY <= threshold * threshold) {
            return Result<void>::Ok();
        }
        gesture.feedback.state = WorkspaceGestureState::Dragging;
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

auto WorkspaceSession::DetachPaneTab(const PaneTabGesture& gesture,
                                           WorkspaceLogicalPoint pointer,
                                           const WorkspaceGeometry& geometry)
    -> Result<void> {
    if (paneRegistry_ == nullptr) {
        return SessionError<void>("Pane Tab detach requires an initialized Pane registry");
    }
    DUCT_TRY_ASSIGN(auto descriptor, paneRegistry_->Find(gesture.feedback.pane));
    if (!HasCapability(descriptor.get().capabilities, PaneCapabilities::Float)) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }

    DUCT_TRY_ASSIGN(auto location,
                    FindVisiblePaneLocation(accepted_.layout, gesture.feedback.pane));
    if (location.floatingRootIndex.has_value() &&
        accepted_.layout.floatingRoots[*location.floatingRootIndex].root ==
            gesture.feedback.sourcePaneGroup) {
        const auto* sourceNode = FindNode(accepted_.layout, gesture.feedback.sourcePaneGroup);
        const auto* sourceGroup = sourceNode == nullptr
                                      ? nullptr
                                      : std::get_if<WorkspacePaneGroup>(&sourceNode->content);
        if (sourceGroup == nullptr) {
            return SessionError<void>("Pane Tab detach source group no longer exists");
        }
        if (sourceGroup->tabs.size() == 1U) {
            CancelWorkspaceGesture();
            return Result<void>::Ok();
        }
    }

    DUCT_TRY_ASSIGN(const auto sourceRect,
                    FindNodeGeometryRect(geometry, gesture.feedback.sourcePaneGroup));
    DUCT_TRY_ASSIGN(const auto sourceContract,
                    FindNodeContract(geometry, gesture.feedback.sourcePaneGroup));
    DUCT_TRY_ASSIGN(auto windowId, AllocateFloatingWindowId());
    WorkspaceAcceptedState candidate = accepted_;
    DUCT_TRY_ASSIGN(auto floatingRoot,
                    ExtractWorkspacePaneTab(
                        candidate.layout, gesture.feedback.sourcePaneGroup, gesture.feedback.pane));
    candidate.layout.floatingRoots.push_back({
        .windowId = windowId,
        .root = floatingRoot,
        .logicalRect = ResolveDetachedFloatingWindowRect(sourceRect, pointer, sourceContract),
    });
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, *paneRegistry_));
    DUCT_TRY_ASSIGN([[maybe_unused]] auto solved,
                    SolveCandidateGeometry(candidate, *paneRegistry_, geometry));
    return AcceptCandidate(std::move(candidate));
}

auto WorkspaceSession::ReleasePaneTab(const ReleasePaneTabIntent& intent,
                                            const WorkspaceGeometry* geometry)
    -> Result<void> {
    auto* paneTabGesture = std::get_if<PaneTabGesture>(&gesture_);
    if (paneTabGesture == nullptr || intent.baseRevision != revision_ ||
        intent.baseRevision != paneTabGesture->baseRevision) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }

    auto& gesture = *paneTabGesture;
    const auto feedback = gesture.feedback;
    if (feedback.state == WorkspaceGestureState::Pressed) {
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
                            WorkspaceSubtreeContainsNode(accepted_.layout,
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
                                      : std::get_if<WorkspacePaneGroup>(&sourceNode->content);
        if (sourceGroup != nullptr && sourceGroup->activePane == feedback.pane) {
            return Result<void>::Ok();
        }
        return ActivatePaneTab({.paneGroup = feedback.sourcePaneGroup,
                                .pane = feedback.pane,
                                .baseRevision = intent.baseRevision});
    }

    if (gesture.preparedAction.has_value()) {
        if (const auto* insert = std::get_if<PreparedPaneInsert>(&*gesture.preparedAction);
            insert != nullptr && feedback.destinationPaneGroup.has_value() &&
            insert->destinationPaneGroup == *feedback.destinationPaneGroup &&
            feedback.destinationIndex.has_value() &&
            insert->destinationIndex == *feedback.destinationIndex) {
            return AcceptCandidate(std::move(insert->candidate));
        }
        if (const auto* split = std::get_if<PreparedPaneSplit>(&*gesture.preparedAction);
            split != nullptr && feedback.highlightedTarget.has_value() &&
            split->target == *feedback.highlightedTarget) {
            return AcceptCandidate(std::move(split->candidate));
        }
    }
    if (feedback.state == WorkspaceGestureState::Dragging &&
        intent.pointerHost.kind == WorkspaceHostKind::Outside) {
        if (geometry == nullptr) {
            CancelWorkspaceGesture();
            return Result<void>::Ok();
        }
        return DetachPaneTab(gesture, intent.pointer, *geometry);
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

auto WorkspaceSession::PrepareBottomStripCoverage(
    BottomStripCoverage coverage, const WorkspaceGeometry& geometry) const
    -> Result<PreparedBottomStripCoverage> {
    if (paneRegistry_ == nullptr || !accepted_.anchors.bottomStrip.root.has_value()) {
        return SessionError<PreparedBottomStripCoverage>(
            "Bottom Strip coverage requires an initialized visible Bottom Strip");
    }

    WorkspaceAcceptedState candidate = accepted_;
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
    WorkspaceDockPreviewGeometry preview{
        .affectedRect = bottomStripRect,
        .incomingRect = bottomStripRect,
    };
    return Result<PreparedBottomStripCoverage>::Ok({
        .coverage = coverage,
        .candidate = std::move(candidate),
        .preview = std::move(preview),
    });
}

auto WorkspaceSession::PressBottomStripSpanGrip(
    const PressBottomStripSpanGripIntent& intent) -> Result<void> {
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
        .feedback = {.state = WorkspaceGestureState::Pressed, .pointer = intent.pointer},
        .pressPointer = intent.pointer,
        .dragThreshold = intent.dragThreshold,
        .baseRevision = intent.baseRevision,
    };
    return Result<void>::Ok();
}

auto WorkspaceSession::MoveBottomStripSpanGrip(
    const MoveBottomStripSpanGripIntent& intent, const WorkspaceGeometry& geometry)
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
    if (gesture->feedback.state == WorkspaceGestureState::Pressed) {
        const float deltaX = intent.pointer.x - gesture->pressPointer.x;
        const float deltaY = intent.pointer.y - gesture->pressPointer.y;
        const bool movedPastThreshold =
            deltaX * deltaX + deltaY * deltaY > gesture->dragThreshold * gesture->dragThreshold;
        const bool heldLongEnough =
            gesture->holdDurationSeconds >= kBottomStripSpanHoldDurationSeconds;
        if (!movedPastThreshold && !heldLongEnough) {
            return Result<void>::Ok();
        }
        gesture->feedback.state = WorkspaceGestureState::Dragging;
    }

    std::vector<PreparedBottomStripCoverage> prepared;
    const auto currentCoverage = accepted_.anchors.bottomStrip.coverage;
    prepared.reserve(kBottomStripCoverages.size() - 1U);
    for (const auto coverage : kBottomStripCoverages) {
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
                    ResolveBottomStripCoverageTargets(geometry, kBottomStripCoverages));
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

auto WorkspaceSession::ReleaseBottomStripSpanGrip(
    const ReleaseBottomStripSpanGripIntent& intent) -> Result<void> {
    auto* gesture = std::get_if<BottomStripSpanGesture>(&gesture_);
    if (gesture == nullptr || intent.baseRevision != revision_ ||
        gesture->baseRevision != revision_) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    if (gesture->feedback.state != WorkspaceGestureState::Dragging ||
        !gesture->feedback.highlightedCoverage.has_value() ||
        !gesture->preparedCoverage.has_value() ||
        gesture->preparedCoverage->coverage != *gesture->feedback.highlightedCoverage) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    return AcceptCandidate(std::move(gesture->preparedCoverage->candidate));
}

auto WorkspaceSession::PressPaneGroupDrag(const PressPaneGroupDragIntent& intent)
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
                .state = WorkspaceGestureState::Pressed,
                .sourcePaneGroup = intent.sourcePaneGroup,
                .pointer = intent.pointer,
            },
        .pressPointer = intent.pointer,
        .dragThreshold = intent.dragThreshold,
        .baseRevision = intent.baseRevision,
    };
    return Result<void>::Ok();
}

auto WorkspaceSession::ResolvePaneGroupProposal(const MovePaneGroupDragIntent& intent,
                                                      const WorkspaceGeometry* geometry,
                                                      const PaneGroupDragGesture& gesture) const
    -> Result<PaneDragProposal> {
    PaneDragProposal proposal{.destinationIndex = intent.destinationIndex};
    if (paneRegistry_ == nullptr) {
        return SessionError<PaneDragProposal>(
            "Pane group drag requires an initialized Pane registry");
    }
    DUCT_TRY_ASSIGN(auto movingPanes,
                    CollectGroupTabs(accepted_.layout, gesture.feedback.sourcePaneGroup));
    const PaneDragPayload payload{
        .kind = PaneDragKind::Group,
        .sourceGroup = gesture.feedback.sourcePaneGroup,
        .panes = movingPanes,
    };

    if (intent.destinationPaneGroup.has_value()) {
        if (!intent.destinationIndex.has_value() ||
            gesture.feedback.state != WorkspaceGestureState::Dragging ||
            *intent.destinationPaneGroup == gesture.feedback.sourcePaneGroup ||
            geometry == nullptr) {
            return Result<PaneDragProposal>::Ok(std::move(proposal));
        }
        DUCT_TRY_ASSIGN(auto prepared,
                        PreparePaneInsert(accepted_, *paneRegistry_, *geometry, payload,
                                          *intent.destinationPaneGroup, *intent.destinationIndex));
        if (!prepared.has_value()) {
            return Result<PaneDragProposal>::Ok(std::move(proposal));
        }
        auto insert = std::move(*prepared);
        proposal.destinationPaneGroup = insert.destinationPaneGroup;
        proposal.destinationIndex = insert.destinationIndex;
        proposal.preparedAction = PreparedPaneAction{PreparedPaneInsert{
            .candidate = std::move(insert.candidate),
            .destinationPaneGroup = insert.destinationPaneGroup,
            .destinationIndex = insert.destinationIndex,
        }};
        return Result<PaneDragProposal>::Ok(std::move(proposal));
    }

    if (geometry == nullptr || gesture.feedback.state != WorkspaceGestureState::Dragging) {
        return Result<PaneDragProposal>::Ok(std::move(proposal));
    }

    DUCT_TRY_ASSIGN(const auto movingCategory,
                    MovingPaneCategory(*paneRegistry_, movingPanes.front()));
    DUCT_TRY_ASSIGN(auto gestureHit,
                    ResolveDockGestureHit(accepted_.layout, *geometry, intent.pointer,
                                          intent.pointerHost, *paneRegistry_, movingCategory));
    if (!gestureHit.has_value()) {
        return Result<PaneDragProposal>::Ok(std::move(proposal));
    }

    if (std::holds_alternative<ViewportDockGestureHit>(*gestureHit)) {
        return ResolveHostDock(*geometry, gesture.feedback.sourcePaneGroup, movingPanes, true,
                               intent.pointer);
    }
    return ResolvePaneDock(*geometry, gesture.feedback.sourcePaneGroup, movingPanes, true,
                           std::get<PaneLeafDockGestureHit>(*gestureHit).paneGroup, intent.pointer);
}

auto WorkspaceSession::MovePaneGroupDrag(const MovePaneGroupDragIntent& intent,
                                               const WorkspaceGeometry* geometry)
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
    if (gesture.feedback.state == WorkspaceGestureState::Pressed) {
        const float deltaX = intent.pointer.x - gesture.pressPointer.x;
        const float deltaY = intent.pointer.y - gesture.pressPointer.y;
        const float threshold = gesture.dragThreshold;
        if (deltaX * deltaX + deltaY * deltaY <= threshold * threshold) {
            return Result<void>::Ok();
        }
        gesture.feedback.state = WorkspaceGestureState::Dragging;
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

auto WorkspaceSession::DetachPaneGroup(const PaneGroupDragGesture& gesture,
                                             WorkspaceLogicalPoint pointer,
                                             const WorkspaceGeometry& geometry)
    -> Result<void> {
    if (paneRegistry_ == nullptr) {
        return SessionError<void>("Pane group detach requires an initialized Pane registry");
    }
    DUCT_TRY_ASSIGN(auto panes,
                    CollectGroupTabs(accepted_.layout, gesture.feedback.sourcePaneGroup));
    for (const auto& pane : panes) {
        DUCT_TRY_ASSIGN(auto descriptor, paneRegistry_->Find(pane));
        if (!HasCapability(descriptor.get().capabilities, PaneCapabilities::Float)) {
            CancelWorkspaceGesture();
            return Result<void>::Ok();
        }
    }

    DUCT_TRY_ASSIGN(auto firstLocation, FindVisiblePaneLocation(accepted_.layout, panes.front()));
    if (firstLocation.floatingRootIndex.has_value() &&
        accepted_.layout.floatingRoots[*firstLocation.floatingRootIndex].root ==
            gesture.feedback.sourcePaneGroup) {
        // The native Tool Window chrome owns moving its only root. Detaching that same root would
        // manufacture a second product identity for one window gesture.
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(const auto sourceRect,
                    FindNodeGeometryRect(geometry, gesture.feedback.sourcePaneGroup));
    DUCT_TRY_ASSIGN(const auto sourceContract,
                    FindNodeContract(geometry, gesture.feedback.sourcePaneGroup));
    DUCT_TRY_ASSIGN(auto windowId, AllocateFloatingWindowId());
    WorkspaceAcceptedState candidate = accepted_;
    DUCT_TRY_ASSIGN(auto floatingRoot, ExtractWorkspacePaneGroup(
                                           candidate.layout, gesture.feedback.sourcePaneGroup));
    candidate.layout.floatingRoots.push_back({
        .windowId = windowId,
        .root = floatingRoot,
        .logicalRect = ResolveDetachedFloatingWindowRect(sourceRect, pointer, sourceContract),
    });
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, *paneRegistry_));
    DUCT_TRY_ASSIGN([[maybe_unused]] auto solved,
                    SolveCandidateGeometry(candidate, *paneRegistry_, geometry));
    return AcceptCandidate(std::move(candidate));
}

auto WorkspaceSession::ReleasePaneGroupDrag(const ReleasePaneGroupDragIntent& intent,
                                                  const WorkspaceGeometry* geometry)
    -> Result<void> {
    auto* groupGesture = std::get_if<PaneGroupDragGesture>(&gesture_);
    if (groupGesture == nullptr || intent.baseRevision != revision_ ||
        intent.baseRevision != groupGesture->baseRevision) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }

    auto& gesture = *groupGesture;
    if (gesture.feedback.state == WorkspaceGestureState::Pressed) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    if (gesture.preparedAction.has_value()) {
        if (const auto* insert = std::get_if<PreparedPaneInsert>(&*gesture.preparedAction);
            insert != nullptr && gesture.feedback.destinationPaneGroup.has_value() &&
            insert->destinationPaneGroup == *gesture.feedback.destinationPaneGroup &&
            gesture.feedback.destinationIndex.has_value() &&
            insert->destinationIndex == *gesture.feedback.destinationIndex) {
            return AcceptCandidate(std::move(insert->candidate));
        }
        if (const auto* split = std::get_if<PreparedPaneSplit>(&*gesture.preparedAction);
            split != nullptr && gesture.feedback.highlightedTarget.has_value() &&
            split->target == *gesture.feedback.highlightedTarget) {
            return AcceptCandidate(std::move(split->candidate));
        }
    }
    if (intent.pointerHost.kind == WorkspaceHostKind::Outside) {
        if (geometry == nullptr) {
            CancelWorkspaceGesture();
            return Result<void>::Ok();
        }
        return DetachPaneGroup(gesture, intent.pointer, *geometry);
    }
    CancelWorkspaceGesture();
    return Result<void>::Ok();
}

auto WorkspaceSession::CloseFloatingWindow(const CloseFloatingWindowIntent& intent)
    -> Result<void> {
    if (intent.baseRevision != revision_) {
        return SessionError<void>("Floating Window close is based on a stale revision");
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr ||
        !intent.window.IsValid()) {
        return SessionError<void>(
            "Floating Window close requires an idle initialized Workspace Session");
    }
    const auto root = std::ranges::find(accepted_.layout.floatingRoots, intent.window,
                                        &WorkspaceFloatingRoot::windowId);
    if (root == accepted_.layout.floatingRoots.end()) {
        return SessionError<void>("Floating Window close references an unknown Window");
    }
    DUCT_TRY_ASSIGN(auto blueprint, BuildFloatingRecoveryBlueprint(accepted_.layout, root->root));
    DUCT_TRY_ASSIGN(auto panes, CollectRecoveryPanes(blueprint));
    DUCT_TRY_ASSIGN(auto recoveryGroupId, NextFloatingRecoveryGroupId(accepted_.hidden));

    WorkspaceAcceptedState candidate = accepted_;
    candidate.hidden.floatingGroups.push_back({
        .id = recoveryGroupId,
        .blueprint = std::move(blueprint),
        .placement =
            WorkspaceStoredFloatingRecoveryPlacement{.logicalRect = root->logicalRect},
    });
    for (const auto& pane : panes) {
        candidate.hidden.panes.push_back({
            .pane = pane,
            .recovery = WorkspaceFloatingPaneRecovery{.group = recoveryGroupId},
        });
    }
    DUCT_TRY(ClearWorkspacePaneTree(candidate.layout, root->root));
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, *paneRegistry_));
    return AcceptCandidate(std::move(candidate));
}

auto WorkspaceSession::UpdateFloatingWindowPlacements(
    std::span<const FloatingWindowPlacement> placements) -> Result<void> {
    if (placements.empty()) {
        return Result<void>::Ok();
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return SessionError<void>(
            "Floating Window placement update requires an idle initialized Workspace Session");
    }

    std::unordered_set<std::uint64_t> updatedWindows;
    WorkspaceAcceptedState candidate = accepted_;
    bool changed = false;
    for (const auto& placement : placements) {
        const auto& rect = placement.logicalRect;
        if (!placement.window.IsValid() || !std::isfinite(rect.x) || !std::isfinite(rect.y) ||
            !std::isfinite(rect.width) || !std::isfinite(rect.height) || rect.width <= 0.0F ||
            rect.height <= 0.0F || !updatedWindows.insert(placement.window.Value()).second) {
            return SessionError<void>(
                "Floating Window placement update requires unique valid windows and geometry");
        }
        auto root = std::ranges::find(candidate.layout.floatingRoots, placement.window,
                                      &WorkspaceFloatingRoot::windowId);
        if (root == candidate.layout.floatingRoots.end()) {
            return SessionError<void>(
                "Floating Window placement update references an unknown Window");
        }
        const auto& current = root->logicalRect;
        constexpr float kPlacementEpsilon = 0.01F;
        const bool same = std::fabs(current.x - rect.x) <= kPlacementEpsilon &&
                          std::fabs(current.y - rect.y) <= kPlacementEpsilon &&
                          std::fabs(current.width - rect.width) <= kPlacementEpsilon &&
                          std::fabs(current.height - rect.height) <= kPlacementEpsilon;
        if (!same) {
            root->logicalRect = rect;
            changed = true;
        }
    }
    if (!changed) {
        return Result<void>::Ok();
    }
    DUCT_TRY(ValidateWorkspaceAcceptedState(candidate, *paneRegistry_));
    return AcceptCandidate(std::move(candidate));
}

void WorkspaceSession::CancelWorkspaceGesture() noexcept {
    gesture_ = std::monostate{};
}

auto WorkspaceSession::SetBottomStripCollapsed(
    const SetBottomStripCollapsedIntent& intent, const WorkspaceGeometry& geometry)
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

auto WorkspaceSession::SetContextDeckExpanded(
    const SetContextDeckExpandedIntent& intent, const WorkspaceGeometry& geometry)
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

    WorkspaceAcceptedState candidate = accepted_;
    candidate.toolStation.contextDeckExpanded = intent.expanded;
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, *paneRegistry_));
    DUCT_TRY(ValidateCommandGeometry(candidate, *paneRegistry_, geometry, intent.sizeTier));
    return AcceptCandidate(std::move(candidate));
}

auto WorkspaceSession::AcceptCandidate(WorkspaceAcceptedState candidate)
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

auto WorkspaceSession::ApplyResizeCandidate(WorkspaceAcceptedState candidate)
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

auto WorkspaceSession::CreatePersistenceSnapshot() const
    -> WorkspacePersistenceSnapshot {
    return {.acceptedState = accepted_, .revision = revision_};
}

auto WorkspaceSession::AcknowledgePersistenceWrite(std::uint64_t persistedRevision)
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
