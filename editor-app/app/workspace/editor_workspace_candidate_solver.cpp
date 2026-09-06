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

namespace duct::editor {

namespace {

template <typename Value> [[nodiscard]] auto CandidateError(std::string message) -> Result<Value> {
    return Result<Value>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto FindNode(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId nodeId)
    -> const EditorWorkspaceNode* {
    const auto found = std::ranges::find(layout.nodes.Nodes(), nodeId, &EditorWorkspaceNode::id);
    return found == layout.nodes.Nodes().end() ? nullptr : &*found;
}

[[nodiscard]] auto FindParentSplit(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId child)
    -> std::optional<EditorWorkspaceNodeId> {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node.content);
        if (split != nullptr && (split->first == child || split->second == child)) {
            return node.id;
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto FindNodeRect(const EditorWorkspaceGeometry& geometry,
                                EditorWorkspaceNodeId nodeId)
    -> Result<EditorWorkspaceLogicalRect> {
    const auto found =
        std::ranges::find(geometry.tree.nodes, nodeId, &EditorWorkspaceNodeGeometry::nodeId);
    if (found == geometry.tree.nodes.end()) {
        return CandidateError<EditorWorkspaceLogicalRect>(
            "Dock candidate geometry is missing a required node rectangle");
    }
    return Result<EditorWorkspaceLogicalRect>::Ok(found->rect);
}

[[nodiscard]] auto FindNodeContract(const EditorWorkspaceGeometry& geometry,
                                    EditorWorkspaceNodeId nodeId)
    -> Result<EditorWorkspaceSizeContract> {
    const auto found = std::ranges::find(geometry.nodeSizeContracts, nodeId,
                                         &EditorWorkspaceNodeSizeContract::nodeId);
    if (found == geometry.nodeSizeContracts.end()) {
        return CandidateError<EditorWorkspaceSizeContract>(
            "Dock candidate geometry is missing a required size contract");
    }
    return Result<EditorWorkspaceSizeContract>::Ok(found->contract);
}

[[nodiscard]] auto FindPaneGroup(const EditorWorkspaceLayout& layout,
                                 const EditorPaneStableKey& pane) -> Result<EditorWorkspaceNodeId> {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node.content);
        if (group != nullptr && std::ranges::find(group->tabs, pane) != group->tabs.end()) {
            return Result<EditorWorkspaceNodeId>::Ok(node.id);
        }
    }
    return CandidateError<EditorWorkspaceNodeId>(
        "Dock candidate lost the moving Pane after normalization");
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

struct SideColumn {
    SceneDockEdge edge = SceneDockEdge::Left;
    EditorWorkspaceNodeId root{};
    std::optional<EditorWorkspaceNodeId> localSplit{};
};

[[nodiscard]] auto CollectLocalSideColumns(const EditorWorkspaceAcceptedState& state)
    -> Result<std::vector<SideColumn>> {
    std::vector<SideColumn> columns;
    auto viewportBranch = state.anchors.viewportLeaf;
    while (viewportBranch != state.anchors.mainWorkAreaRoot) {
        const auto parentId = FindParentSplit(state.layout, viewportBranch);
        if (!parentId.has_value()) {
            return CandidateError<std::vector<SideColumn>>(
                "Dock candidate lost the Viewport ancestor chain");
        }
        const auto* parentNode = FindNode(state.layout, *parentId);
        const auto* split = parentNode == nullptr
                                ? nullptr
                                : std::get_if<EditorWorkspaceBinarySplit>(&parentNode->content);
        if (split == nullptr) {
            return CandidateError<std::vector<SideColumn>>(
                "Dock candidate Viewport ancestor is not a split");
        }
        const bool viewportIsFirst = split->first == viewportBranch;
        if (!viewportIsFirst && split->second != viewportBranch) {
            return CandidateError<std::vector<SideColumn>>(
                "Dock candidate split lost its Viewport branch");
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
    return Result<std::vector<SideColumn>>::Ok(std::move(columns));
}

[[nodiscard]] auto FindSideColumn(const EditorWorkspaceAcceptedState& candidate,
                                  EditorWorkspaceNodeId paneGroup)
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
                        EditorWorkspaceSubtreeContainsNode(candidate.layout, *root, paneGroup));
        if (contains) {
            return Result<std::optional<SideColumn>>::Ok(SideColumn{.edge = edge, .root = *root});
        }
    }

    DUCT_TRY_ASSIGN(const auto localColumns, CollectLocalSideColumns(candidate));
    for (const auto& column : localColumns) {
        DUCT_TRY_ASSIGN(const bool contains, EditorWorkspaceSubtreeContainsNode(
                                                 candidate.layout, column.root, paneGroup));
        if (contains) {
            return Result<std::optional<SideColumn>>::Ok(column);
        }
    }
    return Result<std::optional<SideColumn>>::Ok(std::nullopt);
}

[[nodiscard]] auto TrySolveGeometry(const EditorWorkspaceAcceptedState& candidate,
                                    const FrozenEditorPaneRegistry& paneRegistry,
                                    const EditorWorkspaceGeometry& currentGeometry)
    -> Result<std::optional<EditorWorkspaceGeometry>> {
    DUCT_TRY_ASSIGN(auto outcome, SolveWorkspaceCandidateGeometry({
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
                                  }));
    if (std::holds_alternative<EditorWorkspaceCandidateUnavailable>(outcome)) {
        return Result<std::optional<EditorWorkspaceGeometry>>::Ok(std::nullopt);
    }
    return Result<std::optional<EditorWorkspaceGeometry>>::Ok(
        std::move(std::get<EditorWorkspaceGeometry>(outcome)));
}

[[nodiscard]] auto FitAlignedAncestors(EditorWorkspaceAcceptedState& candidate,
                                       const EditorWorkspaceGeometry& solvedGeometry,
                                       EditorWorkspaceNodeId localSplit,
                                       EditorWorkspaceSplitAxis axis, float requiredAxisLength)
    -> Result<void> {
    if (!std::isfinite(requiredAxisLength) || requiredAxisLength <= 0.0F) {
        return CandidateError<void>("Dock candidate reflow requires a finite positive axis length");
    }
    float branchRequirement = requiredAxisLength;
    auto current = localSplit;
    while (const auto parentId = FindParentSplit(candidate.layout, current)) {
        const auto* parentNode = FindNode(candidate.layout, *parentId);
        const auto* parent = parentNode == nullptr
                                 ? nullptr
                                 : std::get_if<EditorWorkspaceBinarySplit>(&parentNode->content);
        if (parent == nullptr) {
            return CandidateError<void>("Dock candidate reflow found an invalid ancestor");
        }
        if (parent->axis != axis) {
            current = *parentId;
            continue;
        }

        DUCT_TRY_ASSIGN(const auto parentRect, FindNodeRect(solvedGeometry, *parentId));
        DUCT_TRY_ASSIGN(const auto branchRect, FindNodeRect(solvedGeometry, current));
        const bool branchIsFirst = parent->first == current;
        const auto sibling = branchIsFirst ? parent->second : parent->first;
        DUCT_TRY_ASSIGN(const auto siblingContract, FindNodeContract(solvedGeometry, sibling));
        const float currentAvailable =
            AxisLength(parentRect, axis) - solvedGeometry.splitterThickness;
        const float currentBranchLength = AxisLength(branchRect, axis);
        const float siblingMinimum = AxisMinimum(siblingContract, axis, solvedGeometry.sizeTier);
        const float desiredBranchLength = std::max(currentBranchLength, branchRequirement);
        const float available = std::max(currentAvailable, desiredBranchLength + siblingMinimum);
        if (!std::isfinite(available) || available <= 0.0F) {
            return CandidateError<void>("Dock candidate reflow produced invalid geometry");
        }
        const float firstLength =
            branchIsFirst ? desiredBranchLength : available - desiredBranchLength;
        const float ratio = firstLength / available;
        if (!std::isfinite(ratio) || ratio <= 0.0F || ratio >= 1.0F) {
            return CandidateError<void>("Dock candidate reflow produced an invalid ratio");
        }
        DUCT_TRY(SetEditorWorkspaceSplitRatio(candidate.layout, *parentId, ratio));
        branchRequirement = available + solvedGeometry.splitterThickness;
        current = *parentId;
    }
    return Result<void>::Ok();
}

} // namespace

auto SolveWorkspaceDockCandidate(EditorWorkspaceAcceptedState candidate,
                                 const FrozenEditorPaneRegistry& paneRegistry,
                                 const EditorWorkspaceGeometry& currentGeometry,
                                 const EditorPaneStableKey& anchorPane, bool alignSideColumn,
                                 const EditorWorkspaceEqualPaneSplit* equalSplit)
    -> Result<EditorWorkspaceDockCandidateOutcome> {
    DUCT_TRY_ASSIGN(auto geometry, TrySolveGeometry(candidate, paneRegistry, currentGeometry));
    if (!geometry.has_value()) {
        return Result<EditorWorkspaceDockCandidateOutcome>::Ok(
            EditorWorkspaceCandidateUnavailable{});
    }

    DUCT_TRY_ASSIGN(const auto incomingGroup, FindPaneGroup(candidate.layout, anchorPane));
    DUCT_TRY_ASSIGN(const auto sideColumn, FindSideColumn(candidate, incomingGroup));
    if (sideColumn.has_value()) {
        DUCT_TRY_ASSIGN(const auto columnContract, FindNodeContract(*geometry, sideColumn->root));
        DUCT_TRY_ASSIGN(const float preferredWidth,
                        ResolveWorkspaceSidePreferredWidth(candidate.anchors, *geometry,
                                                           sideColumn->edge, columnContract));
        const float scale = geometry->uiScale.Value();
        const float columnMinimum =
            AxisMinimum(columnContract, EditorWorkspaceSplitAxis::LeftRight, geometry->sizeTier);
        float& rememberedWidth = sideColumn->edge == SceneDockEdge::Left
                                     ? candidate.anchors.leftSideRememberedWidth
                                     : candidate.anchors.rightSideRememberedWidth;
        rememberedWidth = std::max(rememberedWidth, columnMinimum / scale);

        DUCT_TRY_ASSIGN(geometry, TrySolveGeometry(candidate, paneRegistry, currentGeometry));
        if (!geometry.has_value()) {
            return Result<EditorWorkspaceDockCandidateOutcome>::Ok(
                EditorWorkspaceCandidateUnavailable{});
        }

        if (alignSideColumn) {
            if (sideColumn->localSplit.has_value()) {
                const auto* splitNode = FindNode(candidate.layout, *sideColumn->localSplit);
                const auto* split =
                    splitNode == nullptr
                        ? nullptr
                        : std::get_if<EditorWorkspaceBinarySplit>(&splitNode->content);
                if (split == nullptr || split->axis != EditorWorkspaceSplitAxis::LeftRight) {
                    return CandidateError<EditorWorkspaceDockCandidateOutcome>(
                        "Local Side candidate requires a horizontal split");
                }
                const bool columnIsFirst = split->first == sideColumn->root;
                if (!columnIsFirst && split->second != sideColumn->root) {
                    return CandidateError<EditorWorkspaceDockCandidateOutcome>(
                        "Local Side candidate lost its Side column");
                }
                const auto sibling = columnIsFirst ? split->second : split->first;
                DUCT_TRY_ASSIGN(const auto splitRect,
                                FindNodeRect(*geometry, *sideColumn->localSplit));
                DUCT_TRY_ASSIGN(const auto siblingContract, FindNodeContract(*geometry, sibling));
                const float available = splitRect.width - geometry->splitterThickness;
                const float siblingMinimum = AxisMinimum(
                    siblingContract, EditorWorkspaceSplitAxis::LeftRight, geometry->sizeTier);
                const float maximumWidth = available - siblingMinimum;
                if (!std::isfinite(maximumWidth) || maximumWidth < columnMinimum) {
                    return Result<EditorWorkspaceDockCandidateOutcome>::Ok(
                        EditorWorkspaceCandidateUnavailable{});
                }
                const float resolvedWidth = std::min(preferredWidth, maximumWidth);
                const float firstLength = columnIsFirst ? resolvedWidth : available - resolvedWidth;
                DUCT_TRY(SetEditorWorkspaceSplitRatio(candidate.layout, *sideColumn->localSplit,
                                                      firstLength / available));
            } else {
                DUCT_TRY_ASSIGN(const auto columnRect, FindNodeRect(*geometry, sideColumn->root));
                if (!std::isfinite(columnRect.width) || columnRect.width < columnMinimum) {
                    return Result<EditorWorkspaceDockCandidateOutcome>::Ok(
                        EditorWorkspaceCandidateUnavailable{});
                }
            }

            DUCT_TRY_ASSIGN(geometry, TrySolveGeometry(candidate, paneRegistry, currentGeometry));
            if (!geometry.has_value()) {
                return Result<EditorWorkspaceDockCandidateOutcome>::Ok(
                    EditorWorkspaceCandidateUnavailable{});
            }
        }
    }

    if (equalSplit != nullptr && equalSplit->requiresAlignedAncestorReflow) {
        const auto localSplit = FindParentSplit(candidate.layout, incomingGroup);
        if (!localSplit.has_value()) {
            return CandidateError<EditorWorkspaceDockCandidateOutcome>(
                "Equal Pane candidate lost its committed split node");
        }
        DUCT_TRY(FitAlignedAncestors(candidate, *geometry, *localSplit, equalSplit->axis,
                                     equalSplit->requiredAxisLength));
        DUCT_TRY_ASSIGN(geometry, TrySolveGeometry(candidate, paneRegistry, currentGeometry));
        if (!geometry.has_value()) {
            return Result<EditorWorkspaceDockCandidateOutcome>::Ok(
                EditorWorkspaceCandidateUnavailable{});
        }
        DUCT_TRY_ASSIGN(const auto splitRect, FindNodeRect(*geometry, *localSplit));
        if (AxisLength(splitRect, equalSplit->axis) + 0.01F < equalSplit->requiredAxisLength) {
            return Result<EditorWorkspaceDockCandidateOutcome>::Ok(
                EditorWorkspaceCandidateUnavailable{});
        }
    }

    return Result<EditorWorkspaceDockCandidateOutcome>::Ok(EditorWorkspaceDockCandidate{
        .accepted = std::move(candidate),
        .geometry = std::move(*geometry),
        .incomingGroup = incomingGroup,
    });
}

} // namespace duct::editor
