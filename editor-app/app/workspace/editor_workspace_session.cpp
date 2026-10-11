#include "editor_workspace_session.h"

#include "editor_pane_registry.h"
#include "editor_scene_pane_keys.h"
#include "editor_scene_workspace_layout_defaults.h"
#include "editor_scene_workspace_policy.h"
#include "editor_workspace_candidate_solver.h"
#include "editor_workspace_layout_ops.h"
#include "editor_workspace_recovery.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::editor::workspace {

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

[[nodiscard]] auto PointIsFinite(LogicalPoint point) noexcept -> bool {
    return std::isfinite(point.x) && std::isfinite(point.y);
}

[[nodiscard]] auto PointerAndThresholdAreValid(LogicalPoint pointer, float dragThreshold) noexcept
    -> bool {
    return PointIsFinite(pointer) && std::isfinite(dragThreshold) && dragThreshold > 0.0F;
}

[[nodiscard]] auto CrossesDragThreshold(LogicalPoint pressPointer, LogicalPoint pointer,
                                        float dragThreshold) noexcept -> bool {
    const float deltaX = pointer.x - pressPointer.x;
    const float deltaY = pointer.y - pressPointer.y;
    return deltaX * deltaX + deltaY * deltaY > dragThreshold * dragThreshold;
}

template <typename Proposal, typename Gesture>
void ApplyPaneDragProposal(Proposal proposal, Gesture& gesture) {
    gesture.feedback.destinationIndex = proposal.destinationIndex;
    gesture.feedback.destinationPaneGroup = proposal.destinationPaneGroup;
    gesture.feedback.dockTargets = std::move(proposal.dockTargets);
    gesture.feedback.highlightedTarget = proposal.highlightedTarget;
    gesture.feedback.preview = std::move(proposal.preview);
    gesture.preparedAction = std::move(proposal.preparedAction);
}

[[nodiscard]] auto FindNodeRect(const Geometry& geometry, NodeId nodeId) -> Result<LogicalRect> {
    const auto found = std::ranges::find(geometry.tree.nodes, nodeId, &NodeGeometry::nodeId);
    if (found == geometry.tree.nodes.end()) {
        return Result<LogicalRect>::Err(ErrorCode::InvalidState,
                                        "Workspace geometry is missing a required node rectangle",
                                        ErrorSubsystem::Editor);
    }
    return Result<LogicalRect>::Ok(found->rect);
}

[[nodiscard]] auto FindNodeContract(const Geometry& geometry, NodeId nodeId)
    -> Result<SizeContract> {
    const auto found =
        std::ranges::find(geometry.nodeSizeContracts, nodeId, &NodeSizeContract::nodeId);
    if (found == geometry.nodeSizeContracts.end()) {
        return Result<SizeContract>::Err(
            ErrorCode::InvalidState, "Workspace geometry is missing a required node size contract",
            ErrorSubsystem::Editor);
    }
    return Result<SizeContract>::Ok(found->contract);
}

[[nodiscard]] auto ResolveDetachedFloatingWindowRect(const LogicalRect& source,
                                                     LogicalPoint pointer,
                                                     const SizeContract& sizeContract)
    -> LogicalRect {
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

[[nodiscard]] auto ResolveSplitPlacement(SceneDockPlacement placement) -> Result<SplitPlacement>;

[[nodiscard]] auto PointInRect(const LogicalRect& rect, LogicalPoint point) noexcept -> bool {
    return point.x >= rect.x && point.x <= rect.x + rect.width && point.y >= rect.y &&
           point.y <= rect.y + rect.height;
}

[[nodiscard]] auto FindDockTargetAtPoint(std::span<const DockTargetGeometry> targets,
                                         LogicalPoint point) noexcept -> const DockTargetGeometry* {
    const auto found = std::ranges::find_if(targets, [&](const auto& target) {
        return target.enabled && PointInRect(target.hitRect, point);
    });
    return found == targets.end() ? nullptr : &*found;
}

struct SideColumn {
    SceneDockEdge edge = SceneDockEdge::Left;
    NodeId root;
    std::optional<NodeId> localSplit;
};

[[nodiscard]] auto CollectLocalSideColumns(const AcceptedState& state)
    -> Result<std::vector<SideColumn>> {
    std::vector<SideColumn> columns;
    auto viewportBranch = state.anchors.viewportLeaf;
    while (viewportBranch != state.anchors.mainWorkAreaRoot) {
        const auto parentId = FindParentSplit(state.layout, viewportBranch);
        if (!parentId.has_value()) {
            return Result<std::vector<SideColumn>>::Err(
                ErrorCode::InvalidState, "Main Work Area lost the Viewport ancestor chain",
                ErrorSubsystem::Editor);
        }
        const auto* parentNode = FindNode(state.layout, *parentId);
        const auto* split =
            parentNode == nullptr ? nullptr : std::get_if<BinarySplit>(&parentNode->content);
        if (split == nullptr) {
            return Result<std::vector<SideColumn>>::Err(
                ErrorCode::InvalidState, "Main Work Area Viewport ancestor is not a split",
                ErrorSubsystem::Editor);
        }
        const bool viewportIsFirst = split->first == viewportBranch;
        if (!viewportIsFirst && split->second != viewportBranch) {
            return Result<std::vector<SideColumn>>::Err(
                ErrorCode::InvalidState, "Main Work Area split lost its Viewport branch",
                ErrorSubsystem::Editor);
        }
        if (split->axis == SplitAxis::LeftRight) {
            columns.push_back({
                .edge = viewportIsFirst ? SceneDockEdge::Right : SceneDockEdge::Left,
                .root = viewportIsFirst ? split->second : split->first,
                .localSplit = *parentId,
            });
        }
        viewportBranch = *parentId;
    }
    return Result<std::vector<SideColumn>>::Ok(std::move(columns));
}

[[nodiscard]] auto FindLocalSideBoundary(const AcceptedState& state, NodeId splitNode)
    -> Result<std::optional<SideColumn>> {
    DUCT_TRY_ASSIGN(const auto columns, CollectLocalSideColumns(state));
    const auto found = std::ranges::find_if(
        columns, [&](const auto& column) { return column.localSplit == splitNode; });
    if (found == columns.end()) {
        return Result<std::optional<SideColumn>>::Ok(std::nullopt);
    }
    return Result<std::optional<SideColumn>>::Ok(*found);
}

[[nodiscard]] auto SetSideRememberedWidth(SceneWorkspaceAnchors& anchors, SceneDockEdge edge,
                                          float logicalWidth) -> Result<void> {
    if (!std::isfinite(logicalWidth) || logicalWidth <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace Side resize produced an invalid width",
                                 ErrorSubsystem::Editor);
    }
    if (edge == SceneDockEdge::Left) {
        anchors.leftSideRememberedWidth = logicalWidth;
        return Result<void>::Ok();
    }
    if (edge == SceneDockEdge::Right) {
        anchors.rightSideRememberedWidth = logicalWidth;
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidState,
                             "Workspace Side resize requires a horizontal edge",
                             ErrorSubsystem::Editor);
}

[[nodiscard]] auto AdoptLocalSplit(AcceptedState& candidate, NodeId split) -> Result<void> {
    const auto currentRoot = candidate.anchors.mainWorkAreaRoot;
    DUCT_TRY_ASSIGN(const auto currentContainsSplit,
                    SubtreeContainsNode(candidate.layout, currentRoot, split));
    if (currentContainsSplit) {
        return Result<void>::Ok();
    }

    DUCT_TRY_ASSIGN(const auto splitContainsCurrent,
                    SubtreeContainsNode(candidate.layout, split, currentRoot));
    if (!splitContainsCurrent) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Local dock must stay inside the main work area",
                                 ErrorSubsystem::Editor);
    }
    candidate.anchors.mainWorkAreaRoot = split;
    return Result<void>::Ok();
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

[[nodiscard]] auto ApplyProductRootChange(SceneWorkspaceAnchors& anchors, const RootChange& change)
    -> Result<void> {
    bool matched = false;
    if (anchors.mainWorkAreaRoot == change.previousRoot) {
        if (!change.replacementRoot.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Workspace command cannot remove the main work area root",
                                     ErrorSubsystem::Editor);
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
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace command could not resolve a changed product root",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ApplyPaneSplitRootChanges(SceneWorkspaceAnchors& anchors, const PaneSplit& split)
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
        if (coverage == BottomStripCoverage::Main || coverage == BottomStripCoverage::LeftAndMain) {
            return Result<BottomStripCoverage>::Ok(coverage);
        }
    }
    return Result<BottomStripCoverage>::Err(
        ErrorCode::InvalidState, "Outer dock requires a valid edge and Bottom Strip coverage",
        ErrorSubsystem::Editor);
}

[[nodiscard]] auto ApplyOuterDock(AcceptedState& candidate, SceneDockEdge edge, NodeId root)
    -> Result<void> {
    auto* destination = DockOuterRoot(candidate.anchors, edge);
    if (destination == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState, "Outer dock edge is invalid",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(candidate.anchors.bottomStrip.coverage,
                    CoverageAfterOuterDock(candidate.anchors.bottomStrip.coverage, edge));
    *destination = root;
    return Result<void>::Ok();
}

[[nodiscard]] auto PaneGroupCategory(const Layout& layout, const FrozenPaneRegistry& paneRegistry,
                                     NodeId paneGroup) -> Result<PaneCategory> {
    const auto* node = FindNode(layout, paneGroup);
    const auto* group = node == nullptr ? nullptr : std::get_if<PaneGroup>(&node->content);
    if (group == nullptr || group->tabs.empty()) {
        return Result<PaneCategory>::Err(ErrorCode::InvalidState,
                                         "Pane drag hover requires a non-empty Pane group",
                                         ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto descriptor, paneRegistry.Find(group->tabs.front()));
    return Result<PaneCategory>::Ok(descriptor.get().category);
}

[[nodiscard]] auto MovingPaneCategory(const FrozenPaneRegistry& paneRegistry,
                                      const PaneStableKey& pane) -> Result<PaneCategory> {
    DUCT_TRY_ASSIGN(auto descriptor, paneRegistry.Find(pane));
    return Result<PaneCategory>::Ok(descriptor.get().category);
}

constexpr std::array kPaneLeafSplitPlacements{
    SceneDockPlacement::Left,
    SceneDockPlacement::Right,
    SceneDockPlacement::Top,
    SceneDockPlacement::Bottom,
};

[[nodiscard]] auto PaneLeafTargets(NodeId paneGroup) -> std::array<SceneDockTarget, 5> {
    return {
        SceneDockPaneTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Tab},
        SceneDockPaneTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Left},
        SceneDockPaneTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Right},
        SceneDockPaneTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Top},
        SceneDockPaneTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Bottom},
    };
}

struct PreparedPaneDockSplit {
    AcceptedState candidate;
    SceneDockTarget target;
    DockPreviewGeometry preview;
};

[[nodiscard]] auto DockCandidateAllowed(const AcceptedState& accepted,
                                        const FrozenPaneRegistry& paneRegistry,
                                        std::span<const PaneStableKey> movingPanes,
                                        const SceneDockTarget& target) -> Result<bool> {
    DUCT_TRY_ASSIGN(auto availability,
                    EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                            {.movingPanes = movingPanes, .target = target}));
    return Result<bool>::Ok(availability == SceneDockAvailability::Available);
}

struct DockTargetSelection {
    std::vector<DockTargetGeometry> dockTargets{};
    std::optional<DockTargetGeometry> hitTarget{};
};

[[nodiscard]] auto ResolveDockTargetSelection(const Geometry& geometry,
                                              std::span<const SceneDockTarget> publishedTargets,
                                              std::span<const SceneDockTarget> approvedTargets,
                                              LogicalPoint pointer) -> Result<DockTargetSelection> {
    auto resolvedTargets = ResolveDockTargets(geometry, publishedTargets);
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
        return Result<PreparedPaneDockSplit>::Err(
            ErrorCode::InvalidState, std::string(missingPreparedMessage), ErrorSubsystem::Editor);
    }
    return Result<PreparedPaneDockSplit>::Ok(std::move(*prepared));
}

[[nodiscard]] auto FinalizeCommand(AcceptedState& candidate, const FrozenPaneRegistry& paneRegistry,
                                   std::span<const NodeId> discardedEmptyPaneTrees = {})
    -> Result<void>;

[[nodiscard]] auto SolveCandidateGeometry(const AcceptedState& candidate,
                                          const FrozenPaneRegistry& paneRegistry,
                                          const Geometry& currentGeometry) -> Result<Geometry> {
    return SolveGeometry({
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
        .floatingHosts = currentGeometry.floatingHosts,
    });
}

[[nodiscard]] auto SetLocalSideWidth(AcceptedState& candidate,
                                     const FrozenPaneRegistry& paneRegistry,
                                     const Geometry& referenceGeometry, const SideColumn& column,
                                     float desiredWidth) -> Result<float> {
    if (!column.localSplit.has_value() || !std::isfinite(desiredWidth) || desiredWidth <= 0.0F) {
        return Result<float>::Err(ErrorCode::InvalidState,
                                  "Local Side resize requires a finite positive width",
                                  ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto geometry,
                    SolveCandidateGeometry(candidate, paneRegistry, referenceGeometry));
    const auto* splitNode = FindNode(candidate.layout, *column.localSplit);
    const auto* split =
        splitNode == nullptr ? nullptr : std::get_if<BinarySplit>(&splitNode->content);
    if (split == nullptr || split->axis != SplitAxis::LeftRight) {
        return Result<float>::Err(ErrorCode::InvalidState,
                                  "Local Side resize requires a horizontal boundary",
                                  ErrorSubsystem::Editor);
    }
    const bool columnIsFirst = split->first == column.root;
    if (!columnIsFirst && split->second != column.root) {
        return Result<float>::Err(ErrorCode::InvalidState, "Local Side resize lost its Side column",
                                  ErrorSubsystem::Editor);
    }
    const auto sibling = columnIsFirst ? split->second : split->first;
    DUCT_TRY_ASSIGN(const auto splitRect, FindNodeRect(geometry, *column.localSplit));
    DUCT_TRY_ASSIGN(const auto columnContract, FindNodeContract(geometry, column.root));
    DUCT_TRY_ASSIGN(const auto siblingContract, FindNodeContract(geometry, sibling));
    const float available = splitRect.width - geometry.splitterThickness;
    const float minimum = AxisMinimum(columnContract, SplitAxis::LeftRight, geometry.sizeTier);
    const float siblingMinimum =
        AxisMinimum(siblingContract, SplitAxis::LeftRight, geometry.sizeTier);
    const float maximum = available - siblingMinimum;
    if (!std::isfinite(available) || maximum < minimum) {
        return Result<float>::Err(ErrorCode::InvalidState,
                                  "Local Side resize cannot satisfy adjacent minimum widths",
                                  ErrorSubsystem::Editor);
    }
    const float width = std::clamp(desiredWidth, minimum, maximum);
    const float firstWidth = columnIsFirst ? width : available - width;
    DUCT_TRY(SetSplitRatio(candidate.layout, *column.localSplit, firstWidth / available));
    return Result<float>::Ok(width);
}

[[nodiscard]] auto SideExtentRange(const Geometry& geometry, SceneDockEdge edge)
    -> const ShellExtentRange* {
    if (edge == SceneDockEdge::Left && geometry.shellExtentRanges.leftSideWidth.has_value()) {
        return &*geometry.shellExtentRanges.leftSideWidth;
    }
    if (edge == SceneDockEdge::Right && geometry.shellExtentRanges.rightSideWidth.has_value()) {
        return &*geometry.shellExtentRanges.rightSideWidth;
    }
    return nullptr;
}

[[nodiscard]] auto OuterSideWidth(const Geometry& geometry, SceneDockEdge edge) -> Result<float> {
    const auto* rect =
        edge == SceneDockEdge::Left
            ? (geometry.scopes.leftSide.has_value() ? &*geometry.scopes.leftSide : nullptr)
            : (geometry.scopes.rightSide.has_value() ? &*geometry.scopes.rightSide : nullptr);
    if (rect == nullptr || !std::isfinite(rect->width) || rect->width <= 0.0F) {
        return Result<float>::Err(ErrorCode::InvalidState,
                                  "Workspace resize requires an existing Outer Side",
                                  ErrorSubsystem::Editor);
    }
    return Result<float>::Ok(rect->width);
}

[[nodiscard]] auto SideDelta(SceneDockEdge edge, float deltaX) -> Result<float> {
    if (!std::isfinite(deltaX)) {
        return Result<float>::Err(ErrorCode::InvalidState,
                                  "Workspace resize produced a non-finite pointer delta",
                                  ErrorSubsystem::Editor);
    }
    if (edge == SceneDockEdge::Left) {
        return Result<float>::Ok(deltaX);
    }
    if (edge == SceneDockEdge::Right) {
        return Result<float>::Ok(-deltaX);
    }
    return Result<float>::Err(ErrorCode::InvalidState,
                              "Workspace Side resize requires a horizontal edge",
                              ErrorSubsystem::Editor);
}

[[nodiscard]] auto FinalizeEdgeDock(AcceptedState candidate, const FrozenPaneRegistry& paneRegistry,
                                    const Geometry& currentGeometry,
                                    const PaneStableKey& movingPane, SceneDockEdgeTarget edgeTarget)
    -> Result<std::optional<PreparedPaneDockSplit>> {
    const SceneDockTarget target{edgeTarget};

    DUCT_TRY(FinalizeCommand(candidate, paneRegistry));
    DUCT_TRY_ASSIGN(auto outcome, SolveDockCandidate(std::move(candidate), paneRegistry,
                                                     currentGeometry, movingPane, true));
    if (std::holds_alternative<CandidateUnavailable>(outcome)) {
        return Result<std::optional<PreparedPaneDockSplit>>::Ok(std::nullopt);
    }
    auto solved = std::move(std::get<DockCandidate>(outcome));
    DUCT_TRY_ASSIGN(
        auto preview,
        ResolveDockPreviewGeometry(solved.accepted.layout, solved.geometry, solved.incomingGroup));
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

[[nodiscard]] auto SourceIsInOuter(const AcceptedState& accepted, NodeId sourceGroup,
                                   SceneDockEdge edge) -> Result<bool> {
    const auto* root = DockOuterRoot(accepted.anchors, edge);
    if (root == nullptr) {
        return Result<bool>::Err(ErrorCode::InvalidState, "Outer dock edge is invalid",
                                 ErrorSubsystem::Editor);
    }
    if (!root->has_value()) {
        return Result<bool>::Ok(false);
    }
    return SubtreeContainsNode(accepted.layout, **root, sourceGroup);
}

enum class PaneDragKind : std::uint8_t {
    Tab,
    Group,
};

struct PaneDragPayload {
    PaneDragKind kind = PaneDragKind::Tab;
    NodeId sourceGroup;
    std::span<const PaneStableKey> panes;
};

[[nodiscard]] auto ValidatePaneDrag(const PaneDragPayload& payload) -> Result<void> {
    if (payload.panes.empty()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Pane drag requires at least one moving Pane",
                                 ErrorSubsystem::Editor);
    }
    if (payload.kind == PaneDragKind::Tab && payload.panes.size() != 1U) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Pane Tab drag requires exactly one moving Pane",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto PreparePaneSplit(const AcceptedState& accepted,
                                    const FrozenPaneRegistry& paneRegistry,
                                    const Geometry& geometry, const PaneDragPayload& payload,
                                    const SceneDockTarget& target)
    -> Result<std::optional<PreparedPaneDockSplit>> {
    DUCT_TRY(ValidatePaneDrag(payload));
    const auto* paneTarget = std::get_if<SceneDockPaneTarget>(&target);
    if (paneTarget == nullptr || paneTarget->placement == SceneDockPlacement::Tab) {
        return Result<std::optional<PreparedPaneDockSplit>>::Err(
            ErrorCode::InvalidState, "Pane split requires a directional pane-leaf target",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(const bool allowed,
                    DockCandidateAllowed(accepted, paneRegistry, payload.panes, target));
    if (!allowed) {
        return Result<std::optional<PreparedPaneDockSplit>>::Ok(std::nullopt);
    }
    const auto& anchorPane = payload.panes.front();
    const bool moveGroup = payload.kind == PaneDragKind::Group;
    const bool horizontal = paneTarget->placement == SceneDockPlacement::Left ||
                            paneTarget->placement == SceneDockPlacement::Right;
    const auto axis = horizontal ? SplitAxis::LeftRight : SplitAxis::TopBottom;
    const auto placement = paneTarget->placement == SceneDockPlacement::Left ||
                                   paneTarget->placement == SceneDockPlacement::Top
                               ? SplitPlacement::Before
                               : SplitPlacement::After;

    AcceptedState candidate = accepted;
    if (moveGroup) {
        DUCT_TRY_ASSIGN(auto applied, SplitPaneGroup(candidate.layout, payload.sourceGroup,
                                                     paneTarget->paneGroup, axis, placement, 0.5F));
        DUCT_TRY(ApplyPaneSplitRootChanges(candidate.anchors, applied));
    } else {
        DUCT_TRY_ASSIGN(auto applied,
                        SplitPaneTab(candidate.layout, payload.sourceGroup, anchorPane,
                                     paneTarget->paneGroup, axis, placement, 0.5F));
        ReplaceContainerRoot(candidate.anchors, paneTarget->paneGroup, applied.split);
    }
    DUCT_TRY(FinalizeCommand(candidate, paneRegistry));
    DUCT_TRY_ASSIGN(auto outcome,
                    SolveDockCandidate(std::move(candidate), paneRegistry, geometry, anchorPane));
    if (std::holds_alternative<CandidateUnavailable>(outcome)) {
        return Result<std::optional<PreparedPaneDockSplit>>::Ok(std::nullopt);
    }
    auto solved = std::move(std::get<DockCandidate>(outcome));
    DUCT_TRY_ASSIGN(
        auto preview,
        ResolveDockPreviewGeometry(solved.accepted.layout, solved.geometry, solved.incomingGroup));
    return Result<std::optional<PreparedPaneDockSplit>>::Ok(PreparedPaneDockSplit{
        .candidate = std::move(solved.accepted),
        .target = target,
        .preview = std::move(preview),
    });
}

// Dock target geometry has no measured tab rectangles, so this normalized center-slot rule is
// deliberately separate from PaneTabStrip insertion resolution.
[[nodiscard]] auto ResolveTabInsertIndex(const LogicalRect& hitRect, LogicalPoint pointer,
                                         std::size_t tabCount) -> std::size_t {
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
    AcceptedState candidate;
    NodeId destinationPaneGroup;
    std::size_t destinationIndex = 0;
    std::optional<DockPreviewGeometry> preview;
};

[[nodiscard]] auto PreparePaneInsert(const AcceptedState& accepted,
                                     const FrozenPaneRegistry& paneRegistry,
                                     const Geometry& geometry, const PaneDragPayload& payload,
                                     NodeId destinationGroup, std::size_t destinationIndex)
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
    AcceptedState candidate = accepted;
    if (payload.kind == PaneDragKind::Group) {
        DUCT_TRY(MergePaneGroups(candidate.layout, payload.sourceGroup, destinationGroup,
                                 destinationIndex));
    } else {
        DUCT_TRY(TransferPaneTab(candidate.layout, payload.sourceGroup, destinationGroup,
                                 payload.panes.front(), destinationIndex));
    }
    DUCT_TRY(FinalizeCommand(candidate, paneRegistry));
    DUCT_TRY_ASSIGN(auto outcome, SolveDockCandidate(std::move(candidate), paneRegistry, geometry,
                                                     payload.panes.front()));
    if (std::holds_alternative<CandidateUnavailable>(outcome)) {
        return Result<std::optional<PreparedPaneInsertState>>::Ok(std::nullopt);
    }
    auto solved = std::move(std::get<DockCandidate>(outcome));
    const auto* before = FindNodeGeometry(geometry, destinationGroup);
    const auto* after = FindNodeGeometry(solved.geometry, solved.incomingGroup);
    if (before == nullptr || after == nullptr) {
        return Result<std::optional<PreparedPaneInsertState>>::Err(
            ErrorCode::InvalidState, "Tab insertion is missing its destination geometry",
            ErrorSubsystem::Editor);
    }
    std::optional<DockPreviewGeometry> preview;
    if (before->rect != after->rect) {
        DUCT_TRY_ASSIGN(auto resizedPreview,
                        ResolveDockPreviewGeometry(solved.accepted.layout, solved.geometry,
                                                   solved.incomingGroup));
        preview = std::move(resizedPreview);
    }
    return Result<std::optional<PreparedPaneInsertState>>::Ok(PreparedPaneInsertState{
        .candidate = std::move(solved.accepted),
        .destinationPaneGroup = destinationGroup,
        .destinationIndex = destinationIndex,
        .preview = std::move(preview),
    });
}

[[nodiscard]] auto CollectGroupTabs(const Layout& layout, NodeId paneGroup)
    -> Result<std::vector<PaneStableKey>> {
    const auto* node = FindNode(layout, paneGroup);
    const auto* group = node == nullptr ? nullptr : std::get_if<PaneGroup>(&node->content);
    if (group == nullptr || group->tabs.size() < 2U) {
        return Result<std::vector<PaneStableKey>>::Err(
            ErrorCode::InvalidState, "Pane group drag requires a group with two or more tabs",
            ErrorSubsystem::Editor);
    }
    return Result<std::vector<PaneStableKey>>::Ok(group->tabs);
}

[[nodiscard]] auto PreparePaneEdgeDock(const AcceptedState& accepted,
                                       const FrozenPaneRegistry& paneRegistry,
                                       const Geometry& geometry, const PaneDragPayload& payload,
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
            return Result<std::optional<PreparedPaneDockSplit>>::Err(
                ErrorCode::InvalidState, "Outer dock edge is invalid", ErrorSubsystem::Editor);
        }
        if (!outerRoot->has_value()) {
            AcceptedState candidate = accepted;
            NodeId extracted;
            if (payload.kind == PaneDragKind::Group) {
                DUCT_TRY_ASSIGN(extracted, ExtractPaneGroup(candidate.layout, payload.sourceGroup));
            } else {
                DUCT_TRY_ASSIGN(extracted, ExtractPaneTab(candidate.layout, payload.sourceGroup,
                                                          payload.panes.front()));
            }
            DUCT_TRY(ApplyOuterDock(candidate, edgeTarget.edge, extracted));
            return FinalizeEdgeDock(std::move(candidate), paneRegistry, geometry,
                                    payload.panes.front(), edgeTarget);
        }
    }

    DUCT_TRY_ASSIGN(auto split,
                    ResolveEdgeSplit({.anchors = accepted.anchors, .target = edgeTarget}));
    const auto placement = DockPlacement(target);
    if (!placement.has_value()) {
        return Result<std::optional<PreparedPaneDockSplit>>::Err(
            ErrorCode::InvalidState, "Edge dock placement is invalid", ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto splitPlacement, ResolveSplitPlacement(*placement));
    AcceptedState candidate = accepted;
    NodeId appliedSplit;
    if (payload.kind == PaneDragKind::Group) {
        DUCT_TRY_ASSIGN(auto applied,
                        SplitPaneGroup(candidate.layout, payload.sourceGroup, split.targetNode,
                                       split.axis, splitPlacement, split.firstChildRatio));
        appliedSplit = applied.split;
        DUCT_TRY(ApplyPaneSplitRootChanges(candidate.anchors, applied));
    } else {
        DUCT_TRY_ASSIGN(auto applied,
                        SplitPaneTab(candidate.layout, payload.sourceGroup, payload.panes.front(),
                                     split.targetNode, split.axis, splitPlacement,
                                     split.firstChildRatio));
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

[[nodiscard]] auto RemapRequiredNode(const NodeRemap& remap, NodeId source, std::string_view name)
    -> Result<NodeId> {
    auto resolved = remap.Resolve(source);
    if (resolved.IsErr()) {
        return Result<NodeId>::Err(ErrorCode::InvalidState,
                                   "Workspace transaction lost required " + std::string(name),
                                   ErrorSubsystem::Editor);
    }
    return resolved;
}

void RemapOptionalRoot(std::optional<NodeId>& root, const NodeRemap& remap) {
    if (!root.has_value()) {
        return;
    }
    auto resolved = remap.Resolve(*root);
    root = resolved.IsOk() ? std::optional{resolved.Unwrap()} : std::nullopt;
}

[[nodiscard]] auto RemapAcceptedReferences(AcceptedState& candidate, const NodeRemap& remap)
    -> Result<void> {
    DUCT_TRY_ASSIGN(candidate.anchors.viewportLeaf,
                    RemapRequiredNode(remap, candidate.anchors.viewportLeaf, "viewport anchor"));
    DUCT_TRY_ASSIGN(
        candidate.anchors.mainWorkAreaRoot,
        RemapRequiredNode(remap, candidate.anchors.mainWorkAreaRoot, "main work area anchor"));
    RemapOptionalRoot(candidate.anchors.bottomStrip.root, remap);
    RemapOptionalRoot(candidate.anchors.leftSideRoot, remap);
    RemapOptionalRoot(candidate.anchors.rightSideRoot, remap);

    for (auto& hiddenPane : candidate.hidden.panes) {
        auto* docked = std::get_if<DockedPaneRecovery>(&hiddenPane.recovery);
        if (docked == nullptr) {
            continue;
        }
        std::vector<RecoveryCandidate> retainedCandidates;
        retainedCandidates.reserve(docked->candidates.size());
        for (auto recoveryCandidate : docked->candidates) {
            bool retained = std::visit(
                [&](auto& typedCandidate) {
                    using Candidate = std::decay_t<decltype(typedCandidate)>;
                    if constexpr (std::is_same_v<Candidate, TabRecoveryCandidate>) {
                        auto remapped = remap.Resolve(typedCandidate.paneGroup);
                        if (remapped.IsErr()) {
                            return false;
                        }
                        typedCandidate.paneGroup = remapped.Unwrap();
                        const auto* node = FindNode(candidate.layout, typedCandidate.paneGroup);
                        const auto* group =
                            node == nullptr ? nullptr : std::get_if<PaneGroup>(&node->content);
                        return group != nullptr && typedCandidate.tabIndex <= group->tabs.size();
                    } else if constexpr (std::is_same_v<Candidate, SplitRecoveryCandidate>) {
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
        auto* visible = std::get_if<VisibleFloatingRecoveryPlacement>(&group.placement);
        if (visible == nullptr) {
            continue;
        }
        DUCT_TRY_ASSIGN(visible->root,
                        RemapRequiredNode(remap, visible->root, "visible floating recovery root"));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto FinalizeCommand(AcceptedState& candidate, const FrozenPaneRegistry& paneRegistry,
                                   std::span<const NodeId> discardedEmptyPaneTrees)
    -> Result<void> {
    const auto roots = SceneWorkspaceProductRoots(candidate.anchors);
    DUCT_TRY_ASSIGN(auto remap, NormalizeLayout(candidate.layout, roots, discardedEmptyPaneTrees));
    DUCT_TRY(RemapAcceptedReferences(candidate, remap));
    return ValidateAcceptedState(candidate, paneRegistry);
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

[[nodiscard]] constexpr auto HasCapability(PaneCapabilities capabilities,
                                           PaneCapabilities required) noexcept -> bool {
    return (static_cast<std::uint8_t>(capabilities) & static_cast<std::uint8_t>(required)) != 0U;
}

[[nodiscard]] auto ValidateCommandGeometry(const AcceptedState& candidate,
                                           const FrozenPaneRegistry& paneRegistry,
                                           const Geometry& geometry, SizeTier sizeTier)
    -> Result<void>;

[[nodiscard]] auto ApplyBottomStripCollapsed(AcceptedState candidate,
                                             const FrozenPaneRegistry& paneRegistry,
                                             const Geometry& geometry, bool collapsed,
                                             const std::optional<PaneStableKey>& activatePane,
                                             SizeTier sizeTier) -> Result<AcceptedState> {
    if (!candidate.anchors.bottomStrip.root.has_value()) {
        return Result<AcceptedState>::Err(ErrorCode::InvalidState,
                                          "Bottom Strip collapse requires a visible Bottom Strip",
                                          ErrorSubsystem::Editor);
    }
    auto& strip = candidate.anchors.bottomStrip;
    const float scale = geometry.uiScale.Value();
    if (collapsed && !strip.collapsed) {
        if (!geometry.scopes.bottomStrip.has_value()) {
            return Result<AcceptedState>::Err(
                ErrorCode::InvalidState,
                "Bottom Strip collapse requires solved Bottom Strip geometry",
                ErrorSubsystem::Editor);
        }
        const float remembered = geometry.scopes.bottomStrip->height / scale;
        if (!std::isfinite(remembered) || remembered <= 0.0F) {
            return Result<AcceptedState>::Err(
                ErrorCode::InvalidState,
                "Bottom Strip collapse requires a positive remembered height",
                ErrorSubsystem::Editor);
        }
        strip.rememberedHeight = remembered;
        strip.collapsed = true;
    } else if (!collapsed && strip.collapsed) {
        if (!std::isfinite(strip.rememberedHeight) || strip.rememberedHeight <= 0.0F) {
            return Result<AcceptedState>::Err(
                ErrorCode::InvalidState,
                "Bottom Strip expand requires a positive remembered height",
                ErrorSubsystem::Editor);
        }
        strip.collapsed = false;
    }

    if (activatePane.has_value()) {
        DUCT_TRY_ASSIGN(auto location, FindVisiblePaneLocation(candidate.layout, *activatePane));
        DUCT_TRY_ASSIGN(const auto inStrip,
                        SubtreeContainsNode(candidate.layout, *strip.root, location.paneGroup));
        if (!inStrip) {
            return Result<AcceptedState>::Err(
                ErrorCode::InvalidState,
                "Bottom Strip expand can only activate a Pane in the Bottom Strip",
                ErrorSubsystem::Editor);
        }
        DUCT_TRY(ActivatePaneTab(candidate.layout, location.paneGroup, *activatePane));
    }

    DUCT_TRY(FinalizeCommand(candidate, paneRegistry));
    DUCT_TRY(ValidateCommandGeometry(candidate, paneRegistry, geometry, sizeTier));
    return Result<AcceptedState>::Ok(std::move(candidate));
}

[[nodiscard]] auto ValidateCommandGeometry(const AcceptedState& candidate,
                                           const FrozenPaneRegistry& paneRegistry,
                                           const Geometry& geometry, SizeTier sizeTier)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto candidateGeometry,
                    SolveGeometry({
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

} // namespace

Session::Session(workspace::AcceptedState accepted, const FrozenPaneRegistry& paneRegistry)
    : paneRegistry_(&paneRegistry), accepted_(std::move(accepted)) {
    accepted_.viewport.reset();
}

auto Session::Create(workspace::AcceptedState accepted, const FrozenPaneRegistry& paneRegistry)
    -> Result<Session> {
    DUCT_TRY(ValidateAcceptedState(accepted, paneRegistry));
    Session session(std::move(accepted), paneRegistry);
    for (auto& floatingRoot : session.accepted_.layout.floatingRoots) {
        if (floatingRoot.windowId.IsValid()) {
            if (floatingRoot.windowId.Value() == std::numeric_limits<std::uint64_t>::max()) {
                return Result<Session>::Err(
                    ErrorCode::InvalidState,
                    "Workspace floating Window identity exhausted the process-local range",
                    ErrorSubsystem::Editor);
            }
            session.nextFloatingWindowId_ =
                std::max(session.nextFloatingWindowId_, floatingRoot.windowId.Value() + 1U);
            continue;
        }
        DUCT_TRY_ASSIGN(floatingRoot.windowId, session.AllocateFloatingWindowId());
    }
    // Floating Window identity allocation changed the accepted state; validate again after
    // allocation.
    DUCT_TRY(ValidateAcceptedState(session.accepted_, paneRegistry));
    return Result<Session>::Ok(std::move(session));
}

auto Session::AllocateFloatingWindowId() -> Result<FloatingWindowId> {
    if (nextFloatingWindowId_ == 0 ||
        nextFloatingWindowId_ == std::numeric_limits<std::uint64_t>::max()) {
        return Result<FloatingWindowId>::Err(
            ErrorCode::InvalidState, "Workspace floating Window identity range is exhausted",
            ErrorSubsystem::Editor);
    }
    return Result<FloatingWindowId>::Ok(FloatingWindowId{nextFloatingWindowId_++});
}

auto Session::Apply(const Intent& intent) -> Result<void> {
    return Apply(intent, ApplyIntentDesc{});
}

auto Session::Apply(const Intent& intent, const ApplyIntentDesc& desc) -> Result<void> {
    return std::visit(
        [&](const auto& typed) -> Result<void> {
            using T = std::decay_t<decltype(typed)>;
            if constexpr (std::is_same_v<T, ActivatePaneTabIntent>) {
                return ActivatePaneTab(typed);
            } else if constexpr (std::is_same_v<T, ClosePaneIntent>) {
                if (desc.geometry == nullptr) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Workspace Pane close requires solved geometry",
                                             ErrorSubsystem::Editor);
                }
                return ClosePane(typed, *desc.geometry);
            } else if constexpr (std::is_same_v<T, ShowPaneIntent>) {
                if (desc.geometry == nullptr) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Workspace Pane show requires solved geometry",
                                             ErrorSubsystem::Editor);
                }
                if (desc.paneKeys == nullptr) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Workspace Pane show requires pane keys",
                                             ErrorSubsystem::Editor);
                }
                return ShowPane(typed, *desc.geometry, *desc.paneKeys);
            } else if constexpr (std::is_same_v<T, ResetLayoutIntent>) {
                if (desc.geometry == nullptr) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Workspace reset requires solved geometry",
                                             ErrorSubsystem::Editor);
                }
                if (desc.paneKeys == nullptr) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Workspace reset requires pane keys",
                                             ErrorSubsystem::Editor);
                }
                if (desc.metrics == nullptr) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Workspace reset requires layout metrics",
                                             ErrorSubsystem::Editor);
                }
                return ResetWorkspace(typed, *desc.geometry, *desc.paneKeys, *desc.metrics);
            } else if constexpr (std::is_same_v<T, PressResizeIntent>) {
                if (desc.geometry == nullptr) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Workspace resize press requires solved geometry",
                                             ErrorSubsystem::Editor);
                }
                return PressResize(typed, *desc.geometry);
            } else if constexpr (std::is_same_v<T, MoveResizeIntent>) {
                return MoveResize(typed);
            } else if constexpr (std::is_same_v<T, ReleaseResizeIntent>) {
                ReleaseResize(typed);
                return Result<void>::Ok();
            } else if constexpr (std::is_same_v<T, PressPaneTabIntent>) {
                return PressPaneTab(typed);
            } else if constexpr (std::is_same_v<T, MovePaneTabIntent>) {
                return MovePaneTab(typed, desc.geometry);
            } else if constexpr (std::is_same_v<T, ReleasePaneTabIntent>) {
                return ReleasePaneTab(typed, desc.geometry);
            } else if constexpr (std::is_same_v<T, PressBottomStripSpanGripIntent>) {
                return PressBottomStripSpanGrip(typed);
            } else if constexpr (std::is_same_v<T, MoveBottomStripSpanGripIntent>) {
                if (desc.geometry == nullptr) {
                    return Result<void>::Err(
                        ErrorCode::InvalidState,
                        "Bottom Strip span move requires solved Workspace geometry",
                        ErrorSubsystem::Editor);
                }
                return MoveBottomStripSpanGrip(typed, *desc.geometry);
            } else if constexpr (std::is_same_v<T, ReleaseBottomStripSpanGripIntent>) {
                return ReleaseBottomStripSpanGrip(typed);
            } else if constexpr (std::is_same_v<T, PressPaneGroupDragIntent>) {
                return PressPaneGroupDrag(typed);
            } else if constexpr (std::is_same_v<T, MovePaneGroupDragIntent>) {
                return MovePaneGroupDrag(typed, desc.geometry);
            } else if constexpr (std::is_same_v<T, ReleasePaneGroupDragIntent>) {
                return ReleasePaneGroupDrag(typed, desc.geometry);
            } else if constexpr (std::is_same_v<T, CloseFloatingWindowIntent>) {
                return CloseFloatingWindow(typed);
            } else if constexpr (std::is_same_v<T, SetContextDeckExpandedIntent>) {
                if (desc.geometry == nullptr) {
                    return Result<void>::Err(
                        ErrorCode::InvalidState,
                        "Context Deck expansion requires solved Workspace geometry",
                        ErrorSubsystem::Editor);
                }
                return SetContextDeckExpanded(typed, *desc.geometry);
            } else if constexpr (std::is_same_v<T, SetBottomStripCollapsedIntent>) {
                if (desc.geometry == nullptr) {
                    return Result<void>::Err(
                        ErrorCode::InvalidState,
                        "Bottom Strip collapse requires solved Workspace geometry",
                        ErrorSubsystem::Editor);
                }
                return SetBottomStripCollapsed(typed, *desc.geometry);
            } else {
                static_assert(kUnhandledIntent<T>, "unhandled workspace::Intent alternative");
            }
        },
        intent);
}

auto Session::Apply(std::span<const Intent> intents) -> Result<void> {
    return Apply(intents, ApplyIntentDesc{});
}

auto Session::Apply(std::span<const Intent> intents, const ApplyIntentDesc& desc) -> Result<void> {
    for (const auto& intent : intents) {
        DUCT_TRY(Apply(intent, desc));
    }
    return Result<void>::Ok();
}

auto Session::ActivatePaneTab(const ActivatePaneTabIntent& intent) -> Result<void> {
    if (intent.baseRevision != revision_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace Pane activation is based on a stale revision",
                                 ErrorSubsystem::Editor);
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace Pane activation requires an idle initialized Session",
                                 ErrorSubsystem::Editor);
    }
    workspace::AcceptedState candidate = accepted_;
    DUCT_TRY(workspace::ActivatePaneTab(candidate.layout, intent.paneGroup, intent.pane));
    DUCT_TRY(FinalizeCommand(candidate, *paneRegistry_));
    return AcceptCandidate(std::move(candidate));
}

auto Session::ClosePane(const ClosePaneIntent& intent, const Geometry& geometry) -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace Pane close is based on stale geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace Pane close requires an idle initialized Session",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto descriptor, paneRegistry_->Find(intent.pane));
    if (!HasCapability(descriptor.get().capabilities, PaneCapabilities::Close)) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace Pane does not have close capability",
                                 ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(auto candidate, PrepareCloseCandidate(accepted_, intent.pane));
    DUCT_TRY(AcceptValidatedCandidate(std::move(candidate), geometry, intent.sizeTier));
    return Result<void>::Ok();
}

auto Session::ShowPane(const ShowPaneIntent& intent, const Geometry& geometry,
                       const SceneWorkspacePaneKeys& paneKeys) -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace Pane show is based on stale geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace Pane show requires an idle initialized Session",
                                 ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(auto prepared, PrepareShowPane(accepted_, intent.pane, *paneRegistry_, geometry,
                                                   intent.sizeTier, paneKeys));
    if (!prepared.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace Pane has no available recovery path",
                                 ErrorSubsystem::Editor);
    }
    auto show = std::move(*prepared);
    if (show.newWindowRect.has_value()) {
        DUCT_TRY_ASSIGN(auto windowId, AllocateFloatingWindowId());
        show.candidate.layout.floatingRoots.push_back({
            .windowId = windowId,
            .root = *show.projectedRoot,
            .logicalRect = *show.newWindowRect,
        });
    }
    return AcceptValidatedCandidate(std::move(show.candidate), geometry, intent.sizeTier,
                                    show.discardedRoot);
}

auto Session::ResetWorkspace(const ResetLayoutIntent& intent, const Geometry& geometry,
                             const SceneWorkspacePaneKeys& paneKeys,
                             const SceneWorkspaceLayoutMetrics& metrics) -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace reset is based on stale geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace reset requires an idle initialized Session",
                                 ErrorSubsystem::Editor);
    }
    const auto& workspaceRect = geometry.scopes.workspace;
    if (metrics.workspaceExtent.width != workspaceRect.width ||
        metrics.workspaceExtent.height != workspaceRect.height ||
        metrics.splitterThickness != geometry.splitterThickness) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Workspace reset metrics must describe the observed product geometry",
            ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(auto defaults,
                    BuildDefaultSceneWorkspaceLayout(*paneRegistry_, paneKeys, metrics));
    workspace::AcceptedState candidate{
        .layout = std::move(defaults.layout),
        .anchors = defaults.anchors,
        .toolStation = ToolStationState{},
    };
    const auto isBuiltInPane = [&](const PaneStableKey& pane) {
        return pane == paneKeys.hierarchy || pane == paneKeys.inspector ||
               pane == paneKeys.assetBrowser || pane == paneKeys.console || pane == paneKeys.output;
    };
    for (const auto& descriptor : paneRegistry_->Descriptors()) {
        if (!isBuiltInPane(descriptor.stableKey)) {
            candidate.hidden.panes.push_back({
                .pane = descriptor.stableKey,
                .recovery = DockedPaneRecovery{},
            });
        }
    }

    DUCT_TRY(AcceptValidatedCandidate(std::move(candidate), geometry, intent.sizeTier));
    return Result<void>::Ok();
}

auto Session::PressResize(const PressResizeIntent& intent, const Geometry& geometry)
    -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace resize press is based on stale geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr ||
        !PointIsFinite(intent.pointer)) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace resize press requires an idle initialized Session",
                                 ErrorSubsystem::Editor);
    }
    if (const auto* tree = std::get_if<TreeSplitterTarget>(&intent.target)) {
        const auto splitter = std::ranges::find(geometry.tree.splitters, tree->splitNode,
                                                &SplitterGeometry::splitNodeId);
        if (splitter == geometry.tree.splitters.end()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Workspace resize references an absent tree splitter",
                                     ErrorSubsystem::Editor);
        }
        if (accepted_.anchors.bottomStrip.root.has_value() &&
            accepted_.anchors.bottomStrip.collapsed) {
            DUCT_TRY_ASSIGN(const bool inStrip,
                            SubtreeContainsNode(accepted_.layout,
                                                *accepted_.anchors.bottomStrip.root,
                                                tree->splitNode));
            if (inStrip) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Bottom Strip splitters are frozen while the strip is collapsed",
                    ErrorSubsystem::Editor);
            }
        }
    } else if (const auto* shell = std::get_if<ShellSplitterTarget>(&intent.target)) {
        if (!IsShellSplitter(shell->splitter) ||
            std::ranges::find(geometry.shellSplitters, shell->splitter,
                              &ShellSplitterGeometry::splitter) == geometry.shellSplitters.end()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Workspace resize references an absent shell splitter",
                                     ErrorSubsystem::Editor);
        }
        if (shell->splitter == ShellSplitter::BottomStrip &&
            accepted_.anchors.bottomStrip.collapsed) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Collapsed Bottom Strip cannot be resized",
                                     ErrorSubsystem::Editor);
        }
    } else {
        return Result<void>::Err(ErrorCode::InvalidState, "Workspace resize target is invalid",
                                 ErrorSubsystem::Editor);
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

auto Session::MoveResize(const MoveResizeIntent& intent) -> Result<void> {
    auto* gesture = std::get_if<ResizeGesture>(&gesture_);
    if (gesture == nullptr || intent.acceptedRevision != revision_ ||
        intent.geometryGeneration == 0) {
        CancelWorkspaceGesture();
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace resize move is based on stale state",
                                 ErrorSubsystem::Editor);
    }
    if (!PointIsFinite(intent.pointer) || paneRegistry_ == nullptr) {
        CancelWorkspaceGesture();
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace resize move requires a finite pointer",
                                 ErrorSubsystem::Editor);
    }

    workspace::AcceptedState candidate = gesture->baseAccepted;
    const auto& geometry = gesture->baseGeometry;
    const float deltaX = intent.pointer.x - gesture->pressPointer.x;
    const float deltaY = intent.pointer.y - gesture->pressPointer.y;
    if (const auto* tree = std::get_if<TreeSplitterTarget>(&gesture->feedback.target)) {
        DUCT_TRY_ASSIGN(const auto localSide,
                        FindLocalSideBoundary(gesture->baseAccepted, tree->splitNode));
        if (!localSide.has_value()) {
            DUCT_TRY_ASSIGN(auto ratio, ResolveSplitRatio({
                                            .layout = gesture->baseAccepted.layout,
                                            .geometry = geometry,
                                            .splitNode = tree->splitNode,
                                            .pointer = intent.pointer,
                                        }));
            DUCT_TRY(SetSplitRatio(candidate.layout, tree->splitNode, ratio));
        } else {
            DUCT_TRY_ASSIGN(const auto localRect, FindNodeRect(geometry, localSide->root));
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
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Workspace resize lost its Outer Side range",
                                             ErrorSubsystem::Editor);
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
    } else if (const auto* shell = std::get_if<ShellSplitterTarget>(&gesture->feedback.target)) {
        if (shell->splitter == ShellSplitter::BottomStrip) {
            if (!geometry.scopes.bottomStrip.has_value()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Workspace resize lost the Bottom Strip",
                                         ErrorSubsystem::Editor);
            }
            const float desiredHeight = geometry.scopes.bottomStrip->height - deltaY;
            if (!std::isfinite(desiredHeight) || desiredHeight <= 0.0F) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Bottom Strip resize produced an invalid height",
                                         ErrorSubsystem::Editor);
            }
            if (!geometry.shellExtentRanges.bottomStripHeight.has_value()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Workspace resize lost the Bottom Strip range",
                                         ErrorSubsystem::Editor);
            }
            const auto& range = *geometry.shellExtentRanges.bottomStripHeight;
            candidate.anchors.bottomStrip.rememberedHeight =
                std::clamp(desiredHeight, range.minimum, range.maximum) / geometry.uiScale.Value();
        } else {
            const SceneDockEdge edge = shell->splitter == ShellSplitter::LeftSide
                                           ? SceneDockEdge::Left
                                           : SceneDockEdge::Right;
            DUCT_TRY_ASSIGN(const float baseWidth, OuterSideWidth(geometry, edge));
            DUCT_TRY_ASSIGN(const float sideDelta, SideDelta(edge, deltaX));
            const auto* range = SideExtentRange(geometry, edge);
            if (range == nullptr) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Workspace resize lost its Outer Side range",
                                         ErrorSubsystem::Editor);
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
        return Result<void>::Err(ErrorCode::InvalidState, "Workspace resize target is invalid",
                                 ErrorSubsystem::Editor);
    }

    DUCT_TRY(FinalizeCommand(candidate, *paneRegistry_));
    DUCT_TRY_ASSIGN([[maybe_unused]] auto solvedGeometry,
                    SolveCandidateGeometry(candidate, *paneRegistry_, geometry));
    return ApplyResizeCandidate(std::move(candidate));
}

void Session::ReleaseResize(const ReleaseResizeIntent& intent) {
    if (!std::holds_alternative<ResizeGesture>(gesture_) || intent.acceptedRevision != revision_) {
        CancelWorkspaceGesture();
        return;
    }
    CancelWorkspaceGesture();
}

auto Session::ResolveDockGestureHit(const Layout& layout, const Geometry& geometry,
                                    LogicalPoint pointer, HostId pointerHost,
                                    const FrozenPaneRegistry& paneRegistry,
                                    PaneCategory movingCategory)
    -> Result<std::optional<DockGestureHit>> {
    if (pointerHost.kind == HostKind::Primary &&
        PointInRect(geometry.scopes.viewportDockHost, pointer)) {
        return Result<std::optional<DockGestureHit>>::Ok(DockGestureHit{ViewportDockGestureHit{}});
    }
    if (pointerHost.kind == HostKind::Outside) {
        return Result<std::optional<DockGestureHit>>::Ok(std::nullopt);
    }

    const auto belongsToHost = [&](NodeId node) -> Result<bool> {
        std::optional<FloatingWindowId> floatingOwner;
        for (const auto& floatingRoot : layout.floatingRoots) {
            DUCT_TRY_ASSIGN(const auto contains,
                            SubtreeContainsNode(layout, floatingRoot.root, node));
            if (contains) {
                floatingOwner = floatingRoot.windowId;
                break;
            }
        }
        if (pointerHost.kind == HostKind::Primary) {
            return Result<bool>::Ok(!floatingOwner.has_value());
        }
        if (pointerHost.kind == HostKind::Floating) {
            return Result<bool>::Ok(pointerHost.floatingWindow.IsValid() &&
                                    floatingOwner == pointerHost.floatingWindow);
        }
        return Result<bool>::Ok(false);
    };

    std::optional<NodeId> hovered;
    float hoveredArea = 0.0F;
    for (const auto& nodeGeometry : geometry.tree.nodes) {
        const auto* node = FindNode(layout, nodeGeometry.nodeId);
        if (node == nullptr || !std::holds_alternative<PaneGroup>(node->content) ||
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

auto Session::PressPaneTab(const PressPaneTabIntent& intent) -> Result<void> {
    if (intent.baseRevision != revision_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Pane Tab press is based on a stale revision",
                                 ErrorSubsystem::Editor);
    }
    if (!PointerAndThresholdAreValid(intent.pointer, intent.dragThreshold)) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Pane Tab press requires finite pointer and drag threshold",
                                 ErrorSubsystem::Editor);
    }
    if (paneRegistry_ == nullptr || paneRegistry_->Find(intent.pane).IsErr()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Pane Tab press references an unregistered Pane",
                                 ErrorSubsystem::Editor);
    }
    const auto* sourceNode = FindNode(accepted_.layout, intent.sourcePaneGroup);
    const auto* sourceGroup =
        sourceNode == nullptr ? nullptr : std::get_if<PaneGroup>(&sourceNode->content);
    if (sourceGroup == nullptr ||
        std::ranges::find(sourceGroup->tabs, intent.pane) == sourceGroup->tabs.end()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Pane Tab press Pane does not belong to its source group",
                                 ErrorSubsystem::Editor);
    }

    CancelWorkspaceGesture();
    gesture_ = PaneTabGesture{
        .feedback =
            {
                .state = GestureState::Pressed,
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

auto Session::ResolveHostDock(const Geometry& geometry, NodeId sourceGroup,
                              std::span<const PaneStableKey> movingPanes, bool moveGroup,
                              LogicalPoint pointer) const -> Result<PaneDragProposal> {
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

auto Session::ResolvePaneDock(const Geometry& geometry, NodeId sourceGroup,
                              std::span<const PaneStableKey> movingPanes, bool moveGroup,
                              NodeId hoveredGroup, LogicalPoint pointer) const
    -> Result<PaneDragProposal> {
    PaneDragProposal proposal{};
    const PaneDragPayload payload{
        .kind = moveGroup ? PaneDragKind::Group : PaneDragKind::Tab,
        .sourceGroup = sourceGroup,
        .panes = movingPanes,
    };
    DUCT_TRY(ValidatePaneDrag(payload));
    const auto* hoveredNode = FindNode(accepted_.layout, hoveredGroup);
    const auto* hovered =
        hoveredNode == nullptr ? nullptr : std::get_if<PaneGroup>(&hoveredNode->content);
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
        DUCT_TRY_ASSIGN(auto resolvedTabTarget, ResolveDockTargets(geometry, publishedTargets));
        const auto targetGeometry =
            std::ranges::find(resolvedTabTarget, tabTarget, &DockTargetGeometry::target);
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
        proposal.preview = std::move(insert.preview);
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

auto Session::ResolvePaneTabProposal(const MovePaneTabIntent& intent, const Geometry* geometry,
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
            geometry == nullptr || gesture.feedback.state != GestureState::Dragging) {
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
        proposal.preview = std::move(insert.preview);
        proposal.preparedAction = PreparedPaneAction{PreparedPaneInsert{
            .candidate = std::move(insert.candidate),
            .destinationPaneGroup = insert.destinationPaneGroup,
            .destinationIndex = insert.destinationIndex,
        }};
        return Result<PaneDragProposal>::Ok(std::move(proposal));
    }

    if (!intent.destinationIndex.has_value()) {
        if (geometry == nullptr || paneRegistry_ == nullptr ||
            gesture.feedback.state != GestureState::Dragging) {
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
    const auto* sourceGroup =
        sourceNode == nullptr ? nullptr : std::get_if<PaneGroup>(&sourceNode->content);
    if (sourceGroup == nullptr || *intent.destinationIndex >= sourceGroup->tabs.size()) {
        return Result<PaneDragProposal>::Err(ErrorCode::InvalidState,
                                             "Pane Tab insertion is outside its source group",
                                             ErrorSubsystem::Editor);
    }
    const auto source = std::ranges::find(sourceGroup->tabs, gesture.feedback.pane);
    if (source == sourceGroup->tabs.end()) {
        return Result<PaneDragProposal>::Err(ErrorCode::InvalidState,
                                             "Pane Tab insertion source is no longer available",
                                             ErrorSubsystem::Editor);
    }
    const auto sourceIndex = static_cast<std::size_t>(source - sourceGroup->tabs.begin());
    if (sourceIndex == *intent.destinationIndex) {
        return Result<PaneDragProposal>::Ok(std::move(proposal));
    }

    workspace::AcceptedState candidate = accepted_;
    auto moved = workspace::MovePaneTab(candidate.layout, gesture.feedback.sourcePaneGroup,
                                        gesture.feedback.pane, *intent.destinationIndex);
    if (moved.IsErr()) {
        return Result<PaneDragProposal>::Err(std::move(moved).TakeError());
    }
    DUCT_TRY(FinalizeCommand(candidate, *paneRegistry_));
    proposal.preparedAction = PreparedPaneAction{PreparedPaneTabReorder{
        .candidate = std::move(candidate),
        .destinationIndex = *intent.destinationIndex,
    }};
    return Result<PaneDragProposal>::Ok(std::move(proposal));
}

auto Session::MovePaneTab(const MovePaneTabIntent& intent, const Geometry* geometry)
    -> Result<void> {
    auto* paneTabGesture = std::get_if<PaneTabGesture>(&gesture_);
    if (paneTabGesture == nullptr || paneTabGesture->baseRevision != revision_ ||
        intent.acceptedRevision != revision_) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    if (!PointIsFinite(intent.pointer)) {
        CancelWorkspaceGesture();
        return Result<void>::Err(ErrorCode::InvalidState, "Pane Tab pointer must be finite",
                                 ErrorSubsystem::Editor);
    }

    auto& gesture = *paneTabGesture;
    gesture.feedback.pointer = intent.pointer;
    if (gesture.feedback.state == GestureState::Pressed) {
        if (!CrossesDragThreshold(gesture.pressPointer, intent.pointer, gesture.dragThreshold)) {
            return Result<void>::Ok();
        }
        gesture.feedback.state = GestureState::Dragging;
    }

    auto proposal = ResolvePaneTabProposal(intent, geometry, gesture);
    if (proposal.IsErr()) {
        CancelWorkspaceGesture();
        return Result<void>::Err(std::move(proposal).TakeError());
    }
    ApplyPaneDragProposal(std::move(proposal).Unwrap(), gesture);
    return Result<void>::Ok();
}

auto Session::DetachPaneTab(const PaneTabGesture& gesture, LogicalPoint pointer,
                            const Geometry& geometry) -> Result<void> {
    if (paneRegistry_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Pane Tab detach requires an initialized Pane registry",
                                 ErrorSubsystem::Editor);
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
        const auto* sourceGroup =
            sourceNode == nullptr ? nullptr : std::get_if<PaneGroup>(&sourceNode->content);
        if (sourceGroup == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Pane Tab detach source group no longer exists",
                                     ErrorSubsystem::Editor);
        }
        if (sourceGroup->tabs.size() == 1U) {
            CancelWorkspaceGesture();
            return Result<void>::Ok();
        }
    }

    DUCT_TRY_ASSIGN(const auto sourceRect,
                    FindNodeRect(geometry, gesture.feedback.sourcePaneGroup));
    DUCT_TRY_ASSIGN(const auto sourceContract,
                    FindNodeContract(geometry, gesture.feedback.sourcePaneGroup));
    DUCT_TRY_ASSIGN(auto windowId, AllocateFloatingWindowId());
    workspace::AcceptedState candidate = accepted_;
    DUCT_TRY_ASSIGN(
        auto floatingRoot,
        ExtractPaneTab(candidate.layout, gesture.feedback.sourcePaneGroup, gesture.feedback.pane));
    candidate.layout.floatingRoots.push_back({
        .windowId = windowId,
        .root = floatingRoot,
        .logicalRect = ResolveDetachedFloatingWindowRect(sourceRect, pointer, sourceContract),
    });
    DUCT_TRY(FinalizeCommand(candidate, *paneRegistry_));
    DUCT_TRY_ASSIGN([[maybe_unused]] auto solved,
                    SolveCandidateGeometry(candidate, *paneRegistry_, geometry));
    return AcceptCandidate(std::move(candidate));
}

auto Session::ReleasePaneTab(const ReleasePaneTabIntent& intent, const Geometry* geometry)
    -> Result<void> {
    auto* paneTabGesture = std::get_if<PaneTabGesture>(&gesture_);
    if (paneTabGesture == nullptr || intent.baseRevision != revision_ ||
        intent.baseRevision != paneTabGesture->baseRevision) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }

    auto& gesture = *paneTabGesture;
    const auto feedback = gesture.feedback;
    if (feedback.state == GestureState::Pressed) {
        CancelWorkspaceGesture();
        if (!intent.releasedOverSourceTab) {
            return Result<void>::Ok();
        }
        if (accepted_.anchors.bottomStrip.root.has_value() &&
            accepted_.anchors.bottomStrip.collapsed) {
            if (geometry == nullptr || paneRegistry_ == nullptr) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Collapsed Bottom Strip Tab activation requires solved geometry",
                    ErrorSubsystem::Editor);
            }
            DUCT_TRY_ASSIGN(const auto inStrip,
                            SubtreeContainsNode(accepted_.layout,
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
        const auto* sourceGroup =
            sourceNode == nullptr ? nullptr : std::get_if<PaneGroup>(&sourceNode->content);
        if (sourceGroup != nullptr && sourceGroup->activePane == feedback.pane) {
            return Result<void>::Ok();
        }
        return ActivatePaneTab({.paneGroup = feedback.sourcePaneGroup,
                                .pane = feedback.pane,
                                .baseRevision = intent.baseRevision});
    }

    if (auto committed =
            CommitPreparedPaneAction(gesture.preparedAction, feedback.destinationIndex,
                                     feedback.destinationPaneGroup, feedback.highlightedTarget);
        committed.has_value()) {
        return AcceptCandidate(std::move(*committed));
    }
    if (feedback.state == GestureState::Dragging && intent.pointerHost.kind == HostKind::Outside) {
        if (geometry == nullptr) {
            CancelWorkspaceGesture();
            return Result<void>::Ok();
        }
        return DetachPaneTab(gesture, intent.pointer, *geometry);
    }
    auto* reorder = gesture.preparedAction.has_value()
                        ? std::get_if<PreparedPaneTabReorder>(&*gesture.preparedAction)
                        : nullptr;
    if (reorder == nullptr || !feedback.destinationIndex.has_value() ||
        reorder->destinationIndex != *feedback.destinationIndex) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    return AcceptCandidate(std::move(reorder->candidate));
}

auto Session::PrepareBottomStripCoverage(BottomStripCoverage coverage,
                                         const Geometry& geometry) const
    -> Result<PreparedBottomStripCoverage> {
    if (paneRegistry_ == nullptr || !accepted_.anchors.bottomStrip.root.has_value()) {
        return Result<PreparedBottomStripCoverage>::Err(
            ErrorCode::InvalidState,
            "Bottom Strip coverage requires an initialized visible Bottom Strip",
            ErrorSubsystem::Editor);
    }

    workspace::AcceptedState candidate = accepted_;
    auto& bottomStrip = candidate.anchors.bottomStrip;
    bottomStrip.coverage = coverage;
    DUCT_TRY(FinalizeCommand(candidate, *paneRegistry_));
    DUCT_TRY_ASSIGN(auto candidateGeometry,
                    SolveCandidateGeometry(candidate, *paneRegistry_, geometry));
    if (!candidateGeometry.scopes.bottomStrip.has_value()) {
        return Result<PreparedBottomStripCoverage>::Err(
            ErrorCode::InvalidState,
            "Bottom Strip coverage candidate requires solved container geometry",
            ErrorSubsystem::Editor);
    }
    const auto bottomStripRect = *candidateGeometry.scopes.bottomStrip;
    DockPreviewGeometry preview{
        .affectedRect = bottomStripRect,
        .incomingRect = bottomStripRect,
    };
    return Result<PreparedBottomStripCoverage>::Ok({
        .coverage = coverage,
        .candidate = std::move(candidate),
        .preview = std::move(preview),
    });
}

auto Session::PressBottomStripSpanGrip(const PressBottomStripSpanGripIntent& intent)
    -> Result<void> {
    if (intent.baseRevision != revision_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Bottom Strip Span Grip press is based on stale Workspace state",
                                 ErrorSubsystem::Editor);
    }
    if (!accepted_.anchors.bottomStrip.root.has_value() ||
        !PointerAndThresholdAreValid(intent.pointer, intent.dragThreshold)) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Bottom Strip Span Grip press requires a visible strip and finite input",
            ErrorSubsystem::Editor);
    }
    CancelWorkspaceGesture();
    gesture_ = BottomStripSpanGesture{
        .feedback = {.state = GestureState::Pressed, .pointer = intent.pointer},
        .pressPointer = intent.pointer,
        .dragThreshold = intent.dragThreshold,
        .baseRevision = intent.baseRevision,
    };
    return Result<void>::Ok();
}

auto Session::MoveBottomStripSpanGrip(const MoveBottomStripSpanGripIntent& intent,
                                      const Geometry& geometry) -> Result<void> {
    auto* gesture = std::get_if<BottomStripSpanGesture>(&gesture_);
    if (gesture == nullptr || gesture->baseRevision != revision_ ||
        intent.acceptedRevision != revision_) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    if (!PointIsFinite(intent.pointer) || !std::isfinite(intent.frameDeltaSeconds) ||
        intent.frameDeltaSeconds <= 0.0F) {
        CancelWorkspaceGesture();
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Bottom Strip Span Grip movement requires finite frame input",
                                 ErrorSubsystem::Editor);
    }

    gesture->feedback.pointer = intent.pointer;
    gesture->holdDurationSeconds += intent.frameDeltaSeconds;
    if (gesture->feedback.state == GestureState::Pressed) {
        const bool movedPastThreshold =
            CrossesDragThreshold(gesture->pressPointer, intent.pointer, gesture->dragThreshold);
        const bool heldLongEnough =
            gesture->holdDurationSeconds >= kBottomStripSpanHoldDurationSeconds;
        if (!movedPastThreshold && !heldLongEnough) {
            return Result<void>::Ok();
        }
        gesture->feedback.state = GestureState::Dragging;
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

auto Session::ReleaseBottomStripSpanGrip(const ReleaseBottomStripSpanGripIntent& intent)
    -> Result<void> {
    auto* gesture = std::get_if<BottomStripSpanGesture>(&gesture_);
    if (gesture == nullptr || intent.baseRevision != revision_ ||
        gesture->baseRevision != revision_) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    if (gesture->feedback.state != GestureState::Dragging ||
        !gesture->feedback.highlightedCoverage.has_value() ||
        !gesture->preparedCoverage.has_value() ||
        gesture->preparedCoverage->coverage != *gesture->feedback.highlightedCoverage) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    return AcceptCandidate(std::move(gesture->preparedCoverage->candidate));
}

auto Session::PressPaneGroupDrag(const PressPaneGroupDragIntent& intent) -> Result<void> {
    if (intent.baseRevision != revision_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Pane group drag press is based on a stale revision",
                                 ErrorSubsystem::Editor);
    }
    if (!PointerAndThresholdAreValid(intent.pointer, intent.dragThreshold)) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Pane group drag press requires finite pointer and threshold",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto tabs, CollectGroupTabs(accepted_.layout, intent.sourcePaneGroup));
    (void)tabs;
    CancelWorkspaceGesture();
    gesture_ = PaneGroupDragGesture{
        .feedback =
            {
                .state = GestureState::Pressed,
                .sourcePaneGroup = intent.sourcePaneGroup,
                .pointer = intent.pointer,
            },
        .pressPointer = intent.pointer,
        .dragThreshold = intent.dragThreshold,
        .baseRevision = intent.baseRevision,
    };
    return Result<void>::Ok();
}

auto Session::ResolvePaneGroupProposal(const MovePaneGroupDragIntent& intent,
                                       const Geometry* geometry,
                                       const PaneGroupDragGesture& gesture) const
    -> Result<PaneDragProposal> {
    PaneDragProposal proposal{.destinationIndex = intent.destinationIndex};
    if (paneRegistry_ == nullptr) {
        return Result<PaneDragProposal>::Err(
            ErrorCode::InvalidState, "Pane group drag requires an initialized Pane registry",
            ErrorSubsystem::Editor);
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
            gesture.feedback.state != GestureState::Dragging ||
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
        proposal.preview = std::move(insert.preview);
        proposal.preparedAction = PreparedPaneAction{PreparedPaneInsert{
            .candidate = std::move(insert.candidate),
            .destinationPaneGroup = insert.destinationPaneGroup,
            .destinationIndex = insert.destinationIndex,
        }};
        return Result<PaneDragProposal>::Ok(std::move(proposal));
    }

    if (geometry == nullptr || gesture.feedback.state != GestureState::Dragging) {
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

auto Session::MovePaneGroupDrag(const MovePaneGroupDragIntent& intent, const Geometry* geometry)
    -> Result<void> {
    auto* groupGesture = std::get_if<PaneGroupDragGesture>(&gesture_);
    if (groupGesture == nullptr || groupGesture->baseRevision != revision_ ||
        intent.acceptedRevision != revision_) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    if (!PointIsFinite(intent.pointer)) {
        CancelWorkspaceGesture();
        return Result<void>::Err(ErrorCode::InvalidState, "Pane group drag pointer must be finite",
                                 ErrorSubsystem::Editor);
    }

    auto& gesture = *groupGesture;
    gesture.feedback.pointer = intent.pointer;
    if (gesture.feedback.state == GestureState::Pressed) {
        if (!CrossesDragThreshold(gesture.pressPointer, intent.pointer, gesture.dragThreshold)) {
            return Result<void>::Ok();
        }
        gesture.feedback.state = GestureState::Dragging;
    }

    auto proposal = ResolvePaneGroupProposal(intent, geometry, gesture);
    if (proposal.IsErr()) {
        CancelWorkspaceGesture();
        return Result<void>::Err(std::move(proposal).TakeError());
    }
    ApplyPaneDragProposal(std::move(proposal).Unwrap(), gesture);
    return Result<void>::Ok();
}

auto Session::DetachPaneGroup(const PaneGroupDragGesture& gesture, LogicalPoint pointer,
                              const Geometry& geometry) -> Result<void> {
    if (paneRegistry_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Pane group detach requires an initialized Pane registry",
                                 ErrorSubsystem::Editor);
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
                    FindNodeRect(geometry, gesture.feedback.sourcePaneGroup));
    DUCT_TRY_ASSIGN(const auto sourceContract,
                    FindNodeContract(geometry, gesture.feedback.sourcePaneGroup));
    DUCT_TRY_ASSIGN(auto windowId, AllocateFloatingWindowId());
    workspace::AcceptedState candidate = accepted_;
    DUCT_TRY_ASSIGN(auto floatingRoot,
                    ExtractPaneGroup(candidate.layout, gesture.feedback.sourcePaneGroup));
    candidate.layout.floatingRoots.push_back({
        .windowId = windowId,
        .root = floatingRoot,
        .logicalRect = ResolveDetachedFloatingWindowRect(sourceRect, pointer, sourceContract),
    });
    DUCT_TRY(FinalizeCommand(candidate, *paneRegistry_));
    DUCT_TRY_ASSIGN([[maybe_unused]] auto solved,
                    SolveCandidateGeometry(candidate, *paneRegistry_, geometry));
    return AcceptCandidate(std::move(candidate));
}

auto Session::ReleasePaneGroupDrag(const ReleasePaneGroupDragIntent& intent,
                                   const Geometry* geometry) -> Result<void> {
    auto* groupGesture = std::get_if<PaneGroupDragGesture>(&gesture_);
    if (groupGesture == nullptr || intent.baseRevision != revision_ ||
        intent.baseRevision != groupGesture->baseRevision) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }

    auto& gesture = *groupGesture;
    if (gesture.feedback.state == GestureState::Pressed) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    if (auto committed = CommitPreparedPaneAction(
            gesture.preparedAction, gesture.feedback.destinationIndex,
            gesture.feedback.destinationPaneGroup, gesture.feedback.highlightedTarget);
        committed.has_value()) {
        return AcceptCandidate(std::move(*committed));
    }
    if (intent.pointerHost.kind == HostKind::Outside) {
        if (geometry == nullptr) {
            CancelWorkspaceGesture();
            return Result<void>::Ok();
        }
        return DetachPaneGroup(gesture, intent.pointer, *geometry);
    }
    CancelWorkspaceGesture();
    return Result<void>::Ok();
}

auto Session::CloseFloatingWindow(const CloseFloatingWindowIntent& intent) -> Result<void> {
    if (intent.baseRevision != revision_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Floating Window close is based on a stale revision",
                                 ErrorSubsystem::Editor);
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr ||
        !intent.window.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Floating Window close requires an idle initialized Workspace Session",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto candidate, PrepareCloseFloatingWindow(accepted_, intent.window));
    DUCT_TRY(FinalizeCommand(candidate, *paneRegistry_));
    return AcceptCandidate(std::move(candidate));
}

auto Session::UpdateFloatingWindowPlacements(std::span<const FloatingWindowPlacement> placements)
    -> Result<void> {
    if (placements.empty()) {
        return Result<void>::Ok();
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Floating Window placement update requires an idle initialized Workspace Session",
            ErrorSubsystem::Editor);
    }

    std::unordered_set<std::uint64_t> updatedWindows;
    workspace::AcceptedState candidate = accepted_;
    bool changed = false;
    for (const auto& placement : placements) {
        const auto& rect = placement.logicalRect;
        if (!placement.window.IsValid() || !std::isfinite(rect.x) || !std::isfinite(rect.y) ||
            !std::isfinite(rect.width) || !std::isfinite(rect.height) || rect.width <= 0.0F ||
            rect.height <= 0.0F || !updatedWindows.insert(placement.window.Value()).second) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Floating Window placement update requires unique valid windows and geometry",
                ErrorSubsystem::Editor);
        }
        auto root = std::ranges::find(candidate.layout.floatingRoots, placement.window,
                                      &FloatingRoot::windowId);
        if (root == candidate.layout.floatingRoots.end()) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Floating Window placement update references an unknown Window",
                ErrorSubsystem::Editor);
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
    DUCT_TRY(ValidateAcceptedState(candidate, *paneRegistry_));
    return AcceptCandidate(std::move(candidate));
}

void Session::CancelWorkspaceGesture() noexcept {
    gesture_ = std::monostate{};
}

auto Session::SetBottomStripCollapsed(const SetBottomStripCollapsedIntent& intent,
                                      const Geometry& geometry) -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Bottom Strip collapse is based on stale geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Bottom Strip collapse requires an idle initialized Session",
                                 ErrorSubsystem::Editor);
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

auto Session::SetContextDeckExpanded(const SetContextDeckExpandedIntent& intent,
                                     const Geometry& geometry) -> Result<void> {
    if (intent.baseRevision != revision_ || intent.geometryGeneration == 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Context Deck expand is based on stale geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Context Deck expand requires an idle initialized Session",
                                 ErrorSubsystem::Editor);
    }
    if (accepted_.toolStation.contextDeckExpanded == intent.expanded) {
        return Result<void>::Ok();
    }

    workspace::AcceptedState candidate = accepted_;
    candidate.toolStation.contextDeckExpanded = intent.expanded;
    DUCT_TRY(AcceptValidatedCandidate(std::move(candidate), geometry, intent.sizeTier));
    return Result<void>::Ok();
}

auto Session::AdvanceAcceptedState(workspace::AcceptedState candidate) -> Result<void> {
    if (revision_ == std::numeric_limits<std::uint64_t>::max()) {
        CancelWorkspaceGesture();
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace revision cannot advance past its maximum value",
                                 ErrorSubsystem::Editor);
    }
    candidate.viewport.reset();
    accepted_ = std::move(candidate);
    ++revision_;
    persistenceDirty_ = true;
    return Result<void>::Ok();
}

auto Session::AcceptCandidate(workspace::AcceptedState candidate) -> Result<void> {
    DUCT_TRY(AdvanceAcceptedState(std::move(candidate)));
    CancelWorkspaceGesture();
    return Result<void>::Ok();
}

auto Session::AcceptValidatedCandidate(workspace::AcceptedState candidate, const Geometry& geometry,
                                       SizeTier sizeTier, std::optional<NodeId> discardedRoot)
    -> Result<void> {
    std::array<NodeId, 1> discardedEmptyPaneTrees{};
    std::span<const NodeId> discardedEmptyPaneTreeSpan;
    if (discardedRoot.has_value()) {
        discardedEmptyPaneTrees.front() = *discardedRoot;
        discardedEmptyPaneTreeSpan = discardedEmptyPaneTrees;
    }
    DUCT_TRY(FinalizeCommand(candidate, *paneRegistry_, discardedEmptyPaneTreeSpan));
    DUCT_TRY(ValidateCommandGeometry(candidate, *paneRegistry_, geometry, sizeTier));
    return AcceptCandidate(std::move(candidate));
}

auto Session::CommitPreparedPaneAction(std::optional<PreparedPaneAction>& action,
                                       const std::optional<std::size_t>& destinationIndex,
                                       const std::optional<NodeId>& destinationPaneGroup,
                                       const std::optional<SceneDockTarget>& highlightedTarget)
    -> std::optional<workspace::AcceptedState> {
    if (!action.has_value()) {
        return std::nullopt;
    }
    if (auto* insert = std::get_if<PreparedPaneInsert>(&*action);
        insert != nullptr && destinationPaneGroup.has_value() &&
        insert->destinationPaneGroup == *destinationPaneGroup && destinationIndex.has_value() &&
        insert->destinationIndex == *destinationIndex) {
        return std::optional<workspace::AcceptedState>{std::move(insert->candidate)};
    }
    if (auto* split = std::get_if<PreparedPaneSplit>(&*action);
        split != nullptr && highlightedTarget.has_value() && split->target == *highlightedTarget) {
        return std::optional<workspace::AcceptedState>{std::move(split->candidate)};
    }
    return std::nullopt;
}

auto Session::ApplyResizeCandidate(workspace::AcceptedState candidate) -> Result<void> {
    return AdvanceAcceptedState(std::move(candidate));
}

auto Session::CreatePersistenceSnapshot() const -> PersistenceSnapshot {
    return {.acceptedState = accepted_, .revision = revision_};
}

auto Session::AcknowledgePersistenceWrite(std::uint64_t persistedRevision) -> Result<void> {
    if (persistedRevision > revision_) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Workspace persistence acknowledgement references a future revision",
            ErrorSubsystem::Editor);
    }
    if (persistedRevision == revision_) {
        persistenceDirty_ = false;
    }
    return Result<void>::Ok();
}

} // namespace duct::editor::workspace
