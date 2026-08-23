#include "editor_workspace_geometry.h"

#include "editor_pane_registry.h"
#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace duct::editor {

namespace {

constexpr float kWorkspaceScopeCorridorThickness = 12.0F;
constexpr float kMainWorkAreaScopeCorridorThickness = 16.0F;
constexpr float kDockTargetVisibleExtent = 32.0F;
constexpr float kDockTargetHitExtent = 40.0F;
constexpr float kDockTargetMinimumHitGap = 4.0F;
constexpr float kDockTargetSlotCenterDistance = kDockTargetHitExtent + kDockTargetMinimumHitGap;

template <typename Value> [[nodiscard]] auto InvalidGeometry(std::string message) -> Result<Value> {
    return Result<Value>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

struct TreeSizeConstraints {
    std::span<const std::optional<EditorWorkspaceSizeContract>> nodeContracts;
    EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
};

[[nodiscard]] auto RectIsFinite(const EditorWorkspaceLogicalRect& rect) noexcept -> bool {
    return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) &&
           std::isfinite(rect.height);
}

[[nodiscard]] auto RectHasPositiveSize(const EditorWorkspaceLogicalRect& rect) noexcept -> bool {
    return RectIsFinite(rect) && rect.width > 0.0F && rect.height > 0.0F;
}

[[nodiscard]] constexpr auto RectRight(const EditorWorkspaceLogicalRect& rect) noexcept -> float {
    return rect.x + rect.width;
}

[[nodiscard]] constexpr auto RectBottom(const EditorWorkspaceLogicalRect& rect) noexcept -> float {
    return rect.y + rect.height;
}

[[nodiscard]] constexpr auto RectContains(const EditorWorkspaceLogicalRect& outer,
                                          const EditorWorkspaceLogicalRect& inner) noexcept
    -> bool {
    return inner.x >= outer.x && inner.y >= outer.y && RectRight(inner) <= RectRight(outer) &&
           RectBottom(inner) <= RectBottom(outer);
}

[[nodiscard]] constexpr auto ExpandRect(const EditorWorkspaceLogicalRect& rect,
                                        float amount) noexcept -> EditorWorkspaceLogicalRect {
    return {
        .x = rect.x - amount,
        .y = rect.y - amount,
        .width = rect.width + 2.0F * amount,
        .height = rect.height + 2.0F * amount,
    };
}

[[nodiscard]] constexpr auto RectsOverlap(const EditorWorkspaceLogicalRect& first,
                                          const EditorWorkspaceLogicalRect& second) noexcept
    -> bool {
    return first.x < RectRight(second) && RectRight(first) > second.x &&
           first.y < RectBottom(second) && RectBottom(first) > second.y;
}

enum class DockTargetScopeKind : std::uint8_t {
    PaneLeaf,
    Viewport,
    MainWorkArea,
    Workspace,
};

struct DockTargetScopeGeometry {
    DockTargetScopeKind kind = DockTargetScopeKind::PaneLeaf;
    EditorWorkspaceNodeId paneGroup;
    EditorWorkspaceLogicalRect rect;
    std::optional<EditorWorkspaceEdgeCorridors> corridors;
};

struct DockSplitTarget {
    EditorWorkspaceNodeId nodeId;
    DockTargetScopeKind scope = DockTargetScopeKind::PaneLeaf;
    SceneDockPlacement placement = SceneDockPlacement::Left;
};

[[nodiscard]] auto DockTargetPlacement(const SceneDockTarget& target) -> SceneDockPlacement {
    return std::visit([](const auto& value) { return value.placement; }, target);
}

[[nodiscard]] auto ResolveDockTargetScope(const EditorWorkspaceGeometry& geometry,
                                          const SceneDockTarget& target)
    -> Result<DockTargetScopeGeometry> {
    if (const auto* paneTarget = std::get_if<SceneDockPaneLeafTarget>(&target)) {
        const auto node = std::ranges::find(geometry.tree.nodes, paneTarget->paneGroup,
                                            &EditorWorkspaceNodeGeometry::nodeId);
        if (node == geometry.tree.nodes.end()) {
            return InvalidGeometry<DockTargetScopeGeometry>(
                "Dock target pane group is absent from workspace geometry");
        }
        return Result<DockTargetScopeGeometry>::Ok({
            .kind = DockTargetScopeKind::PaneLeaf,
            .paneGroup = paneTarget->paneGroup,
            .rect = node->rect,
        });
    }
    if (std::holds_alternative<SceneDockViewportTarget>(target)) {
        return Result<DockTargetScopeGeometry>::Ok({
            .kind = DockTargetScopeKind::Viewport,
            .rect = geometry.scopes.viewport,
        });
    }
    if (std::holds_alternative<SceneDockMainWorkAreaTarget>(target)) {
        return Result<DockTargetScopeGeometry>::Ok({
            .kind = DockTargetScopeKind::MainWorkArea,
            .rect = geometry.scopes.mainWorkArea,
            .corridors = geometry.scopeCorridors.mainWorkArea,
        });
    }
    if (std::holds_alternative<SceneDockWorkspaceTarget>(target)) {
        return Result<DockTargetScopeGeometry>::Ok({
            .kind = DockTargetScopeKind::Workspace,
            .rect = geometry.scopes.workspace,
            .corridors = geometry.scopeCorridors.workspace,
        });
    }
    return InvalidGeometry<DockTargetScopeGeometry>("Dock target scope is unknown");
}

[[nodiscard]] constexpr auto SameDockTargetScope(const DockTargetScopeGeometry& first,
                                                 const DockTargetScopeGeometry& second) noexcept
    -> bool {
    return first.kind == second.kind &&
           (first.kind != DockTargetScopeKind::PaneLeaf || first.paneGroup == second.paneGroup);
}

[[nodiscard]] constexpr auto PlacementIsKnown(SceneDockPlacement placement) noexcept -> bool {
    switch (placement) {
    case SceneDockPlacement::Tab:
    case SceneDockPlacement::Left:
    case SceneDockPlacement::Right:
    case SceneDockPlacement::Top:
    case SceneDockPlacement::Bottom:
        return true;
    }
    return false;
}

[[nodiscard]] constexpr auto PlacementIsValidForScope(DockTargetScopeKind scope,
                                                      SceneDockPlacement placement) noexcept
    -> bool {
    if (!PlacementIsKnown(placement)) {
        return false;
    }
    if (scope == DockTargetScopeKind::PaneLeaf) {
        return true;
    }
    if (scope == DockTargetScopeKind::Viewport || scope == DockTargetScopeKind::MainWorkArea ||
        scope == DockTargetScopeKind::Workspace) {
        return placement == SceneDockPlacement::Left || placement == SceneDockPlacement::Right ||
               placement == SceneDockPlacement::Bottom;
    }
    return false;
}

[[nodiscard]] constexpr auto CenteredDockTargetRect(float centerX, float centerY) noexcept
    -> EditorWorkspaceLogicalRect {
    constexpr float kHalfVisibleExtent = kDockTargetVisibleExtent * 0.5F;
    return {
        .x = centerX - kHalfVisibleExtent,
        .y = centerY - kHalfVisibleExtent,
        .width = kDockTargetVisibleExtent,
        .height = kDockTargetVisibleExtent,
    };
}

[[nodiscard]] auto ResolveLocalDockTargetRect(const DockTargetScopeGeometry& scope,
                                              SceneDockPlacement placement)
    -> EditorWorkspaceLogicalRect {
    float centerX = scope.rect.x + scope.rect.width * 0.5F;
    float centerY = scope.rect.y + scope.rect.height * 0.5F;
    switch (placement) {
    case SceneDockPlacement::Left:
        centerX -= kDockTargetSlotCenterDistance;
        break;
    case SceneDockPlacement::Right:
        centerX += kDockTargetSlotCenterDistance;
        break;
    case SceneDockPlacement::Top:
        centerY -= kDockTargetSlotCenterDistance;
        break;
    case SceneDockPlacement::Bottom:
        centerY += kDockTargetSlotCenterDistance;
        break;
    case SceneDockPlacement::Tab:
        break;
    }
    return CenteredDockTargetRect(centerX, centerY);
}

[[nodiscard]] auto ResolveOuterDockTargetRect(const DockTargetScopeGeometry& scope,
                                              SceneDockPlacement placement)
    -> EditorWorkspaceLogicalRect {
    const auto& corridors = *scope.corridors;
    const float centerX = scope.rect.x + scope.rect.width * 0.5F;
    const float centerY = scope.rect.y + scope.rect.height * 0.5F;
    switch (placement) {
    case SceneDockPlacement::Left:
        return {.x = RectRight(corridors.left),
                .y = centerY - kDockTargetVisibleExtent * 0.5F,
                .width = kDockTargetVisibleExtent,
                .height = kDockTargetVisibleExtent};
    case SceneDockPlacement::Right:
        return {.x = corridors.right.x - kDockTargetVisibleExtent,
                .y = centerY - kDockTargetVisibleExtent * 0.5F,
                .width = kDockTargetVisibleExtent,
                .height = kDockTargetVisibleExtent};
    case SceneDockPlacement::Bottom:
        return {.x = centerX - kDockTargetVisibleExtent * 0.5F,
                .y = corridors.bottom.y - kDockTargetVisibleExtent,
                .width = kDockTargetVisibleExtent,
                .height = kDockTargetVisibleExtent};
    case SceneDockPlacement::Tab:
    case SceneDockPlacement::Top:
        break;
    }
    return {};
}

[[nodiscard]] auto DockTargetScopeIsUsable(const DockTargetScopeGeometry& scope) -> bool {
    if (!RectHasPositiveSize(scope.rect)) {
        return false;
    }
    if (!scope.corridors.has_value()) {
        return true;
    }
    return RectHasPositiveSize(scope.corridors->left) &&
           RectHasPositiveSize(scope.corridors->right) &&
           RectHasPositiveSize(scope.corridors->bottom) &&
           RectContains(scope.rect, scope.corridors->left) &&
           RectContains(scope.rect, scope.corridors->right) &&
           RectContains(scope.rect, scope.corridors->bottom);
}

[[nodiscard]] auto ResolveNode(EditorWorkspaceNodeId nodeId,
                               std::span<const EditorWorkspaceNode> nodes)
    -> Result<std::reference_wrapper<const EditorWorkspaceNode>>;

[[nodiscard]] auto ResolveDockSplitTarget(const EditorWorkspaceLayout& layout,
                                          const SceneWorkspaceAnchors& anchors,
                                          const SceneDockTarget& target)
    -> Result<DockSplitTarget> {
    if (const auto* paneTarget = std::get_if<SceneDockPaneLeafTarget>(&target)) {
        auto node = ResolveNode(paneTarget->paneGroup, layout.nodes.Nodes());
        if (node.IsErr()) {
            return Result<DockSplitTarget>::Err(std::move(node).TakeError());
        }
        if (!std::holds_alternative<EditorWorkspacePaneGroup>(node.Unwrap().get().content)) {
            return InvalidGeometry<DockSplitTarget>(
                "Dock split pane target must reference a pane group");
        }
        return Result<DockSplitTarget>::Ok({
            .nodeId = paneTarget->paneGroup,
            .scope = DockTargetScopeKind::PaneLeaf,
            .placement = paneTarget->placement,
        });
    }
    if (const auto* viewportTarget = std::get_if<SceneDockViewportTarget>(&target)) {
        return Result<DockSplitTarget>::Ok({
            .nodeId = anchors.viewportLeaf,
            .scope = DockTargetScopeKind::Viewport,
            .placement = viewportTarget->placement,
        });
    }
    if (const auto* mainWorkAreaTarget = std::get_if<SceneDockMainWorkAreaTarget>(&target)) {
        return Result<DockSplitTarget>::Ok({
            .nodeId = anchors.mainWorkAreaRoot,
            .scope = DockTargetScopeKind::MainWorkArea,
            .placement = mainWorkAreaTarget->placement,
        });
    }
    if (const auto* workspaceTarget = std::get_if<SceneDockWorkspaceTarget>(&target)) {
        return Result<DockSplitTarget>::Ok({
            .nodeId = layout.primaryRoot,
            .scope = DockTargetScopeKind::Workspace,
            .placement = workspaceTarget->placement,
        });
    }
    return InvalidGeometry<DockSplitTarget>("Dock split target scope is unknown");
}

[[nodiscard]] auto ResolveNodeSizeContract(const EditorWorkspaceGeometry& geometry,
                                           EditorWorkspaceNodeId nodeId)
    -> Result<std::reference_wrapper<const EditorWorkspaceSizeContract>> {
    const auto found = std::ranges::find(geometry.nodeSizeContracts, nodeId,
                                         &EditorWorkspaceNodeSizeContract::nodeId);
    if (found == geometry.nodeSizeContracts.end()) {
        return InvalidGeometry<std::reference_wrapper<const EditorWorkspaceSizeContract>>(
            "Dock split target is missing its solved size contract");
    }
    return Result<std::reference_wrapper<const EditorWorkspaceSizeContract>>::Ok(
        std::cref(found->contract));
}

[[nodiscard]] auto ValidateTreeGeometryBounds(EditorWorkspaceLogicalRect rootRect,
                                              float splitterThickness) -> Result<void> {
    if (!RectHasPositiveSize(rootRect)) {
        return InvalidGeometry<void>(
            "Workspace geometry root rectangle must be finite with positive size");
    }
    if (!std::isfinite(splitterThickness) || splitterThickness < 0.0F) {
        return InvalidGeometry<void>(
            "Workspace geometry splitter thickness must be finite and non-negative");
    }
    return Result<void>::Ok();
}

[[nodiscard]] constexpr auto SizeTierIsValid(EditorWorkspaceSizeTier sizeTier) noexcept -> bool {
    return sizeTier == EditorWorkspaceSizeTier::UsableMinimum ||
           sizeTier == EditorWorkspaceSizeTier::EmergencyMinimum;
}

[[nodiscard]] constexpr auto MinimumExtent(const EditorWorkspaceSizeContract& contract,
                                           EditorWorkspaceSizeTier sizeTier) noexcept
    -> const EditorWorkspaceLogicalExtent& {
    return sizeTier == EditorWorkspaceSizeTier::UsableMinimum ? contract.usableMinimum
                                                              : contract.emergencyMinimum;
}

[[nodiscard]] constexpr auto MaximumExtent(EditorWorkspaceLogicalExtent first,
                                           EditorWorkspaceLogicalExtent second) noexcept
    -> EditorWorkspaceLogicalExtent {
    return {.width = std::max(first.width, second.width),
            .height = std::max(first.height, second.height)};
}

[[nodiscard]] auto CombineSplitExtent(EditorWorkspaceSplitAxis axis,
                                      EditorWorkspaceLogicalExtent first,
                                      EditorWorkspaceLogicalExtent second, float splitterThickness)
    -> Result<EditorWorkspaceLogicalExtent> {
    EditorWorkspaceLogicalExtent combined;
    if (axis == EditorWorkspaceSplitAxis::LeftRight) {
        combined = {.width = first.width + splitterThickness + second.width,
                    .height = std::max(first.height, second.height)};
    } else if (axis == EditorWorkspaceSplitAxis::TopBottom) {
        combined = {.width = std::max(first.width, second.width),
                    .height = first.height + splitterThickness + second.height};
    } else {
        return InvalidGeometry<EditorWorkspaceLogicalExtent>(
            "Workspace geometry split axis is invalid");
    }
    if (!IsValidEditorWorkspaceLogicalExtent(combined)) {
        return InvalidGeometry<EditorWorkspaceLogicalExtent>(
            "Workspace geometry size aggregation produced an invalid extent");
    }
    return Result<EditorWorkspaceLogicalExtent>::Ok(combined);
}

[[nodiscard]] auto
CombineSplitContract(EditorWorkspaceSplitAxis axis, const EditorWorkspaceSizeContract& first,
                     const EditorWorkspaceSizeContract& second, float splitterThickness)
    -> Result<EditorWorkspaceSizeContract> {
    auto ideal = CombineSplitExtent(axis, first.ideal, second.ideal, splitterThickness);
    if (ideal.IsErr()) {
        return Result<EditorWorkspaceSizeContract>::Err(std::move(ideal).TakeError());
    }
    auto usable =
        CombineSplitExtent(axis, first.usableMinimum, second.usableMinimum, splitterThickness);
    if (usable.IsErr()) {
        return Result<EditorWorkspaceSizeContract>::Err(std::move(usable).TakeError());
    }
    auto emergency = CombineSplitExtent(axis, first.emergencyMinimum, second.emergencyMinimum,
                                        splitterThickness);
    if (emergency.IsErr()) {
        return Result<EditorWorkspaceSizeContract>::Err(std::move(emergency).TakeError());
    }
    return Result<EditorWorkspaceSizeContract>::Ok({
        .ideal = ideal.Unwrap(),
        .usableMinimum = usable.Unwrap(),
        .emergencyMinimum = emergency.Unwrap(),
    });
}

[[nodiscard]] auto ResolveNode(EditorWorkspaceNodeId nodeId,
                               std::span<const EditorWorkspaceNode> nodes)
    -> Result<std::reference_wrapper<const EditorWorkspaceNode>> {
    if (!nodeId.IsValid() || static_cast<std::size_t>(nodeId.Value()) > nodes.size()) {
        return InvalidGeometry<std::reference_wrapper<const EditorWorkspaceNode>>(
            "Workspace geometry references an unknown node");
    }
    return Result<std::reference_wrapper<const EditorWorkspaceNode>>::Ok(
        std::cref(nodes[static_cast<std::size_t>(nodeId.Value() - 1U)]));
}

[[nodiscard]] auto ResolveNodeGeometry(std::span<const EditorWorkspaceNodeGeometry> nodes,
                                       EditorWorkspaceNodeId nodeId)
    -> Result<std::reference_wrapper<const EditorWorkspaceNodeGeometry>> {
    const auto found = std::ranges::find(nodes, nodeId, &EditorWorkspaceNodeGeometry::nodeId);
    if (found == nodes.end()) {
        return InvalidGeometry<std::reference_wrapper<const EditorWorkspaceNodeGeometry>>(
            "Workspace geometry anchor does not reference the solved primary tree");
    }
    return Result<std::reference_wrapper<const EditorWorkspaceNodeGeometry>>::Ok(std::cref(*found));
}

[[nodiscard]] auto ResolveWorkspaceScopeGeometry(const EditorWorkspaceLayout& layout,
                                                 const SceneWorkspaceAnchors& anchors,
                                                 const EditorWorkspaceTreeGeometry& tree,
                                                 EditorWorkspaceLogicalRect workspaceRect)
    -> Result<EditorWorkspaceScopeGeometry> {
    auto viewportNode = ResolveNode(anchors.viewportLeaf, layout.nodes.Nodes());
    if (viewportNode.IsErr()) {
        return Result<EditorWorkspaceScopeGeometry>::Err(std::move(viewportNode).TakeError());
    }
    if (!std::holds_alternative<EditorWorkspaceViewportLeaf>(viewportNode.Unwrap().get().content)) {
        return InvalidGeometry<EditorWorkspaceScopeGeometry>(
            "Workspace geometry viewport anchor must reference a viewport leaf");
    }

    auto viewport = ResolveNodeGeometry(tree.nodes, anchors.viewportLeaf);
    if (viewport.IsErr()) {
        return Result<EditorWorkspaceScopeGeometry>::Err(std::move(viewport).TakeError());
    }
    auto mainWorkArea = ResolveNodeGeometry(tree.nodes, anchors.mainWorkAreaRoot);
    if (mainWorkArea.IsErr()) {
        return Result<EditorWorkspaceScopeGeometry>::Err(std::move(mainWorkArea).TakeError());
    }

    std::optional<EditorWorkspaceLogicalRect> bottomStrip;
    if (anchors.bottomStripRoot.has_value()) {
        auto resolved = ResolveNodeGeometry(tree.nodes, *anchors.bottomStripRoot);
        if (resolved.IsErr()) {
            return Result<EditorWorkspaceScopeGeometry>::Err(std::move(resolved).TakeError());
        }
        bottomStrip = resolved.Unwrap().get().rect;
    }

    return Result<EditorWorkspaceScopeGeometry>::Ok({
        .workspace = workspaceRect,
        .viewport = viewport.Unwrap().get().rect,
        .mainWorkArea = mainWorkArea.Unwrap().get().rect,
        .bottomStrip = bottomStrip,
    });
}

[[nodiscard]] auto ResolveWorkspaceScopeCorridors(const EditorWorkspaceScopeGeometry& scopes)
    -> Result<EditorWorkspaceScopeCorridors> {
    if (!RectHasPositiveSize(scopes.workspace) || !RectHasPositiveSize(scopes.mainWorkArea) ||
        !RectContains(scopes.workspace, scopes.mainWorkArea)) {
        return InvalidGeometry<EditorWorkspaceScopeCorridors>(
            "Workspace scope corridors require a positive main work area inside the workspace");
    }

    if (scopes.workspace.width < 2.0F * kWorkspaceScopeCorridorThickness ||
        scopes.workspace.height < kWorkspaceScopeCorridorThickness) {
        return InvalidGeometry<EditorWorkspaceScopeCorridors>(
            "Workspace rectangle cannot fit its scope corridors");
    }

    const float workspaceRight = RectRight(scopes.workspace);
    const float workspaceBottom = RectBottom(scopes.workspace);
    const EditorWorkspaceEdgeCorridors workspaceCorridors{
        .left = {.x = scopes.workspace.x,
                 .y = scopes.workspace.y,
                 .width = kWorkspaceScopeCorridorThickness,
                 .height = scopes.workspace.height},
        .right = {.x = workspaceRight - kWorkspaceScopeCorridorThickness,
                  .y = scopes.workspace.y,
                  .width = kWorkspaceScopeCorridorThickness,
                  .height = scopes.workspace.height},
        .bottom = {.x = scopes.workspace.x,
                   .y = workspaceBottom - kWorkspaceScopeCorridorThickness,
                   .width = scopes.workspace.width,
                   .height = kWorkspaceScopeCorridorThickness},
    };

    const float mainWorkAreaRight = RectRight(scopes.mainWorkArea);
    const float mainWorkAreaBottom = RectBottom(scopes.mainWorkArea);
    const float mainCorridorLeft =
        std::max(scopes.mainWorkArea.x, scopes.workspace.x + kWorkspaceScopeCorridorThickness);
    const float mainCorridorRightEdge =
        std::min(mainWorkAreaRight, workspaceRight - kWorkspaceScopeCorridorThickness);
    const float mainCorridorBottomEdge =
        std::min(mainWorkAreaBottom, workspaceBottom - kWorkspaceScopeCorridorThickness);
    if (mainCorridorRightEdge - mainCorridorLeft < 2.0F * kMainWorkAreaScopeCorridorThickness ||
        mainCorridorBottomEdge - scopes.mainWorkArea.y < kMainWorkAreaScopeCorridorThickness) {
        return InvalidGeometry<EditorWorkspaceScopeCorridors>(
            "Main work area cannot fit disjoint scope corridors at full thickness");
    }

    const EditorWorkspaceEdgeCorridors mainWorkAreaCorridors{
        .left = {.x = mainCorridorLeft,
                 .y = scopes.mainWorkArea.y,
                 .width = kMainWorkAreaScopeCorridorThickness,
                 .height = scopes.mainWorkArea.height},
        .right = {.x = mainCorridorRightEdge - kMainWorkAreaScopeCorridorThickness,
                  .y = scopes.mainWorkArea.y,
                  .width = kMainWorkAreaScopeCorridorThickness,
                  .height = scopes.mainWorkArea.height},
        .bottom = {.x = scopes.mainWorkArea.x,
                   .y = mainCorridorBottomEdge - kMainWorkAreaScopeCorridorThickness,
                   .width = scopes.mainWorkArea.width,
                   .height = kMainWorkAreaScopeCorridorThickness},
    };

    return Result<EditorWorkspaceScopeCorridors>::Ok({
        .workspace = workspaceCorridors,
        .mainWorkArea = mainWorkAreaCorridors,
    });
}

[[nodiscard]] auto
ResolveNodeSizeContract(std::span<const EditorWorkspaceNode> nodes, EditorWorkspaceNodeId nodeId,
                        const FrozenEditorPaneRegistry& paneRegistry,
                        const EditorWorkspaceSizeContract& viewportSizeContract,
                        float splitterThickness, std::vector<bool>& resolving,
                        std::vector<std::optional<EditorWorkspaceSizeContract>>& nodeContracts)
    -> Result<EditorWorkspaceSizeContract> {
    auto nodeResult = ResolveNode(nodeId, nodes);
    if (nodeResult.IsErr()) {
        return Result<EditorWorkspaceSizeContract>::Err(std::move(nodeResult).TakeError());
    }
    const auto nodeIndex = static_cast<std::size_t>(nodeId.Value() - 1U);
    if (nodeContracts[nodeIndex].has_value()) {
        return Result<EditorWorkspaceSizeContract>::Ok(*nodeContracts[nodeIndex]);
    }
    if (resolving[nodeIndex]) {
        return InvalidGeometry<EditorWorkspaceSizeContract>(
            "Workspace geometry size aggregation contains a node cycle");
    }
    resolving[nodeIndex] = true;

    EditorWorkspaceSizeContract resolved;
    const auto& content = nodeResult.Unwrap().get().content;
    if (std::holds_alternative<EditorWorkspaceViewportLeaf>(content)) {
        resolved = viewportSizeContract;
    } else if (const auto* group = std::get_if<EditorWorkspacePaneGroup>(&content)) {
        if (group->tabs.empty()) {
            return InvalidGeometry<EditorWorkspaceSizeContract>(
                "Workspace geometry pane group must contain at least one pane");
        }
        bool hasContract = false;
        for (const auto& paneKey : group->tabs) {
            auto descriptor = paneRegistry.Find(paneKey);
            if (descriptor.IsErr()) {
                return Result<EditorWorkspaceSizeContract>::Err(std::move(descriptor).TakeError());
            }
            const auto& paneContract = descriptor.Unwrap().get().sizeContract;
            if (!hasContract) {
                resolved = paneContract;
                hasContract = true;
                continue;
            }
            resolved.ideal = MaximumExtent(resolved.ideal, paneContract.ideal);
            resolved.usableMinimum =
                MaximumExtent(resolved.usableMinimum, paneContract.usableMinimum);
            resolved.emergencyMinimum =
                MaximumExtent(resolved.emergencyMinimum, paneContract.emergencyMinimum);
        }
    } else {
        const auto& split = std::get<EditorWorkspaceBinarySplit>(content);
        auto first = ResolveNodeSizeContract(nodes, split.first, paneRegistry, viewportSizeContract,
                                             splitterThickness, resolving, nodeContracts);
        if (first.IsErr()) {
            return Result<EditorWorkspaceSizeContract>::Err(std::move(first).TakeError());
        }
        auto second =
            ResolveNodeSizeContract(nodes, split.second, paneRegistry, viewportSizeContract,
                                    splitterThickness, resolving, nodeContracts);
        if (second.IsErr()) {
            return Result<EditorWorkspaceSizeContract>::Err(std::move(second).TakeError());
        }
        auto combined =
            CombineSplitContract(split.axis, first.Unwrap(), second.Unwrap(), splitterThickness);
        if (combined.IsErr()) {
            return combined;
        }
        resolved = combined.Unwrap();
    }

    if (!IsValidEditorWorkspaceSizeContract(resolved)) {
        return InvalidGeometry<EditorWorkspaceSizeContract>(
            "Workspace geometry requires finite positive emergency, usable, and ideal extents in "
            "ascending order");
    }
    resolving[nodeIndex] = false;
    nodeContracts[nodeIndex] = resolved;
    return Result<EditorWorkspaceSizeContract>::Ok(resolved);
}

[[nodiscard]] auto
ResolveNodeContract(EditorWorkspaceNodeId nodeId,
                    std::span<const std::optional<EditorWorkspaceSizeContract>> nodeContracts)
    -> Result<std::reference_wrapper<const EditorWorkspaceSizeContract>> {
    if (!nodeId.IsValid() || static_cast<std::size_t>(nodeId.Value()) > nodeContracts.size()) {
        return InvalidGeometry<std::reference_wrapper<const EditorWorkspaceSizeContract>>(
            "Workspace geometry size constraints reference an unknown node");
    }
    const auto& contract = nodeContracts[static_cast<std::size_t>(nodeId.Value() - 1U)];
    if (!contract.has_value()) {
        return InvalidGeometry<std::reference_wrapper<const EditorWorkspaceSizeContract>>(
            "Workspace geometry size constraints are missing a node contract");
    }
    return Result<std::reference_wrapper<const EditorWorkspaceSizeContract>>::Ok(
        std::cref(*contract));
}

[[nodiscard]] auto AppendTreeGeometry(std::span<const EditorWorkspaceNode> nodes,
                                      EditorWorkspaceNodeId nodeId, EditorWorkspaceLogicalRect rect,
                                      float splitterThickness, std::vector<bool>& visited,
                                      const TreeSizeConstraints* sizeConstraints,
                                      EditorWorkspaceTreeGeometry& geometry) -> Result<void> {
    auto nodeResult = ResolveNode(nodeId, nodes);
    if (nodeResult.IsErr()) {
        return Result<void>::Err(std::move(nodeResult).TakeError());
    }

    const auto nodeIndex = static_cast<std::size_t>(nodeId.Value() - 1U);
    if (visited[nodeIndex]) {
        return InvalidGeometry<void>("Workspace geometry tree contains a repeated node");
    }
    visited[nodeIndex] = true;

    geometry.nodes.push_back(EditorWorkspaceNodeGeometry{.nodeId = nodeId, .rect = rect});

    const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&nodeResult.Unwrap().get().content);
    if (split == nullptr) {
        return Result<void>::Ok();
    }
    if (!std::isfinite(split->ratio) || split->ratio <= 0.0F || split->ratio >= 1.0F) {
        return InvalidGeometry<void>(
            "Workspace geometry split ratio must be finite and strictly between zero and one");
    }

    const bool isLeftRight = split->axis == EditorWorkspaceSplitAxis::LeftRight;
    if (!isLeftRight && split->axis != EditorWorkspaceSplitAxis::TopBottom) {
        return InvalidGeometry<void>("Workspace geometry split axis is invalid");
    }

    const float axisLength = isLeftRight ? rect.width : rect.height;
    const float availableLength = axisLength - splitterThickness;
    if (!std::isfinite(availableLength) || availableLength <= 0.0F) {
        return InvalidGeometry<void>(
            "Workspace geometry splitter leaves no positive space for split children");
    }

    float firstLength = availableLength * split->ratio;
    float secondLength = availableLength - firstLength;
    if (sizeConstraints != nullptr) {
        auto firstContract = ResolveNodeContract(split->first, sizeConstraints->nodeContracts);
        if (firstContract.IsErr()) {
            return Result<void>::Err(std::move(firstContract).TakeError());
        }
        auto secondContract = ResolveNodeContract(split->second, sizeConstraints->nodeContracts);
        if (secondContract.IsErr()) {
            return Result<void>::Err(std::move(secondContract).TakeError());
        }
        const auto& firstMinimum =
            MinimumExtent(firstContract.Unwrap().get(), sizeConstraints->sizeTier);
        const auto& secondMinimum =
            MinimumExtent(secondContract.Unwrap().get(), sizeConstraints->sizeTier);
        const float firstAxisMinimum = isLeftRight ? firstMinimum.width : firstMinimum.height;
        const float secondAxisMinimum = isLeftRight ? secondMinimum.width : secondMinimum.height;
        const float crossAxisLength = isLeftRight ? rect.height : rect.width;
        const float crossAxisMinimum = isLeftRight
                                           ? std::max(firstMinimum.height, secondMinimum.height)
                                           : std::max(firstMinimum.width, secondMinimum.width);
        if (crossAxisLength < crossAxisMinimum ||
            availableLength < firstAxisMinimum + secondAxisMinimum) {
            return InvalidGeometry<void>(
                "Workspace geometry rectangle cannot satisfy child size constraints");
        }
        firstLength =
            std::clamp(firstLength, firstAxisMinimum, availableLength - secondAxisMinimum);
        secondLength = availableLength - firstLength;
    }
    if (!std::isfinite(firstLength) || !std::isfinite(secondLength) || firstLength <= 0.0F ||
        secondLength <= 0.0F) {
        return InvalidGeometry<void>(
            "Workspace geometry split must leave positive space for both children");
    }

    EditorWorkspaceLogicalRect firstRect = rect;
    EditorWorkspaceLogicalRect secondRect = rect;
    EditorWorkspaceLogicalRect splitterRect = rect;
    if (isLeftRight) {
        firstRect.width = firstLength;
        splitterRect.x = rect.x + firstLength;
        splitterRect.width = splitterThickness;
        secondRect.x = splitterRect.x + splitterThickness;
        secondRect.width = secondLength;
    } else {
        firstRect.height = firstLength;
        splitterRect.y = rect.y + firstLength;
        splitterRect.height = splitterThickness;
        secondRect.y = splitterRect.y + splitterThickness;
        secondRect.height = secondLength;
    }
    if (!RectHasPositiveSize(firstRect) || !RectHasPositiveSize(secondRect) ||
        !RectIsFinite(splitterRect)) {
        return InvalidGeometry<void>("Workspace geometry split produced a non-finite rectangle");
    }

    geometry.splitters.push_back(
        EditorWorkspaceSplitterGeometry{.splitNodeId = nodeId, .rect = splitterRect});

    auto firstResult = AppendTreeGeometry(nodes, split->first, firstRect, splitterThickness,
                                          visited, sizeConstraints, geometry);
    if (firstResult.IsErr()) {
        return firstResult;
    }
    return AppendTreeGeometry(nodes, split->second, secondRect, splitterThickness, visited,
                              sizeConstraints, geometry);
}

[[nodiscard]] auto SolveTreeGeometry(const EditorWorkspaceLayout& layout,
                                     EditorWorkspaceNodeId root,
                                     EditorWorkspaceLogicalRect rootRect, float splitterThickness,
                                     const TreeSizeConstraints* sizeConstraints)
    -> Result<EditorWorkspaceTreeGeometry> {
    auto validBounds = ValidateTreeGeometryBounds(rootRect, splitterThickness);
    if (validBounds.IsErr()) {
        return Result<EditorWorkspaceTreeGeometry>::Err(std::move(validBounds).TakeError());
    }

    EditorWorkspaceTreeGeometry geometry;
    std::vector<bool> visited(layout.nodes.Nodes().size(), false);
    auto solved = AppendTreeGeometry(layout.nodes.Nodes(), root, rootRect, splitterThickness,
                                     visited, sizeConstraints, geometry);
    if (solved.IsErr()) {
        return Result<EditorWorkspaceTreeGeometry>::Err(std::move(solved).TakeError());
    }
    return Result<EditorWorkspaceTreeGeometry>::Ok(std::move(geometry));
}

} // namespace

auto SolveWorkspaceTreeGeometry(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId root,
                                EditorWorkspaceLogicalRect rootRect, float splitterThickness)
    -> Result<EditorWorkspaceTreeGeometry> {
    return SolveTreeGeometry(layout, root, rootRect, splitterThickness, nullptr);
}

auto SolveWorkspaceGeometry(const EditorWorkspaceGeometryRequest& request)
    -> Result<EditorWorkspaceGeometry> {
    auto validBounds = ValidateTreeGeometryBounds(request.workspaceRect, request.splitterThickness);
    if (validBounds.IsErr()) {
        return Result<EditorWorkspaceGeometry>::Err(std::move(validBounds).TakeError());
    }
    if (!SizeTierIsValid(request.sizeTier)) {
        return InvalidGeometry<EditorWorkspaceGeometry>("Workspace geometry size tier is invalid");
    }
    if (!IsValidEditorWorkspaceSizeContract(request.viewportSizeContract)) {
        return InvalidGeometry<EditorWorkspaceGeometry>(
            "Workspace viewport size contract requires finite positive emergency, usable, and "
            "ideal extents in ascending order");
    }

    const auto nodeCount = request.layout.nodes.Nodes().size();
    std::vector<bool> resolving(nodeCount, false);
    std::vector<std::optional<EditorWorkspaceSizeContract>> nodeContracts(nodeCount);
    auto rootContract = ResolveNodeSizeContract(
        request.layout.nodes.Nodes(), request.layout.primaryRoot, request.paneRegistry,
        request.viewportSizeContract, request.splitterThickness, resolving, nodeContracts);
    if (rootContract.IsErr()) {
        return Result<EditorWorkspaceGeometry>::Err(std::move(rootContract).TakeError());
    }

    const auto& rootMinimum = MinimumExtent(rootContract.Unwrap(), request.sizeTier);
    if (request.workspaceRect.width < rootMinimum.width ||
        request.workspaceRect.height < rootMinimum.height) {
        return InvalidGeometry<EditorWorkspaceGeometry>(
            "Workspace rectangle cannot satisfy the requested size constraints");
    }

    const TreeSizeConstraints sizeConstraints{
        .nodeContracts = nodeContracts,
        .sizeTier = request.sizeTier,
    };
    auto tree = SolveTreeGeometry(request.layout, request.layout.primaryRoot, request.workspaceRect,
                                  request.splitterThickness, &sizeConstraints);
    if (tree.IsErr()) {
        return Result<EditorWorkspaceGeometry>::Err(std::move(tree).TakeError());
    }

    auto scopes = ResolveWorkspaceScopeGeometry(request.layout, request.anchors, tree.Unwrap(),
                                                request.workspaceRect);
    if (scopes.IsErr()) {
        return Result<EditorWorkspaceGeometry>::Err(std::move(scopes).TakeError());
    }

    auto scopeCorridors = ResolveWorkspaceScopeCorridors(scopes.Unwrap());
    if (scopeCorridors.IsErr()) {
        return Result<EditorWorkspaceGeometry>::Err(std::move(scopeCorridors).TakeError());
    }

    EditorWorkspaceGeometry geometry{
        .tree = std::move(tree).Unwrap(),
        .scopes = std::move(scopes).Unwrap(),
        .scopeCorridors = std::move(scopeCorridors).Unwrap(),
        .splitterThickness = request.splitterThickness,
    };
    geometry.nodeSizeContracts.reserve(geometry.tree.nodes.size());
    for (const auto& nodeGeometry : geometry.tree.nodes) {
        const auto nodeIndex = static_cast<std::size_t>(nodeGeometry.nodeId.Value() - 1U);
        geometry.nodeSizeContracts.push_back({
            .nodeId = nodeGeometry.nodeId,
            .contract = *nodeContracts[nodeIndex],
        });
    }
    return Result<EditorWorkspaceGeometry>::Ok(std::move(geometry));
}

auto ResolveWorkspaceDockTargets(const EditorWorkspaceGeometry& geometry,
                                 std::span<const SceneDockTarget> policyApprovedTargets)
    -> Result<std::vector<EditorWorkspaceDockTargetGeometry>> {
    std::vector<EditorWorkspaceDockTargetGeometry> resolvedTargets;
    if (policyApprovedTargets.empty()) {
        return Result<std::vector<EditorWorkspaceDockTargetGeometry>>::Ok(
            std::move(resolvedTargets));
    }

    std::optional<DockTargetScopeGeometry> activeScope;
    std::vector<SceneDockPlacement> resolvedPlacements;
    resolvedTargets.reserve(policyApprovedTargets.size());
    resolvedPlacements.reserve(policyApprovedTargets.size());

    constexpr float kHitOutset = (kDockTargetHitExtent - kDockTargetVisibleExtent) * 0.5F;
    for (const auto& target : policyApprovedTargets) {
        auto scopeResult = ResolveDockTargetScope(geometry, target);
        if (scopeResult.IsErr()) {
            return Result<std::vector<EditorWorkspaceDockTargetGeometry>>::Err(
                std::move(scopeResult).TakeError());
        }
        const auto& scope = scopeResult.Unwrap();
        if (!DockTargetScopeIsUsable(scope)) {
            return InvalidGeometry<std::vector<EditorWorkspaceDockTargetGeometry>>(
                "Dock target scope geometry is invalid");
        }
        if (!activeScope.has_value()) {
            activeScope = scope;
        } else if (!SameDockTargetScope(*activeScope, scope)) {
            return InvalidGeometry<std::vector<EditorWorkspaceDockTargetGeometry>>(
                "Dock targets must belong to one active scope");
        }

        const auto placement = DockTargetPlacement(target);
        if (!PlacementIsValidForScope(scope.kind, placement)) {
            return InvalidGeometry<std::vector<EditorWorkspaceDockTargetGeometry>>(
                "Dock target placement is invalid for its scope");
        }
        if (std::ranges::find(resolvedPlacements, placement) != resolvedPlacements.end()) {
            return InvalidGeometry<std::vector<EditorWorkspaceDockTargetGeometry>>(
                "Dock target placements must be unique within an active scope");
        }
        resolvedPlacements.push_back(placement);

        const bool usesLocalSlots = scope.kind == DockTargetScopeKind::PaneLeaf ||
                                    scope.kind == DockTargetScopeKind::Viewport;
        const auto visibleRect = usesLocalSlots ? ResolveLocalDockTargetRect(scope, placement)
                                                : ResolveOuterDockTargetRect(scope, placement);
        const auto hitRect = ExpandRect(visibleRect, kHitOutset);
        if (!RectContains(scope.rect, hitRect)) {
            return Result<std::vector<EditorWorkspaceDockTargetGeometry>>::Ok({});
        }
        resolvedTargets.push_back({
            .target = target,
            .visibleRect = visibleRect,
            .hitRect = hitRect,
        });
    }

    constexpr float kGapOutset = kDockTargetMinimumHitGap * 0.5F;
    for (std::size_t first = 0; first < resolvedTargets.size(); ++first) {
        const auto expandedFirst = ExpandRect(resolvedTargets[first].hitRect, kGapOutset);
        for (std::size_t second = first + 1; second < resolvedTargets.size(); ++second) {
            const auto expandedSecond = ExpandRect(resolvedTargets[second].hitRect, kGapOutset);
            if (RectsOverlap(expandedFirst, expandedSecond)) {
                return Result<std::vector<EditorWorkspaceDockTargetGeometry>>::Ok({});
            }
        }
    }

    return Result<std::vector<EditorWorkspaceDockTargetGeometry>>::Ok(std::move(resolvedTargets));
}

auto ResolveWorkspaceDockSplit(const EditorWorkspaceDockSplitRequest& request)
    -> Result<EditorWorkspaceDockSplit> {
    if (!std::isfinite(request.geometry.splitterThickness) ||
        request.geometry.splitterThickness < 0.0F) {
        return InvalidGeometry<EditorWorkspaceDockSplit>(
            "Dock split requires a finite non-negative splitter thickness");
    }

    auto targetResult = ResolveDockSplitTarget(request.layout, request.anchors, request.target);
    if (targetResult.IsErr()) {
        return Result<EditorWorkspaceDockSplit>::Err(std::move(targetResult).TakeError());
    }
    const auto& target = targetResult.Unwrap();
    if (target.placement == SceneDockPlacement::Tab ||
        !PlacementIsValidForScope(target.scope, target.placement)) {
        return InvalidGeometry<EditorWorkspaceDockSplit>(
            "Dock split placement is invalid for its target scope");
    }

    auto targetNode = ResolveNode(target.nodeId, request.layout.nodes.Nodes());
    if (targetNode.IsErr()) {
        return Result<EditorWorkspaceDockSplit>::Err(std::move(targetNode).TakeError());
    }
    auto targetGeometry = ResolveNodeGeometry(request.geometry.tree.nodes, target.nodeId);
    if (targetGeometry.IsErr()) {
        return Result<EditorWorkspaceDockSplit>::Err(std::move(targetGeometry).TakeError());
    }
    auto targetContract = ResolveNodeSizeContract(request.geometry, target.nodeId);
    if (targetContract.IsErr()) {
        return Result<EditorWorkspaceDockSplit>::Err(std::move(targetContract).TakeError());
    }
    auto movingDescriptor = request.paneRegistry.Find(request.movingPane);
    if (movingDescriptor.IsErr()) {
        return Result<EditorWorkspaceDockSplit>::Err(std::move(movingDescriptor).TakeError());
    }

    const auto& targetRect = targetGeometry.Unwrap().get().rect;
    const auto& targetSize = targetContract.Unwrap().get();
    const auto& movingSize = movingDescriptor.Unwrap().get().sizeContract;
    if (!RectHasPositiveSize(targetRect) || !IsValidEditorWorkspaceSizeContract(targetSize) ||
        !IsValidEditorWorkspaceSizeContract(movingSize)) {
        return InvalidGeometry<EditorWorkspaceDockSplit>(
            "Dock split requires valid target geometry and size contracts");
    }

    const bool isLeftRight = target.placement == SceneDockPlacement::Left ||
                             target.placement == SceneDockPlacement::Right;
    const auto axis =
        isLeftRight ? EditorWorkspaceSplitAxis::LeftRight : EditorWorkspaceSplitAxis::TopBottom;
    const float axisLength = isLeftRight ? targetRect.width : targetRect.height;
    const float crossAxisLength = isLeftRight ? targetRect.height : targetRect.width;
    const float availableLength = axisLength - request.geometry.splitterThickness;
    const float movingMinimum =
        isLeftRight ? movingSize.usableMinimum.width : movingSize.usableMinimum.height;
    const float targetMinimum =
        isLeftRight ? targetSize.usableMinimum.width : targetSize.usableMinimum.height;
    const float movingCrossMinimum =
        isLeftRight ? movingSize.usableMinimum.height : movingSize.usableMinimum.width;
    const float targetCrossMinimum =
        isLeftRight ? targetSize.usableMinimum.height : targetSize.usableMinimum.width;
    if (!std::isfinite(availableLength) || availableLength < movingMinimum + targetMinimum ||
        crossAxisLength < std::max(movingCrossMinimum, targetCrossMinimum)) {
        return InvalidGeometry<EditorWorkspaceDockSplit>(
            "Dock split target cannot satisfy both usable minimums");
    }

    const float movingIdeal = isLeftRight ? movingSize.ideal.width : movingSize.ideal.height;
    const float movingLength =
        std::clamp(movingIdeal, movingMinimum, availableLength - targetMinimum);
    const bool movingPaneIsFirst =
        target.placement == SceneDockPlacement::Left || target.placement == SceneDockPlacement::Top;
    const float firstLength = movingPaneIsFirst ? movingLength : availableLength - movingLength;
    const float firstChildRatio = firstLength / availableLength;
    if (!std::isfinite(firstChildRatio) || firstChildRatio <= 0.0F || firstChildRatio >= 1.0F) {
        return InvalidGeometry<EditorWorkspaceDockSplit>(
            "Dock split produced an invalid child ratio");
    }

    return Result<EditorWorkspaceDockSplit>::Ok({
        .targetNode = target.nodeId,
        .axis = axis,
        .firstChildRatio = firstChildRatio,
    });
}

auto ResolveWorkspaceDockSplitPreviewRect(const EditorWorkspaceLayout& candidate,
                                          const EditorWorkspaceGeometry& candidateGeometry,
                                          EditorWorkspaceNodeId movingRoot)
    -> Result<EditorWorkspaceLogicalRect> {
    auto movingNode = ResolveNode(movingRoot, candidate.nodes.Nodes());
    if (movingNode.IsErr()) {
        return Result<EditorWorkspaceLogicalRect>::Err(std::move(movingNode).TakeError());
    }
    if (std::holds_alternative<EditorWorkspaceViewportLeaf>(movingNode.Unwrap().get().content)) {
        return InvalidGeometry<EditorWorkspaceLogicalRect>(
            "Dock split preview root cannot be the workspace viewport");
    }

    auto movingGeometry = ResolveNodeGeometry(candidateGeometry.tree.nodes, movingRoot);
    if (movingGeometry.IsErr()) {
        return Result<EditorWorkspaceLogicalRect>::Err(std::move(movingGeometry).TakeError());
    }
    const auto previewRect = movingGeometry.Unwrap().get().rect;
    if (!RectHasPositiveSize(previewRect)) {
        return InvalidGeometry<EditorWorkspaceLogicalRect>(
            "Dock split preview requires a finite positive solved rectangle");
    }
    return Result<EditorWorkspaceLogicalRect>::Ok(previewRect);
}

} // namespace duct::editor
