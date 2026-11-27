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

using session_detail::ApplyBottomStripCollapsed;
using session_detail::CollectGroupTabs;
using session_detail::FinalizeCommand;
using session_detail::HasCapability;
using session_detail::PointInRect;
using session_detail::SolveCandidateGeometry;

namespace {

constexpr float kBottomStripSpanHoldDurationSeconds = 0.25F;
constexpr float kFloatingWindowPointerOffsetX = 80.0F;
constexpr float kFloatingWindowPointerOffsetY = 16.0F;
constexpr float kFloatingWindowPointerWidthRatio = 0.2F;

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

template <typename Gesture>
[[nodiscard]] auto UpdatePaneDragPointer(LogicalPoint pointer, Gesture& gesture) noexcept -> bool {
    gesture.feedback.pointer = pointer;
    if (gesture.feedback.state == GestureState::Pressed) {
        if (!CrossesDragThreshold(gesture.pressPointer, pointer, gesture.dragThreshold)) {
            return false;
        }
        gesture.feedback.state = GestureState::Dragging;
    }
    return true;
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

} // namespace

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
    if (!UpdatePaneDragPointer(intent.pointer, gesture)) {
        return Result<void>::Ok();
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
    if (!UpdatePaneDragPointer(intent.pointer, gesture)) {
        return Result<void>::Ok();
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

} // namespace duct::editor::workspace
