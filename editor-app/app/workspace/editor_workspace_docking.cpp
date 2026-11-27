#include "editor_workspace_session_internal.h"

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

using session_detail::CollectGroupTabs;
using session_detail::FinalizeCommand;
using session_detail::PointInRect;
using session_detail::SolveCandidateGeometry;

namespace {

constexpr std::array<SceneDockTarget, 6> kHostDockTargets{
    SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = SceneDockEdge::Left},
    SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = SceneDockEdge::Right},
    SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = SceneDockEdge::Bottom},
    SceneDockEdgeTarget{.scope = SceneDockScope::Outer, .edge = SceneDockEdge::Left},
    SceneDockEdgeTarget{.scope = SceneDockScope::Outer, .edge = SceneDockEdge::Right},
    SceneDockEdgeTarget{.scope = SceneDockScope::Outer, .edge = SceneDockEdge::Bottom},
};

[[nodiscard]] auto ResolveSplitPlacement(SceneDockPlacement placement) -> Result<SplitPlacement>;

} // namespace

namespace session_detail {

[[nodiscard]] auto PointInRect(const LogicalRect& rect, LogicalPoint point) noexcept -> bool {
    return point.x >= rect.x && point.x <= rect.x + rect.width && point.y >= rect.y &&
           point.y <= rect.y + rect.height;
}

} // namespace session_detail

namespace {

[[nodiscard]] auto FindDockTargetAtPoint(std::span<const DockTargetGeometry> targets,
                                         LogicalPoint point) noexcept -> const DockTargetGeometry* {
    const auto found = std::ranges::find_if(targets, [&](const auto& target) {
        return target.enabled && PointInRect(target.hitRect, point);
    });
    return found == targets.end() ? nullptr : &*found;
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

} // namespace

namespace session_detail {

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

} // namespace session_detail

namespace {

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

} // namespace

namespace session_detail {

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

} // namespace session_detail

namespace {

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

} // namespace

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

} // namespace duct::editor::workspace
