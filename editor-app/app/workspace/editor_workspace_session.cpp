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

template <typename Value> [[nodiscard]] auto SessionError(std::string message) -> Result<Value> {
    return Result<Value>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto PointIsFinite(EditorWorkspaceLogicalPoint point) noexcept -> bool {
    return std::isfinite(point.x) && std::isfinite(point.y);
}

[[nodiscard]] auto FindBottomStripAttachment(const EditorWorkspaceLayout& layout,
                                             EditorWorkspaceNodeId stripRoot)
    -> Result<EditorWorkspaceNodeId> {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node.content);
        if (split != nullptr && split->axis == EditorWorkspaceSplitAxis::TopBottom &&
            split->second == stripRoot) {
            return Result<EditorWorkspaceNodeId>::Ok(node.id);
        }
    }
    return SessionError<EditorWorkspaceNodeId>(
        "Bottom Strip must be the trailing child of a TopBottom split");
}

[[nodiscard]] auto ReconcileBottomStripSpanPlacement(EditorWorkspaceAcceptedState& candidate)
    -> Result<void> {
    if (!candidate.anchors.bottomStrip.has_value()) {
        return Result<void>::Ok();
    }

    const auto& bottomStrip = *candidate.anchors.bottomStrip;
    DUCT_TRY_ASSIGN(const auto attachment,
                    FindBottomStripAttachment(candidate.layout, bottomStrip.root));
    const auto attachmentNode =
        std::ranges::find(candidate.layout.nodes.Nodes(), attachment, &EditorWorkspaceNode::id);
    const auto* attachmentSplit =
        attachmentNode == candidate.layout.nodes.Nodes().end()
            ? nullptr
            : std::get_if<EditorWorkspaceBinarySplit>(&attachmentNode->content);
    if (attachmentSplit == nullptr) {
        return SessionError<void>("Bottom Strip attachment must remain a binary split");
    }

    DUCT_TRY_ASSIGN(const auto targetRoot,
                    ResolveSceneBottomStripAttachmentTarget(candidate.layout, candidate.anchors,
                                                            bottomStrip.span));
    const bool placementMatchesSpan = attachmentSplit->first == targetRoot;
    if (placementMatchesSpan) {
        return Result<void>::Ok();
    }

    return RelocateEditorWorkspaceBottomStrip(candidate.layout, bottomStrip.root, targetRoot);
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
    const auto found = std::ranges::find_if(
        targets, [&](const auto& target) { return PointInRect(target.hitRect, point); });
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

[[nodiscard]] auto PreserveMainWorkAreaForViewportSplit(EditorWorkspaceAcceptedState& candidate,
                                                        EditorWorkspaceNodeId viewportSplit)
    -> Result<void> {
    const auto currentRoot = candidate.anchors.mainWorkAreaRoot;
    DUCT_TRY_ASSIGN(
        const auto currentContainsSplit,
        EditorWorkspaceSubtreeContainsNode(candidate.layout, currentRoot, viewportSplit));
    if (currentContainsSplit) {
        return Result<void>::Ok();
    }

    DUCT_TRY_ASSIGN(
        const auto splitContainsCurrent,
        EditorWorkspaceSubtreeContainsNode(candidate.layout, viewportSplit, currentRoot));
    if (!splitContainsCurrent) {
        return SessionError<void>(
            "Viewport split must preserve the existing main work area relationship");
    }
    candidate.anchors.mainWorkAreaRoot = viewportSplit;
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

[[nodiscard]] auto PersistAlignedAncestorReflow(EditorWorkspaceAcceptedState& candidate,
                                                const EditorWorkspaceGeometry& solvedGeometry,
                                                EditorWorkspaceNodeId localSplit,
                                                EditorWorkspaceSplitAxis axis,
                                                float requiredAxisLength) -> Result<bool> {
    DUCT_TRY_ASSIGN(const auto localRect, FindNodeGeometryRect(solvedGeometry, localSplit));
    float remainingLength = requiredAxisLength - AxisLength(localRect, axis);
    if (!std::isfinite(remainingLength)) {
        return SessionError<bool>("Pane split reflow requires a finite axis length");
    }
    if (remainingLength <= 0.0F) {
        return Result<bool>::Ok(false);
    }

    bool changed = false;
    auto current = localSplit;
    while (const auto parentId = FindParentSplitNode(candidate.layout, current)) {
        const auto* parentNode = FindNode(candidate.layout, *parentId);
        const auto* parent = parentNode == nullptr
                                 ? nullptr
                                 : std::get_if<EditorWorkspaceBinarySplit>(&parentNode->content);
        if (parent == nullptr) {
            return SessionError<bool>("Pane split reflow requires a valid ancestor split");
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
        const float available = AxisLength(parentRect, axis) - solvedGeometry.splitterThickness;
        const float branchLength = AxisLength(branchRect, axis);
        const float siblingMinimum = AxisMinimum(siblingContract, axis, solvedGeometry.sizeTier);
        const float availableGrowth = available - siblingMinimum - branchLength;
        if (!std::isfinite(available) || !std::isfinite(availableGrowth)) {
            return SessionError<bool>("Pane split reflow produced invalid ancestor geometry");
        }
        if (availableGrowth > 0.0F) {
            const float growth = std::min(remainingLength, availableGrowth);
            const float desiredBranchLength = branchLength + growth;
            const float firstLength =
                branchIsFirst ? desiredBranchLength : available - desiredBranchLength;
            const float ratio = firstLength / available;
            if (!std::isfinite(ratio) || ratio <= 0.0F || ratio >= 1.0F) {
                return SessionError<bool>("Pane split reflow produced an invalid ancestor ratio");
            }
            DUCT_TRY(SetEditorWorkspaceSplitRatio(candidate.layout, *parentId, ratio));
            changed = true;
            remainingLength -= growth;
            if (remainingLength <= std::numeric_limits<float>::epsilon()) {
                return Result<bool>::Ok(changed);
            }
        }
        current = *parentId;
    }
    return SessionError<bool>(
        "Pane split reflow cannot preserve equal panes and adjacent minimums");
}

[[nodiscard]] auto ExtendBottomStripSpanForViewportSideDock(EditorWorkspaceAcceptedState& candidate,
                                                            SceneDockPlacement placement)
    -> Result<void> {
    if (placement != SceneDockPlacement::Left && placement != SceneDockPlacement::Right) {
        return SessionError<void>("Bottom Strip span extension requires a Viewport side Dock");
    }
    if (!candidate.anchors.bottomStrip.has_value()) {
        return Result<void>::Ok();
    }
    if (placement == SceneDockPlacement::Left) {
        candidate.anchors.bottomStrip->span.left = EditorBottomStripLeftBoundary::Workspace;
    } else {
        candidate.anchors.bottomStrip->span.right = EditorBottomStripRightBoundary::Workspace;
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

[[nodiscard]] auto ViewportDockPlacements(EditorPaneCategory category, bool hasBottomStrip)
    -> std::vector<SceneDockPlacement> {
    std::vector<SceneDockPlacement> placements{SceneDockPlacement::Left, SceneDockPlacement::Right};
    if (category == EditorPaneCategory::Utility && !hasBottomStrip) {
        placements.push_back(SceneDockPlacement::Bottom);
    }
    return placements;
}

[[nodiscard]] auto DockTargetPlacementOf(const SceneDockTarget& target) -> SceneDockPlacement {
    return std::visit([](const auto& typed) { return typed.placement; }, target);
}

[[nodiscard]] auto ViewportSplitApplyTarget(const SceneDockViewportTarget& target)
    -> SceneDockTarget {
    if (target.placement == SceneDockPlacement::Bottom) {
        return SceneDockTarget{
            SceneDockMainWorkAreaTarget{.placement = SceneDockPlacement::Bottom}};
    }
    return SceneDockTarget{target};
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

[[nodiscard]] auto FindIncomingPaneGroupId(const EditorWorkspaceLayout& layout,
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
                                              std::span<const SceneDockTarget> approvedTargets,
                                              EditorWorkspaceLogicalPoint pointer)
    -> Result<DockTargetSelection> {
    auto resolvedTargets = ResolveWorkspaceDockTargets(geometry, approvedTargets);
    if (resolvedTargets.IsErr()) {
        return Result<DockTargetSelection>::Err(std::move(resolvedTargets).TakeError());
    }

    DockTargetSelection selection{
        .dockTargets = std::move(resolvedTargets).Unwrap(),
    };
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
    EditorWorkspaceAcceptedState& candidate, const FrozenEditorPaneRegistry& paneRegistry,
    std::optional<EditorWorkspaceNodeId> preservedSubtreeRoot = std::nullopt) -> Result<void>;

[[nodiscard]] auto SolveWorkspaceCandidateGeometry(const EditorWorkspaceAcceptedState& candidate,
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

[[nodiscard]] auto ReflowEqualPaneSplitCandidateGeometry(
    EditorWorkspaceAcceptedState& candidate, const FrozenEditorPaneRegistry& paneRegistry,
    const EditorWorkspaceGeometry& currentGeometry, EditorWorkspaceGeometry candidateGeometry,
    EditorWorkspaceNodeId incomingGroup, const EditorWorkspaceEqualPaneSplit& plan,
    std::string_view missingLocalSplitMessage) -> Result<EditorWorkspaceGeometry> {
    if (!plan.requiresAlignedAncestorReflow) {
        return Result<EditorWorkspaceGeometry>::Ok(std::move(candidateGeometry));
    }

    const auto localSplit = FindParentSplitNode(candidate.layout, incomingGroup);
    if (!localSplit.has_value()) {
        return SessionError<EditorWorkspaceGeometry>(std::string(missingLocalSplitMessage));
    }
    DUCT_TRY_ASSIGN(const bool ratioChanged,
                    PersistAlignedAncestorReflow(candidate, candidateGeometry, *localSplit,
                                                 plan.axis, plan.requiredAxisLength));
    if (!ratioChanged) {
        return Result<EditorWorkspaceGeometry>::Ok(std::move(candidateGeometry));
    }
    return SolveWorkspaceCandidateGeometry(candidate, paneRegistry, currentGeometry);
}

[[nodiscard]] auto FinalizeViewportDockCandidate(EditorWorkspaceAcceptedState candidate,
                                                 const FrozenEditorPaneRegistry& paneRegistry,
                                                 const EditorWorkspaceGeometry& currentGeometry,
                                                 const EditorPaneStableKey& movingPane,
                                                 EditorWorkspaceNodeId dockedPaneGroup,
                                                 SceneDockViewportTarget viewportTarget)
    -> Result<PreparedPaneDockSplit> {
    const SceneDockTarget target{viewportTarget};
    const auto placement = viewportTarget.placement;
    if (placement == SceneDockPlacement::Bottom) {
        DUCT_TRY_ASSIGN(auto descriptor, paneRegistry.Find(movingPane));
        candidate.anchors.bottomStrip = SceneWorkspaceBottomStrip{
            .root = dockedPaneGroup,
            .span = EditorBottomStripSpan{},
            .rememberedHeight = descriptor.get().sizeContract.ideal.height,
        };
    } else {
        DUCT_TRY(ExtendBottomStripSpanForViewportSideDock(candidate, placement));
    }

    DUCT_TRY(FinalizeWorkspaceCommand(candidate, paneRegistry));
    DUCT_TRY_ASSIGN(auto candidateGeometry,
                    SolveWorkspaceCandidateGeometry(candidate, paneRegistry, currentGeometry));
    DUCT_TRY_ASSIGN(auto incomingGroup, FindIncomingPaneGroupId(candidate.layout, movingPane));
    DUCT_TRY_ASSIGN(auto preview, ResolveWorkspaceDockPreviewGeometry(
                                      candidate.layout, candidateGeometry, incomingGroup));
    return Result<PreparedPaneDockSplit>::Ok({
        .candidate = std::move(candidate),
        .target = target,
        .preview = std::move(preview),
    });
}

[[nodiscard]] auto
PreparePaneLeafSplit(const EditorWorkspaceAcceptedState& accepted,
                     const FrozenEditorPaneRegistry& paneRegistry,
                     const EditorWorkspaceGeometry& geometry, EditorWorkspaceNodeId sourceGroup,
                     const EditorPaneStableKey& pane, const SceneDockTarget& target)
    -> Result<PreparedPaneDockSplit> {
    const auto* paneTarget = std::get_if<SceneDockPaneLeafTarget>(&target);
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
    if (candidate.anchors.bottomStrip.has_value() &&
        candidate.anchors.bottomStrip->root == paneTarget->paneGroup) {
        candidate.anchors.bottomStrip->root = applied.Unwrap().split;
    }
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, paneRegistry, applied.Unwrap().split));
    DUCT_TRY_ASSIGN(auto candidateGeometry,
                    SolveWorkspaceCandidateGeometry(candidate, paneRegistry, geometry));
    DUCT_TRY_ASSIGN(auto incomingGroup, FindIncomingPaneGroupId(candidate.layout, pane));
    DUCT_TRY_ASSIGN(candidateGeometry,
                    ReflowEqualPaneSplitCandidateGeometry(
                        candidate, paneRegistry, geometry, std::move(candidateGeometry),
                        incomingGroup, plan,
                        "Pane split reflow cannot find the committed local split"));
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
[[nodiscard]] auto
ResolveGeometryOnlyDockTargetTabInsertionIndex(const EditorWorkspaceLogicalRect& hitRect,
                                               EditorWorkspaceLogicalPoint pointer,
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

struct PreparedPaneTabInsertState {
    EditorWorkspaceAcceptedState candidate;
    EditorWorkspaceNodeId destinationPaneGroup;
    std::size_t destinationIndex = 0;
};

[[nodiscard]] auto
PreparePaneTabInsert(const EditorWorkspaceAcceptedState& accepted,
                     const FrozenEditorPaneRegistry& paneRegistry,
                     EditorWorkspaceNodeId sourceGroup, EditorWorkspaceNodeId destinationGroup,
                     const EditorPaneStableKey& pane, std::size_t destinationIndex)
    -> Result<PreparedPaneTabInsertState> {
    if (sourceGroup == destinationGroup) {
        return SessionError<PreparedPaneTabInsertState>(
            "Pane tab insert requires a different destination group");
    }
    const std::array movingPanes{pane};
    const SceneDockTarget target{SceneDockPaneLeafTarget{
        .paneGroup = destinationGroup,
        .placement = SceneDockPlacement::Tab,
    }};
    DUCT_TRY(EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                     {.movingPanes = movingPanes, .target = target}));
    EditorWorkspaceAcceptedState candidate = accepted;
    DUCT_TRY(TransferEditorWorkspacePaneTab(candidate.layout, sourceGroup, destinationGroup, pane,
                                            destinationIndex));
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, paneRegistry));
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

[[nodiscard]] auto FindDirectSplitSibling(const EditorWorkspaceLayout& layout,
                                          EditorWorkspaceNodeId parent, EditorWorkspaceNodeId child)
    -> std::optional<EditorWorkspaceNodeId> {
    const auto* node = FindNode(layout, parent);
    const auto* split =
        node == nullptr ? nullptr : std::get_if<EditorWorkspaceBinarySplit>(&node->content);
    if (split == nullptr) {
        return std::nullopt;
    }
    if (split->first == child) {
        return split->second;
    }
    if (split->second == child) {
        return split->first;
    }
    return std::nullopt;
}

[[nodiscard]] auto ResolveSplitLayoutTarget(const EditorWorkspaceLayout& layout,
                                            EditorWorkspaceNodeId sourceGroup,
                                            EditorWorkspaceNodeId splitTarget)
    -> EditorWorkspaceNodeId {
    const auto sibling = FindDirectSplitSibling(layout, splitTarget, sourceGroup);
    return sibling.value_or(splitTarget);
}

[[nodiscard]] auto
SyncBottomStripAfterGroupMove(EditorWorkspaceAcceptedState& candidate,
                              EditorWorkspaceNodeId sourceGroup,
                              std::optional<EditorWorkspaceNodeId> destinationGroup,
                              std::optional<EditorWorkspaceNodeId> appliedSplit) -> Result<void> {
    if (!candidate.anchors.bottomStrip.has_value()) {
        return Result<void>::Ok();
    }
    auto& strip = *candidate.anchors.bottomStrip;
    const auto previousRoot = strip.root;
    DUCT_TRY_ASSIGN(
        [[maybe_unused]] const auto sourceWasInPreviousStrip,
        EditorWorkspaceSubtreeContainsNode(candidate.layout, previousRoot, sourceGroup));
    if (previousRoot == sourceGroup) {
        if (destinationGroup.has_value() && !appliedSplit.has_value()) {
            strip.root = *destinationGroup;
            return Result<void>::Ok();
        }
        candidate.anchors.bottomStrip.reset();
        return Result<void>::Ok();
    }
    if (appliedSplit.has_value() && destinationGroup == previousRoot) {
        strip.root = *appliedSplit;
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(const auto rootStillPrimary,
                    EditorWorkspaceSubtreeContainsNode(candidate.layout,
                                                       candidate.layout.primaryRoot, previousRoot));
    if (!rootStillPrimary) {
        const auto sibling = FindDirectSplitSibling(candidate.layout, previousRoot, sourceGroup);
        if (sibling.has_value()) {
            strip.root = *sibling;
        } else {
            candidate.anchors.bottomStrip.reset();
        }
    }
    return Result<void>::Ok();
}

struct PreparedPaneGroupInsertState {
    EditorWorkspaceAcceptedState candidate;
    EditorWorkspaceNodeId destinationPaneGroup;
    std::size_t destinationIndex = 0;
};

[[nodiscard]] auto PreparePaneGroupInsert(const EditorWorkspaceAcceptedState& accepted,
                                          const FrozenEditorPaneRegistry& paneRegistry,
                                          EditorWorkspaceNodeId sourceGroup,
                                          EditorWorkspaceNodeId destinationGroup,
                                          std::size_t destinationIndex)
    -> Result<PreparedPaneGroupInsertState> {
    if (sourceGroup == destinationGroup) {
        return SessionError<PreparedPaneGroupInsertState>(
            "Pane group insert requires a different destination group");
    }
    DUCT_TRY_ASSIGN(auto movingPanes, CollectGroupTabs(accepted.layout, sourceGroup));
    const SceneDockTarget target{SceneDockPaneLeafTarget{
        .paneGroup = destinationGroup,
        .placement = SceneDockPlacement::Tab,
    }};
    DUCT_TRY(EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                     {.movingPanes = movingPanes, .target = target}));
    EditorWorkspaceAcceptedState candidate = accepted;
    DUCT_TRY(MergeEditorWorkspacePaneGroups(candidate.layout, sourceGroup, destinationGroup,
                                            destinationIndex));
    DUCT_TRY(SyncBottomStripAfterGroupMove(candidate, sourceGroup, destinationGroup, std::nullopt));
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, paneRegistry));
    return Result<PreparedPaneGroupInsertState>::Ok({
        .candidate = std::move(candidate),
        .destinationPaneGroup = destinationGroup,
        .destinationIndex = destinationIndex,
    });
}

[[nodiscard]] auto PreparePaneGroupLeafSplit(const EditorWorkspaceAcceptedState& accepted,
                                             const FrozenEditorPaneRegistry& paneRegistry,
                                             const EditorWorkspaceGeometry& geometry,
                                             EditorWorkspaceNodeId sourceGroup,
                                             std::span<const EditorPaneStableKey> movingPanes,
                                             const SceneDockTarget& target)
    -> Result<PreparedPaneDockSplit> {
    const auto* paneTarget = std::get_if<SceneDockPaneLeafTarget>(&target);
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
    DUCT_TRY(SyncBottomStripAfterGroupMove(candidate, sourceGroup, paneTarget->paneGroup,
                                           appliedSplit.split));
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, paneRegistry, appliedSplit.split));
    DUCT_TRY_ASSIGN(auto candidateGeometry,
                    SolveWorkspaceCandidateGeometry(candidate, paneRegistry, geometry));
    DUCT_TRY_ASSIGN(auto incomingGroup,
                    FindIncomingPaneGroupId(candidate.layout, movingPanes.front()));
    DUCT_TRY_ASSIGN(candidateGeometry,
                    ReflowEqualPaneSplitCandidateGeometry(
                        candidate, paneRegistry, geometry, std::move(candidateGeometry),
                        incomingGroup, plan,
                        "Pane group split reflow cannot find the committed local split"));
    DUCT_TRY_ASSIGN(auto preview, ResolveWorkspaceDockPreviewGeometry(
                                      candidate.layout, candidateGeometry, incomingGroup));
    return Result<PreparedPaneDockSplit>::Ok({
        .candidate = std::move(candidate),
        .target = target,
        .preview = std::move(preview),
    });
}

[[nodiscard]] auto PreparePaneTabViewportSplit(const EditorWorkspaceAcceptedState& accepted,
                                               const FrozenEditorPaneRegistry& paneRegistry,
                                               const EditorWorkspaceGeometry& geometry,
                                               EditorWorkspaceNodeId sourceGroup,
                                               const EditorPaneStableKey& pane,
                                               SceneDockViewportTarget viewportTarget)
    -> Result<PreparedPaneDockSplit> {
    const SceneDockTarget target{viewportTarget};
    const std::array movingPanes{pane};
    DUCT_TRY(EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                     {.movingPanes = movingPanes, .target = target}));
    const auto applyTarget = ViewportSplitApplyTarget(viewportTarget);
    DUCT_TRY_ASSIGN(auto split, ResolveWorkspaceDockSplit({
                                    .layout = accepted.layout,
                                    .paneRegistry = paneRegistry,
                                    .anchors = accepted.anchors,
                                    .geometry = geometry,
                                    .movingPane = pane,
                                    .target = applyTarget,
                                }));
    const auto placement = DockTargetPlacementOf(target);
    DUCT_TRY_ASSIGN(auto splitPlacement, SplitPlacement(placement));
    const auto layoutTarget =
        ResolveSplitLayoutTarget(accepted.layout, sourceGroup, split.targetNode);
    EditorWorkspaceAcceptedState candidate = accepted;
    DUCT_TRY_ASSIGN(auto applied,
                    SplitEditorWorkspacePaneTab(candidate.layout, sourceGroup, pane, layoutTarget,
                                                split.axis, splitPlacement, split.firstChildRatio));
    if (placement != SceneDockPlacement::Bottom) {
        DUCT_TRY(PreserveMainWorkAreaForViewportSplit(candidate, applied.split));
    }
    return FinalizeViewportDockCandidate(std::move(candidate), paneRegistry, geometry, pane,
                                         applied.paneGroup, viewportTarget);
}

[[nodiscard]] auto PreparePaneGroupViewportSplit(const EditorWorkspaceAcceptedState& accepted,
                                                 const FrozenEditorPaneRegistry& paneRegistry,
                                                 const EditorWorkspaceGeometry& geometry,
                                                 EditorWorkspaceNodeId sourceGroup,
                                                 std::span<const EditorPaneStableKey> movingPanes,
                                                 SceneDockViewportTarget viewportTarget)
    -> Result<PreparedPaneDockSplit> {
    if (movingPanes.empty()) {
        return SessionError<PreparedPaneDockSplit>("Viewport split requires moving panes");
    }
    const SceneDockTarget target{viewportTarget};
    DUCT_TRY(EvaluateSceneDockPolicy(accepted.layout, accepted.anchors, paneRegistry,
                                     {.movingPanes = movingPanes, .target = target}));
    const auto applyTarget = ViewportSplitApplyTarget(viewportTarget);
    DUCT_TRY_ASSIGN(auto split, ResolveWorkspaceDockSplit({
                                    .layout = accepted.layout,
                                    .paneRegistry = paneRegistry,
                                    .anchors = accepted.anchors,
                                    .geometry = geometry,
                                    .movingPane = movingPanes.front(),
                                    .target = applyTarget,
                                }));
    const auto placement = DockTargetPlacementOf(target);
    DUCT_TRY_ASSIGN(auto splitPlacement, SplitPlacement(placement));
    const auto layoutTarget =
        ResolveSplitLayoutTarget(accepted.layout, sourceGroup, split.targetNode);
    EditorWorkspaceAcceptedState candidate = accepted;
    DUCT_TRY_ASSIGN(auto applied, SplitEditorWorkspacePaneGroup(
                                      candidate.layout, sourceGroup, layoutTarget, split.axis,
                                      splitPlacement, split.firstChildRatio));
    if (placement != SceneDockPlacement::Bottom) {
        DUCT_TRY(PreserveMainWorkAreaForViewportSplit(candidate, applied.split));
    }
    DUCT_TRY(SyncBottomStripAfterGroupMove(candidate, sourceGroup, layoutTarget, applied.split));
    return FinalizeViewportDockCandidate(std::move(candidate), paneRegistry, geometry,
                                         movingPanes.front(), applied.paneGroup, viewportTarget);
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
    if (candidate.anchors.bottomStrip.has_value()) {
        DUCT_TRY_ASSIGN(
            candidate.anchors.bottomStrip->root,
            RemapRequiredNode(remap, candidate.anchors.bottomStrip->root, "bottom strip anchor"));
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

[[nodiscard]] auto FinalizeWorkspaceCommand(
    EditorWorkspaceAcceptedState& candidate, const FrozenEditorPaneRegistry& paneRegistry,
    std::optional<EditorWorkspaceNodeId> preservedSubtreeRoot) -> Result<void> {
    std::array<EditorWorkspaceNodeId, 3> preservedSubtreeRoots{candidate.anchors.mainWorkAreaRoot};
    std::size_t preservedSubtreeRootCount = 1U;
    if (candidate.anchors.bottomStrip.has_value()) {
        preservedSubtreeRoots[preservedSubtreeRootCount++] = candidate.anchors.bottomStrip->root;
    }
    if (preservedSubtreeRoot.has_value()) {
        preservedSubtreeRoots[preservedSubtreeRootCount++] = *preservedSubtreeRoot;
    }
    DUCT_TRY_ASSIGN(auto remap, NormalizeEditorWorkspaceLayout(
                                    candidate.layout, std::span{preservedSubtreeRoots}.first(
                                                          preservedSubtreeRootCount)));
    DUCT_TRY(RemapAcceptedReferences(candidate, remap));
    DUCT_TRY(ReconcileBottomStripSpanPlacement(candidate));
    DUCT_TRY(ValidateEditorWorkspaceLayout(candidate.layout, paneRegistry));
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
    if (!candidate.anchors.bottomStrip.has_value()) {
        return SessionError<EditorWorkspaceAcceptedState>(
            "Bottom Strip collapse requires a visible Bottom Strip");
    }
    auto& strip = *candidate.anchors.bottomStrip;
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
        DUCT_TRY_ASSIGN(const auto parentId,
                        FindBottomStripAttachment(candidate.layout, strip.root));
        DUCT_TRY_ASSIGN(const auto parentRect, FindNodeGeometryRect(geometry, parentId));
        const auto* parentNode = FindNode(candidate.layout, parentId);
        const auto* split = parentNode == nullptr
                                ? nullptr
                                : std::get_if<EditorWorkspaceBinarySplit>(&parentNode->content);
        if (split == nullptr || split->second != strip.root) {
            return SessionError<EditorWorkspaceAcceptedState>(
                "Bottom Strip expand requires a bottom-aligned TopBottom parent");
        }
        DUCT_TRY_ASSIGN(auto siblingContract, FindNodeContract(geometry, split->first));
        const auto& siblingMinimum = sizeTier == EditorWorkspaceSizeTier::UsableMinimum
                                         ? siblingContract.usableMinimum
                                         : siblingContract.emergencyMinimum;
        const float available = parentRect.height - geometry.splitterThickness;
        const float tabHeight = geometry.paneTabHeight;
        const float maximumStrip = available - siblingMinimum.height;
        const float desired = strip.rememberedHeight * scale;
        const float allocated = std::clamp(desired, tabHeight, maximumStrip);
        if (!std::isfinite(available) || available <= 0.0F || allocated <= 0.0F ||
            allocated >= available) {
            return SessionError<EditorWorkspaceAcceptedState>(
                "Bottom Strip expand cannot keep the Viewport usable");
        }
        const float ratio = (available - allocated) / available;
        DUCT_TRY(SetEditorWorkspaceSplitRatio(candidate.layout, parentId, ratio));
        strip.collapsed = false;
    }

    if (activatePane.has_value()) {
        DUCT_TRY_ASSIGN(auto location, FindVisiblePaneLocation(candidate.layout, *activatePane));
        DUCT_TRY_ASSIGN(const auto inStrip, EditorWorkspaceSubtreeContainsNode(
                                                candidate.layout, strip.root, location.paneGroup));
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
        DUCT_TRY_ASSIGN(auto descriptor, paneRegistry.Find(pane));
        candidate.anchors.bottomStrip = SceneWorkspaceBottomStrip{
            .root = applied.paneGroup,
            .rememberedHeight = descriptor.get().sizeContract.ideal.height,
        };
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
    if (candidate.anchors.bottomStrip.has_value()) {
        DUCT_TRY_ASSIGN(auto paneBelongsToBottomStrip,
                        EditorWorkspaceSubtreeContainsNode(candidate.layout,
                                                           candidate.anchors.bottomStrip->root,
                                                           location.paneGroup));
        if (paneBelongsToBottomStrip) {
            DUCT_TRY_ASSIGN(
                auto bottomStripPaneCount,
                CountPanesInTree(candidate.layout, candidate.anchors.bottomStrip->root));
            if (bottomStripPaneCount == 1U) {
                closesBottomStrip = true;
                candidate.anchors.bottomStrip.reset();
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
                            candidate.anchors.bottomStrip = SceneWorkspaceBottomStrip{
                                .root = applied.paneGroup,
                                .rememberedHeight = descriptor.get().sizeContract.ideal.height,
                            };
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
        accepted_.anchors.bottomStrip.has_value()) {
        auto targetGroup =
            FindFirstPaneGroupInTree(accepted_.layout, accepted_.anchors.bottomStrip->root);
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
                                        !accepted_.anchors.bottomStrip.has_value();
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

auto EditorWorkspaceSession::ResizeSplit(const EditorResizeWorkspaceSplitIntent& intent,
                                         const EditorWorkspaceGeometry& geometry) -> Result<void> {
    if (intent.acceptedRevision != revision_ || intent.geometryGeneration == 0) {
        return SessionError<void>("Workspace split resize is based on stale geometry");
    }
    if (!std::holds_alternative<std::monostate>(gesture_) || paneRegistry_ == nullptr) {
        return SessionError<void>("Workspace split resize requires an idle initialized Session");
    }
    if (accepted_.anchors.bottomStrip.has_value() && accepted_.anchors.bottomStrip->collapsed) {
        DUCT_TRY_ASSIGN(const auto inStrip,
                        EditorWorkspaceSubtreeContainsNode(accepted_.layout,
                                                           accepted_.anchors.bottomStrip->root,
                                                           intent.splitNode));
        DUCT_TRY_ASSIGN(
            const auto attachment,
            FindBottomStripAttachment(accepted_.layout, accepted_.anchors.bottomStrip->root));
        if (inStrip || intent.splitNode == attachment) {
            return SessionError<void>(
                "Bottom Strip splitters are frozen while the strip is collapsed");
        }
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
                        .uiScale = geometry.uiScale,
                        .sizeTier = intent.sizeTier,
                        .paneTabHeight = geometry.paneTabHeight,
                    }));
    if (candidate.anchors.bottomStrip.has_value() && !candidate.anchors.bottomStrip->collapsed) {
        DUCT_TRY_ASSIGN(
            const auto attachment,
            FindBottomStripAttachment(candidate.layout, candidate.anchors.bottomStrip->root));
        if (intent.splitNode == attachment && resizedGeometry.scopes.bottomStrip.has_value()) {
            const float remembered =
                resizedGeometry.scopes.bottomStrip->height / resizedGeometry.uiScale.Value();
            if (std::isfinite(remembered) && remembered > 0.0F) {
                candidate.anchors.bottomStrip->rememberedHeight = remembered;
            }
        }
    }
    return AcceptCandidate(std::move(candidate));
}

auto EditorWorkspaceSession::ResolveDockGestureHit(const EditorWorkspaceLayout& layout,
                                                   const EditorWorkspaceGeometry& geometry,
                                                   EditorWorkspaceLogicalPoint pointer,
                                                   const FrozenEditorPaneRegistry& paneRegistry,
                                                   EditorPaneCategory movingCategory)
    -> std::optional<DockGestureHit> {
    if (PointInRect(geometry.scopes.viewport, pointer)) {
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

auto EditorWorkspaceSession::ResolvePaneTabViewportProposal(
    const EditorWorkspaceGeometry& geometry, const PaneTabGesture& gesture,
    EditorPaneCategory movingCategory, EditorWorkspaceLogicalPoint pointer) const
    -> Result<PaneTabProposal> {
    PaneTabProposal proposal{};
    const auto placements =
        ViewportDockPlacements(movingCategory, accepted_.anchors.bottomStrip.has_value());
    std::vector<SceneDockTarget> approved;
    std::vector<PreparedPaneDockSplit> preparedSplits;
    approved.reserve(placements.size());
    preparedSplits.reserve(placements.size());
    for (const auto placement : placements) {
        const SceneDockViewportTarget viewportTarget{.placement = placement};
        auto prepared = PreparePaneTabViewportSplit(accepted_, *paneRegistry_, geometry,
                                                    gesture.feedback.sourcePaneGroup,
                                                    gesture.feedback.pane, viewportTarget);
        if (prepared.IsErr()) {
            continue;
        }
        auto split = std::move(prepared).Unwrap();
        approved.push_back(split.target);
        preparedSplits.push_back(std::move(split));
    }
    auto resolvedSelection = ResolveDockTargetSelection(geometry, approved, pointer);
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

auto EditorWorkspaceSession::ResolvePaneTabLeafProposal(const EditorWorkspaceGeometry& geometry,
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

    std::vector<SceneDockTarget> approved;
    approved.reserve(kPaneLeafSplitPlacements.size() + 1U);
    if (hoveredGroup != gesture.feedback.sourcePaneGroup) {
        const SceneDockTarget tabTarget{SceneDockPaneLeafTarget{
            .paneGroup = hoveredGroup,
            .placement = SceneDockPlacement::Tab,
        }};
        const std::array movingPanes{gesture.feedback.pane};
        if (EvaluateSceneDockPolicy(accepted_.layout, accepted_.anchors, *paneRegistry_,
                                    {.movingPanes = movingPanes, .target = tabTarget})
                .IsOk()) {
            approved.push_back(tabTarget);
        }
    }

    std::vector<PreparedPaneDockSplit> preparedSplits;
    preparedSplits.reserve(kPaneLeafSplitPlacements.size());
    for (const auto placement : kPaneLeafSplitPlacements) {
        const SceneDockTarget target{SceneDockPaneLeafTarget{
            .paneGroup = hoveredGroup,
            .placement = placement,
        }};
        auto prepared =
            PreparePaneLeafSplit(accepted_, *paneRegistry_, geometry,
                                 gesture.feedback.sourcePaneGroup, gesture.feedback.pane, target);
        if (prepared.IsErr()) {
            continue;
        }
        auto split = std::move(prepared).Unwrap();
        approved.push_back(split.target);
        preparedSplits.push_back(std::move(split));
    }

    auto resolvedSelection = ResolveDockTargetSelection(geometry, approved, pointer);
    if (resolvedSelection.IsErr()) {
        return Result<PaneTabProposal>::Ok(std::move(proposal));
    }
    auto selection = std::move(resolvedSelection).Unwrap();
    proposal.dockTargets = std::move(selection.dockTargets);
    if (!selection.hitTarget.has_value()) {
        return Result<PaneTabProposal>::Ok(std::move(proposal));
    }
    const auto& hitTarget = *selection.hitTarget;

    if (const auto* paneTarget = std::get_if<SceneDockPaneLeafTarget>(&hitTarget.target);
        paneTarget != nullptr && paneTarget->placement == SceneDockPlacement::Tab) {
        const auto insertion = ResolveGeometryOnlyDockTargetTabInsertionIndex(
            hitTarget.hitRect, pointer, hovered->tabs.size());
        auto prepared =
            PreparePaneTabInsert(accepted_, *paneRegistry_, gesture.feedback.sourcePaneGroup,
                                 hoveredGroup, gesture.feedback.pane, insertion);
        if (prepared.IsErr()) {
            return Result<PaneTabProposal>::Ok(std::move(proposal));
        }
        auto insert = std::move(prepared).Unwrap();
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
            gesture.feedback.state != EditorWorkspaceGestureState::Dragging) {
            return Result<PaneTabProposal>::Ok(std::move(proposal));
        }
        auto prepared = PreparePaneTabInsert(
            accepted_, *paneRegistry_, gesture.feedback.sourcePaneGroup,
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
            return ResolvePaneTabViewportProposal(*geometry, gesture, *movingCategory,
                                                  intent.pointer);
        }
        return ResolvePaneTabLeafProposal(*geometry, gesture,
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
        if (accepted_.anchors.bottomStrip.has_value() && accepted_.anchors.bottomStrip->collapsed) {
            if (geometry == nullptr || paneRegistry_ == nullptr) {
                return SessionError<void>(
                    "Collapsed Bottom Strip Tab activation requires solved geometry");
            }
            DUCT_TRY_ASSIGN(const auto inStrip,
                            EditorWorkspaceSubtreeContainsNode(accepted_.layout,
                                                               accepted_.anchors.bottomStrip->root,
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

auto EditorWorkspaceSession::PrepareBottomStripSpan(EditorBottomStripSpan span,
                                                    const EditorWorkspaceGeometry& geometry) const
    -> Result<PreparedBottomStripSpan> {
    if (paneRegistry_ == nullptr || !accepted_.anchors.bottomStrip.has_value()) {
        return SessionError<PreparedBottomStripSpan>(
            "Bottom Strip span requires an initialized visible Bottom Strip");
    }

    EditorWorkspaceAcceptedState candidate = accepted_;
    auto& bottomStrip = *candidate.anchors.bottomStrip;
    bottomStrip.span = span;
    DUCT_TRY(FinalizeWorkspaceCommand(candidate, *paneRegistry_));
    DUCT_TRY_ASSIGN(auto candidateGeometry,
                    SolveWorkspaceCandidateGeometry(candidate, *paneRegistry_, geometry));
    if (!candidateGeometry.scopes.bottomStrip.has_value()) {
        return SessionError<PreparedBottomStripSpan>(
            "Bottom Strip span candidate requires solved container geometry");
    }
    const auto bottomStripRect = *candidateGeometry.scopes.bottomStrip;
    EditorWorkspaceDockPreviewGeometry preview{
        .affectedRect = bottomStripRect,
        .incomingRect = bottomStripRect,
    };
    return Result<PreparedBottomStripSpan>::Ok({
        .span = span,
        .candidate = std::move(candidate),
        .preview = std::move(preview),
    });
}

auto EditorWorkspaceSession::PressBottomStripSpanGrip(
    const EditorPressBottomStripSpanGripIntent& intent) -> Result<void> {
    if (intent.baseRevision != revision_) {
        return SessionError<void>("Bottom Strip span press is based on stale Workspace state");
    }
    if (!accepted_.anchors.bottomStrip.has_value() || !PointIsFinite(intent.pointer) ||
        !std::isfinite(intent.dragThreshold) || intent.dragThreshold <= 0.0F) {
        return SessionError<void>(
            "Bottom Strip span press requires a visible strip and finite input");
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
        return SessionError<void>("Bottom Strip span movement requires finite frame input");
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

    std::vector<PreparedBottomStripSpan> prepared;
    std::vector<EditorBottomStripSpan> approved;
    const auto currentSpan = accepted_.anchors.bottomStrip->span;
    approved.reserve(kEditorBottomStripSpans.size());
    prepared.reserve(kEditorBottomStripSpans.size() - 1U);
    for (const auto span : kEditorBottomStripSpans) {
        if (span == currentSpan) {
            approved.push_back(span);
            continue;
        }
        auto candidate = PrepareBottomStripSpan(span, geometry);
        if (candidate.IsErr()) {
            continue;
        }
        approved.push_back(span);
        prepared.push_back(std::move(candidate).Unwrap());
    }
    DUCT_TRY_ASSIGN(gesture->feedback.targets, ResolveBottomStripSpanTargets(geometry, approved));
    gesture->feedback.highlightedSpan.reset();
    gesture->feedback.preview.reset();
    gesture->preparedSpan.reset();
    for (const auto& target : gesture->feedback.targets) {
        if (!PointInRect(target.hitRect, intent.pointer)) {
            continue;
        }
        gesture->feedback.highlightedSpan = target.span;
        if (target.span == currentSpan) {
            break;
        }
        const auto candidate =
            std::ranges::find(prepared, target.span, &PreparedBottomStripSpan::span);
        if (candidate != prepared.end()) {
            gesture->feedback.preview = candidate->preview;
            gesture->preparedSpan = std::move(*candidate);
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
        !gesture->feedback.highlightedSpan.has_value() || !gesture->preparedSpan.has_value() ||
        gesture->preparedSpan->span != *gesture->feedback.highlightedSpan) {
        CancelWorkspaceGesture();
        return Result<void>::Ok();
    }
    return AcceptCandidate(std::move(gesture->preparedSpan->candidate));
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

auto EditorWorkspaceSession::ResolvePaneGroupViewportProposal(
    const EditorWorkspaceGeometry& geometry, const PaneGroupDragGesture& gesture,
    std::span<const EditorPaneStableKey> movingPanes, EditorPaneCategory movingCategory,
    EditorWorkspaceLogicalPoint pointer) const -> Result<PaneGroupProposal> {
    PaneGroupProposal proposal{};
    const auto placements =
        ViewportDockPlacements(movingCategory, accepted_.anchors.bottomStrip.has_value());
    std::vector<SceneDockTarget> approved;
    std::vector<PreparedPaneDockSplit> preparedSplits;
    approved.reserve(placements.size());
    preparedSplits.reserve(placements.size());
    for (const auto placement : placements) {
        const SceneDockViewportTarget viewportTarget{.placement = placement};
        auto prepared = PreparePaneGroupViewportSplit(accepted_, *paneRegistry_, geometry,
                                                      gesture.feedback.sourcePaneGroup, movingPanes,
                                                      viewportTarget);
        if (prepared.IsErr()) {
            continue;
        }
        auto split = std::move(prepared).Unwrap();
        approved.push_back(split.target);
        preparedSplits.push_back(std::move(split));
    }
    auto resolvedSelection = ResolveDockTargetSelection(geometry, approved, pointer);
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

auto EditorWorkspaceSession::ResolvePaneGroupLeafProposal(
    const EditorWorkspaceGeometry& geometry, const PaneGroupDragGesture& gesture,
    std::span<const EditorPaneStableKey> movingPanes, EditorWorkspaceNodeId hoveredGroup,
    EditorWorkspaceLogicalPoint pointer) const -> Result<PaneGroupProposal> {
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

    std::vector<SceneDockTarget> approved;
    approved.reserve(kPaneLeafSplitPlacements.size() + 1U);
    const SceneDockTarget tabTarget{SceneDockPaneLeafTarget{
        .paneGroup = hoveredGroup,
        .placement = SceneDockPlacement::Tab,
    }};
    if (EvaluateSceneDockPolicy(accepted_.layout, accepted_.anchors, *paneRegistry_,
                                {.movingPanes = movingPanes, .target = tabTarget})
            .IsOk()) {
        approved.push_back(tabTarget);
    }

    std::vector<PreparedPaneDockSplit> preparedSplits;
    preparedSplits.reserve(kPaneLeafSplitPlacements.size());
    for (const auto placement : kPaneLeafSplitPlacements) {
        const SceneDockTarget target{SceneDockPaneLeafTarget{
            .paneGroup = hoveredGroup,
            .placement = placement,
        }};
        auto prepared =
            PreparePaneGroupLeafSplit(accepted_, *paneRegistry_, geometry,
                                      gesture.feedback.sourcePaneGroup, movingPanes, target);
        if (prepared.IsErr()) {
            continue;
        }
        auto split = std::move(prepared).Unwrap();
        approved.push_back(split.target);
        preparedSplits.push_back(std::move(split));
    }

    auto resolvedSelection = ResolveDockTargetSelection(geometry, approved, pointer);
    if (resolvedSelection.IsErr()) {
        return Result<PaneGroupProposal>::Ok(std::move(proposal));
    }
    auto selection = std::move(resolvedSelection).Unwrap();
    proposal.dockTargets = std::move(selection.dockTargets);
    if (!selection.hitTarget.has_value()) {
        return Result<PaneGroupProposal>::Ok(std::move(proposal));
    }
    const auto& hitTarget = *selection.hitTarget;

    if (const auto* paneTarget = std::get_if<SceneDockPaneLeafTarget>(&hitTarget.target);
        paneTarget != nullptr && paneTarget->placement == SceneDockPlacement::Tab) {
        const auto insertion = ResolveGeometryOnlyDockTargetTabInsertionIndex(
            hitTarget.hitRect, pointer, hovered->tabs.size());
        auto prepared = PreparePaneGroupInsert(
            accepted_, *paneRegistry_, gesture.feedback.sourcePaneGroup, hoveredGroup, insertion);
        if (prepared.IsErr()) {
            return Result<PaneGroupProposal>::Ok(std::move(proposal));
        }
        auto insert = std::move(prepared).Unwrap();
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
            *intent.destinationPaneGroup == gesture.feedback.sourcePaneGroup) {
            return Result<PaneGroupProposal>::Ok(std::move(proposal));
        }
        auto prepared =
            PreparePaneGroupInsert(accepted_, *paneRegistry_, gesture.feedback.sourcePaneGroup,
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
        return ResolvePaneGroupViewportProposal(*geometry, gesture, movingPanes, *movingCategory,
                                                intent.pointer);
    }
    return ResolvePaneGroupLeafProposal(*geometry, gesture, movingPanes,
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
    if (accepted_.anchors.bottomStrip.has_value() &&
        accepted_.anchors.bottomStrip->collapsed == intent.collapsed) {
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
