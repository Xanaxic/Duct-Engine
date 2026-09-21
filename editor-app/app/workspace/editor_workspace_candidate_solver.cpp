#include "editor_workspace_candidate_solver.h"

#include "editor_workspace_layout_ops.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace duct::editor::workspace {

namespace {

[[nodiscard]] auto FindNodeRect(const Geometry& geometry, NodeId nodeId) -> Result<LogicalRect> {
    const auto found = std::ranges::find(geometry.tree.nodes, nodeId, &NodeGeometry::nodeId);
    if (found == geometry.tree.nodes.end()) {
        return Result<LogicalRect>::Err(
            ErrorCode::InvalidState, "Dock candidate geometry is missing a required node rectangle",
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
            ErrorCode::InvalidState, "Dock candidate geometry is missing a required size contract",
            ErrorSubsystem::Editor);
    }
    return Result<SizeContract>::Ok(found->contract);
}

[[nodiscard]] auto FindPaneGroup(const Layout& layout, const PaneStableKey& pane)
    -> Result<NodeId> {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<PaneGroup>(&node.content);
        if (group != nullptr && std::ranges::find(group->tabs, pane) != group->tabs.end()) {
            return Result<NodeId>::Ok(node.id);
        }
    }
    return Result<NodeId>::Err(ErrorCode::InvalidState,
                               "Dock candidate lost the moving Pane after normalization",
                               ErrorSubsystem::Editor);
}

struct SideColumn {
    SceneDockEdge edge = SceneDockEdge::Left;
    NodeId root{};
    std::optional<NodeId> localSplit{};
};

[[nodiscard]] auto CollectLocalSideColumns(const AcceptedState& state)
    -> Result<std::vector<SideColumn>> {
    std::vector<SideColumn> columns;
    auto viewportBranch = state.anchors.viewportLeaf;
    while (viewportBranch != state.anchors.mainWorkAreaRoot) {
        const auto parentId = FindParentSplit(state.layout, viewportBranch);
        if (!parentId.has_value()) {
            return Result<std::vector<SideColumn>>::Err(
                ErrorCode::InvalidState, "Dock candidate lost the Viewport ancestor chain",
                ErrorSubsystem::Editor);
        }
        const auto* parentNode = FindNode(state.layout, *parentId);
        const auto* split =
            parentNode == nullptr ? nullptr : std::get_if<BinarySplit>(&parentNode->content);
        if (split == nullptr) {
            return Result<std::vector<SideColumn>>::Err(
                ErrorCode::InvalidState, "Dock candidate Viewport ancestor is not a split",
                ErrorSubsystem::Editor);
        }
        const bool viewportIsFirst = split->first == viewportBranch;
        if (!viewportIsFirst && split->second != viewportBranch) {
            return Result<std::vector<SideColumn>>::Err(
                ErrorCode::InvalidState, "Dock candidate split lost its Viewport branch",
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

[[nodiscard]] auto FindSideColumn(const AcceptedState& candidate, NodeId paneGroup)
    -> Result<std::optional<SideColumn>> {
    const std::array outerSides{
        std::pair{SceneDockEdge::Left, candidate.anchors.leftSideRoot},
        std::pair{SceneDockEdge::Right, candidate.anchors.rightSideRoot},
    };
    for (const auto& [edge, root] : outerSides) {
        if (!root.has_value()) {
            continue;
        }
        DUCT_TRY_ASSIGN(const bool contains,
                        SubtreeContainsNode(candidate.layout, *root, paneGroup));
        if (contains) {
            return Result<std::optional<SideColumn>>::Ok(SideColumn{.edge = edge, .root = *root});
        }
    }

    DUCT_TRY_ASSIGN(const auto localColumns, CollectLocalSideColumns(candidate));
    for (const auto& column : localColumns) {
        DUCT_TRY_ASSIGN(const bool contains,
                        SubtreeContainsNode(candidate.layout, column.root, paneGroup));
        if (contains) {
            return Result<std::optional<SideColumn>>::Ok(column);
        }
    }
    return Result<std::optional<SideColumn>>::Ok(std::nullopt);
}

[[nodiscard]] auto TrySolveGeometry(AcceptedState& candidate,
                                    const FrozenPaneRegistry& paneRegistry,
                                    const Geometry& currentGeometry, NodeId incomingGroup)
    -> Result<std::optional<Geometry>> {
    std::optional<FloatingWindowId> growWindow;
    for (const auto& root : candidate.layout.floatingRoots) {
        DUCT_TRY_ASSIGN(const bool contains,
                        SubtreeContainsNode(candidate.layout, root.root, incomingGroup));
        if (contains) {
            growWindow = root.windowId;
            break;
        }
    }
    for (const auto tier : {SizeTier::UsableMinimum, SizeTier::EmergencyMinimum}) {
        DUCT_TRY_ASSIGN(auto outcome,
                        SolveCandidateGeometry({
                            .layout = candidate.layout,
                            .paneRegistry = paneRegistry,
                            .anchors = candidate.anchors,
                            .toolStation = candidate.toolStation,
                            .workspaceRect = currentGeometry.scopes.workspace,
                            .viewportSizeContract = currentGeometry.viewportSizeContract,
                            .splitterThickness = currentGeometry.splitterThickness,
                            .uiScale = currentGeometry.uiScale,
                            .sizeTier = tier,
                            .paneTabHeight = currentGeometry.paneTabHeight,
                            .floatingHosts = currentGeometry.floatingHosts,
                            .growFloatingWindow = growWindow,
                        }));
        if (auto* geometry = std::get_if<Geometry>(&outcome)) {
            for (auto& root : candidate.layout.floatingRoots) {
                const auto host = std::ranges::find(geometry->floatingHosts, root.windowId,
                                                    &FloatingHostGeometry::window);
                root.logicalRect = host->contentRect;
            }
            return Result<std::optional<Geometry>>::Ok(std::move(*geometry));
        }
    }
    return Result<std::optional<Geometry>>::Ok(std::nullopt);
}

} // namespace

auto SolveDockCandidate(AcceptedState candidate, const FrozenPaneRegistry& paneRegistry,
                        const Geometry& currentGeometry, const PaneStableKey& anchorPane,
                        bool alignSideColumn) -> Result<DockCandidateOutcome> {
    DUCT_TRY_ASSIGN(const auto incomingGroup, FindPaneGroup(candidate.layout, anchorPane));
    DUCT_TRY_ASSIGN(auto geometry,
                    TrySolveGeometry(candidate, paneRegistry, currentGeometry, incomingGroup));
    if (!geometry.has_value()) {
        return Result<DockCandidateOutcome>::Ok(CandidateUnavailable{});
    }

    DUCT_TRY_ASSIGN(const auto sideColumn, FindSideColumn(candidate, incomingGroup));
    if (sideColumn.has_value()) {
        DUCT_TRY_ASSIGN(const auto columnContract, FindNodeContract(*geometry, sideColumn->root));
        DUCT_TRY_ASSIGN(const float preferredWidth,
                        ResolveSidePreferredWidth(candidate.anchors, *geometry, sideColumn->edge,
                                                  columnContract));
        const float scale = geometry->uiScale.Value();
        const float columnMinimum =
            AxisMinimum(columnContract, SplitAxis::LeftRight, geometry->sizeTier);
        float& rememberedWidth = sideColumn->edge == SceneDockEdge::Left
                                     ? candidate.anchors.leftSideRememberedWidth
                                     : candidate.anchors.rightSideRememberedWidth;
        rememberedWidth = std::max(rememberedWidth, columnMinimum / scale);

        DUCT_TRY_ASSIGN(geometry,
                        TrySolveGeometry(candidate, paneRegistry, currentGeometry, incomingGroup));
        if (!geometry.has_value()) {
            return Result<DockCandidateOutcome>::Ok(CandidateUnavailable{});
        }

        if (alignSideColumn) {
            if (sideColumn->localSplit.has_value()) {
                const auto* splitNode = FindNode(candidate.layout, *sideColumn->localSplit);
                const auto* split =
                    splitNode == nullptr ? nullptr : std::get_if<BinarySplit>(&splitNode->content);
                if (split == nullptr || split->axis != SplitAxis::LeftRight) {
                    return Result<DockCandidateOutcome>::Err(
                        ErrorCode::InvalidState, "Local Side candidate requires a horizontal split",
                        ErrorSubsystem::Editor);
                }
                const bool columnIsFirst = split->first == sideColumn->root;
                if (!columnIsFirst && split->second != sideColumn->root) {
                    return Result<DockCandidateOutcome>::Err(
                        ErrorCode::InvalidState, "Local Side candidate lost its Side column",
                        ErrorSubsystem::Editor);
                }
                const auto sibling = columnIsFirst ? split->second : split->first;
                DUCT_TRY_ASSIGN(const auto splitRect,
                                FindNodeRect(*geometry, *sideColumn->localSplit));
                DUCT_TRY_ASSIGN(const auto siblingContract, FindNodeContract(*geometry, sibling));
                const float available = splitRect.width - geometry->splitterThickness;
                const float siblingMinimum =
                    AxisMinimum(siblingContract, SplitAxis::LeftRight, geometry->sizeTier);
                const float maximumWidth = available - siblingMinimum;
                if (!std::isfinite(maximumWidth) || maximumWidth < columnMinimum) {
                    return Result<DockCandidateOutcome>::Ok(CandidateUnavailable{});
                }
                const float resolvedWidth = std::min(preferredWidth, maximumWidth);
                const float firstLength = columnIsFirst ? resolvedWidth : available - resolvedWidth;
                DUCT_TRY(SetSplitRatio(candidate.layout, *sideColumn->localSplit,
                                       firstLength / available));
            } else {
                DUCT_TRY_ASSIGN(const auto columnRect, FindNodeRect(*geometry, sideColumn->root));
                if (!std::isfinite(columnRect.width) || columnRect.width < columnMinimum) {
                    return Result<DockCandidateOutcome>::Ok(CandidateUnavailable{});
                }
            }

            DUCT_TRY_ASSIGN(geometry, TrySolveGeometry(candidate, paneRegistry, currentGeometry,
                                                       incomingGroup));
            if (!geometry.has_value()) {
                return Result<DockCandidateOutcome>::Ok(CandidateUnavailable{});
            }
        }
    }

    return Result<DockCandidateOutcome>::Ok(DockCandidate{
        .accepted = std::move(candidate),
        .geometry = std::move(*geometry),
        .incomingGroup = incomingGroup,
    });
}

} // namespace duct::editor::workspace
