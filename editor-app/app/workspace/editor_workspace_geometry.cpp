#include "editor_workspace_geometry.h"

#include "editor_pane_registry.h"
#include "editor_workspace_layout_ops.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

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
constexpr float kBottomStripSpanGripWidth = 22.0F;
constexpr float kBottomStripSpanTargetGap = 8.0F;
constexpr float kToolRailWidth = 40.0F;
constexpr float kExpandedToolStationIdealWidth = 320.0F;
constexpr float kExpandedToolStationUsableWidth = 260.0F;
constexpr float kExpandedToolStationEmergencyWidth = 220.0F;
constexpr float kToolStationUsableHeight = 320.0F;
constexpr float kToolStationEmergencyHeight = 180.0F;

template <typename Value> [[nodiscard]] auto InvalidGeometry(std::string message) -> Result<Value> {
    return Result<Value>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

struct CollapsedBottomStripGeometry {
    EditorWorkspaceNodeId root;
    float tabHeight = 0.0F;
};

struct TreeSizeConstraints {
    std::span<const std::optional<EditorWorkspaceSizeContract>> nodeContracts;
    EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
    std::optional<CollapsedBottomStripGeometry> collapsedBottomStrip;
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

struct ToolStationGeometry {
    EditorWorkspaceLogicalRect contentRect;
    std::optional<EditorWorkspaceLogicalRect> toolStationRect;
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

[[nodiscard]] constexpr auto CenteredDockTargetRect(float centerX, float centerY,
                                                    float uiScale) noexcept
    -> EditorWorkspaceLogicalRect {
    const float visibleExtent = kDockTargetVisibleExtent * uiScale;
    const float halfVisibleExtent = visibleExtent * 0.5F;
    return {
        .x = centerX - halfVisibleExtent,
        .y = centerY - halfVisibleExtent,
        .width = visibleExtent,
        .height = visibleExtent,
    };
}

[[nodiscard]] auto ResolveLocalDockTargetRect(const DockTargetScopeGeometry& scope,
                                              SceneDockPlacement placement, float uiScale)
    -> EditorWorkspaceLogicalRect {
    float centerX = scope.rect.x + scope.rect.width * 0.5F;
    float centerY = scope.rect.y + scope.rect.height * 0.5F;
    const float slotCenterDistance = kDockTargetSlotCenterDistance * uiScale;
    switch (placement) {
    case SceneDockPlacement::Left:
        centerX -= slotCenterDistance;
        break;
    case SceneDockPlacement::Right:
        centerX += slotCenterDistance;
        break;
    case SceneDockPlacement::Top:
        centerY -= slotCenterDistance;
        break;
    case SceneDockPlacement::Bottom:
        centerY += slotCenterDistance;
        break;
    case SceneDockPlacement::Tab:
        break;
    }
    return CenteredDockTargetRect(centerX, centerY, uiScale);
}

[[nodiscard]] auto ResolveOuterDockTargetRect(const DockTargetScopeGeometry& scope,
                                              SceneDockPlacement placement, float uiScale)
    -> EditorWorkspaceLogicalRect {
    const auto& corridors = *scope.corridors;
    const float centerX = scope.rect.x + scope.rect.width * 0.5F;
    const float centerY = scope.rect.y + scope.rect.height * 0.5F;
    const float visibleExtent = kDockTargetVisibleExtent * uiScale;
    switch (placement) {
    case SceneDockPlacement::Left:
        return {.x = RectRight(corridors.left),
                .y = centerY - visibleExtent * 0.5F,
                .width = visibleExtent,
                .height = visibleExtent};
    case SceneDockPlacement::Right:
        return {.x = corridors.right.x - visibleExtent,
                .y = centerY - visibleExtent * 0.5F,
                .width = visibleExtent,
                .height = visibleExtent};
    case SceneDockPlacement::Bottom:
        return {.x = centerX - visibleExtent * 0.5F,
                .y = corridors.bottom.y - visibleExtent,
                .width = visibleExtent,
                .height = visibleExtent};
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

[[nodiscard]] auto
ValidateToolStationGeometryInput(const EditorWorkspaceToolStationState& toolStation)
    -> Result<void> {
    if (const auto* docked =
            std::get_if<EditorWorkspaceDockedToolStationPlacement>(&toolStation.placement)) {
        if (docked->side != EditorWorkspaceToolStationSide::Left &&
            docked->side != EditorWorkspaceToolStationSide::Right) {
            return InvalidGeometry<void>("Workspace Tool Station dock side is invalid");
        }
        return Result<void>::Ok();
    }
    const auto* floating =
        std::get_if<EditorWorkspaceFloatingToolStationPlacement>(&toolStation.placement);
    if (floating == nullptr || !RectHasPositiveSize(floating->logicalRect)) {
        return InvalidGeometry<void>(
            "Workspace Tool Station floating rectangle must be finite and positive");
    }
    return Result<void>::Ok();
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

[[nodiscard]] constexpr auto ScaleExtent(EditorWorkspaceLogicalExtent extent,
                                         float uiScale) noexcept -> EditorWorkspaceLogicalExtent {
    return {.width = extent.width * uiScale, .height = extent.height * uiScale};
}

[[nodiscard]] constexpr auto ScaleSizeContract(const EditorWorkspaceSizeContract& contract,
                                               float uiScale) noexcept
    -> EditorWorkspaceSizeContract {
    return {
        .ideal = ScaleExtent(contract.ideal, uiScale),
        .usableMinimum = ScaleExtent(contract.usableMinimum, uiScale),
        .emergencyMinimum = ScaleExtent(contract.emergencyMinimum, uiScale),
    };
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

[[nodiscard]] auto ResolveWorkspaceScopeGeometry(
    const EditorWorkspaceLayout& layout, const SceneWorkspaceAnchors& anchors,
    const EditorWorkspaceTreeGeometry& tree, EditorWorkspaceLogicalRect workspaceRect,
    EditorWorkspaceLogicalRect mainWorkAreaRect,
    std::optional<EditorWorkspaceLogicalRect> toolStationRect, float uiScale, float paneTabHeight)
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
    std::optional<EditorWorkspaceLogicalRect> bottomStrip;
    std::optional<EditorWorkspaceLogicalRect> bottomStripSpanGrip;
    std::optional<EditorWorkspaceLogicalRect> bottomStripCollapse;
    if (anchors.bottomStrip.has_value()) {
        auto resolved = ResolveNodeGeometry(tree.nodes, anchors.bottomStrip->root);
        if (resolved.IsErr()) {
            return Result<EditorWorkspaceScopeGeometry>::Err(std::move(resolved).TakeError());
        }
        bottomStrip = resolved.Unwrap().get().rect;
        const float gripWidth = kBottomStripSpanGripWidth * uiScale;
        const float gripHeight = paneTabHeight;
        const float controlGroupWidth = gripWidth * 2.0F;
        if (bottomStrip->width >= controlGroupWidth && bottomStrip->height >= gripHeight) {
            bottomStripCollapse = EditorWorkspaceLogicalRect{
                .x = RectRight(*bottomStrip) - gripWidth,
                .y = bottomStrip->y,
                .width = gripWidth,
                .height = gripHeight,
            };
            bottomStripSpanGrip = EditorWorkspaceLogicalRect{
                .x = bottomStripCollapse->x - gripWidth,
                .y = bottomStrip->y,
                .width = gripWidth,
                .height = gripHeight,
            };
        }
    }

    return Result<EditorWorkspaceScopeGeometry>::Ok({
        .workspace = workspaceRect,
        .viewport = viewport.Unwrap().get().rect,
        .mainWorkArea = mainWorkAreaRect,
        .toolStation = toolStationRect,
        .bottomStrip = bottomStrip,
        .bottomStripSpanGrip = bottomStripSpanGrip,
        .bottomStripCollapse = bottomStripCollapse,
    });
}

[[nodiscard]] auto
ResolveToolStationSizeContract(const EditorWorkspaceToolStationState& toolStation,
                               const EditorWorkspaceLogicalRect& workspaceRect, float uiScale)
    -> Result<EditorWorkspaceSizeContract> {
    if (!toolStation.visible || std::holds_alternative<EditorWorkspaceFloatingToolStationPlacement>(
                                    toolStation.placement)) {
        return InvalidGeometry<EditorWorkspaceSizeContract>(
            "Workspace geometry requested a size contract for an undocked Tool Station");
    }
    const float railWidth = kToolRailWidth * uiScale;
    const float idealWidth =
        toolStation.contextDeckExpanded ? kExpandedToolStationIdealWidth * uiScale : railWidth;
    const float usableWidth =
        toolStation.contextDeckExpanded ? kExpandedToolStationUsableWidth * uiScale : railWidth;
    const float emergencyWidth =
        toolStation.contextDeckExpanded ? kExpandedToolStationEmergencyWidth * uiScale : railWidth;
    EditorWorkspaceSizeContract contract{
        .ideal = {.width = idealWidth, .height = workspaceRect.height},
        .usableMinimum = {.width = usableWidth, .height = kToolStationUsableHeight * uiScale},
        .emergencyMinimum = {.width = emergencyWidth,
                             .height = kToolStationEmergencyHeight * uiScale},
    };
    if (!IsValidEditorWorkspaceSizeContract(contract)) {
        return InvalidGeometry<EditorWorkspaceSizeContract>(
            "Workspace geometry requires a valid Tool Station size contract");
    }
    return Result<EditorWorkspaceSizeContract>::Ok(contract);
}

[[nodiscard]] auto CombineToolStationContract(const EditorWorkspaceSizeContract& content,
                                              const EditorWorkspaceSizeContract& toolStation)
    -> Result<EditorWorkspaceSizeContract> {
    EditorWorkspaceSizeContract combined{
        .ideal = {.width = content.ideal.width + toolStation.ideal.width,
                  .height = std::max(content.ideal.height, toolStation.ideal.height)},
        .usableMinimum = {.width = content.usableMinimum.width + toolStation.usableMinimum.width,
                          .height = std::max(content.usableMinimum.height,
                                             toolStation.usableMinimum.height)},
        .emergencyMinimum = {.width = content.emergencyMinimum.width +
                                      toolStation.emergencyMinimum.width,
                             .height = std::max(content.emergencyMinimum.height,
                                                toolStation.emergencyMinimum.height)},
    };
    if (!IsValidEditorWorkspaceSizeContract(combined)) {
        return InvalidGeometry<EditorWorkspaceSizeContract>(
            "Workspace geometry produced an invalid Tool Station content contract");
    }
    return Result<EditorWorkspaceSizeContract>::Ok(combined);
}

[[nodiscard]] auto ResolveConstrainedNodeSizeContract(
    std::span<const EditorWorkspaceNode> nodes, EditorWorkspaceNodeId nodeId,
    EditorWorkspaceNodeId mainWorkAreaRoot, const EditorWorkspaceSizeContract& mainWorkAreaContract,
    float splitterThickness,
    std::span<const std::optional<EditorWorkspaceSizeContract>> rawContracts,
    std::vector<std::optional<EditorWorkspaceSizeContract>>& constrainedContracts)
    -> Result<EditorWorkspaceSizeContract> {
    auto nodeResult = ResolveNode(nodeId, nodes);
    if (nodeResult.IsErr()) {
        return Result<EditorWorkspaceSizeContract>::Err(std::move(nodeResult).TakeError());
    }
    const auto nodeIndex = static_cast<std::size_t>(nodeId.Value() - 1U);
    if (constrainedContracts[nodeIndex].has_value()) {
        return Result<EditorWorkspaceSizeContract>::Ok(*constrainedContracts[nodeIndex]);
    }
    if (nodeId == mainWorkAreaRoot) {
        constrainedContracts[nodeIndex] = mainWorkAreaContract;
        return Result<EditorWorkspaceSizeContract>::Ok(mainWorkAreaContract);
    }

    const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&nodeResult.Unwrap().get().content);
    if (split == nullptr) {
        const auto& contract = rawContracts[nodeIndex];
        if (!contract.has_value()) {
            return InvalidGeometry<EditorWorkspaceSizeContract>(
                "Workspace geometry is missing a raw node size contract");
        }
        constrainedContracts[nodeIndex] = *contract;
        return Result<EditorWorkspaceSizeContract>::Ok(*contract);
    }

    DUCT_TRY_ASSIGN(auto first, ResolveConstrainedNodeSizeContract(
                                    nodes, split->first, mainWorkAreaRoot, mainWorkAreaContract,
                                    splitterThickness, rawContracts, constrainedContracts));
    DUCT_TRY_ASSIGN(auto second, ResolveConstrainedNodeSizeContract(
                                     nodes, split->second, mainWorkAreaRoot, mainWorkAreaContract,
                                     splitterThickness, rawContracts, constrainedContracts));
    DUCT_TRY_ASSIGN(auto combined,
                    CombineSplitContract(split->axis, first, second, splitterThickness));
    constrainedContracts[nodeIndex] = combined;
    return Result<EditorWorkspaceSizeContract>::Ok(combined);
}

[[nodiscard]] auto ResolveToolStationGeometry(
    const EditorWorkspaceToolStationState& toolStation, EditorWorkspaceSizeTier sizeTier,
    const EditorWorkspaceSizeContract& contentContract,
    const EditorWorkspaceSizeContract& toolStationContract,
    EditorWorkspaceLogicalRect mainWorkAreaRect) -> Result<ToolStationGeometry> {
    const auto* docked =
        std::get_if<EditorWorkspaceDockedToolStationPlacement>(&toolStation.placement);
    if (!toolStation.visible || docked == nullptr) {
        return Result<ToolStationGeometry>::Ok({.contentRect = mainWorkAreaRect});
    }

    const float contentMinimum = MinimumExtent(contentContract, sizeTier).width;
    const float stationMinimum = MinimumExtent(toolStationContract, sizeTier).width;
    const float maximumStationWidth = mainWorkAreaRect.width - contentMinimum;
    if (maximumStationWidth < stationMinimum) {
        return InvalidGeometry<ToolStationGeometry>(
            "Main work area cannot satisfy Tool Station and content minimum widths");
    }
    const float stationWidth =
        std::clamp(toolStationContract.ideal.width, stationMinimum, maximumStationWidth);
    const bool dockedLeft = docked->side == EditorWorkspaceToolStationSide::Left;
    const EditorWorkspaceLogicalRect stationRect{
        .x = dockedLeft ? mainWorkAreaRect.x : RectRight(mainWorkAreaRect) - stationWidth,
        .y = mainWorkAreaRect.y,
        .width = stationWidth,
        .height = mainWorkAreaRect.height,
    };
    const EditorWorkspaceLogicalRect contentRect{
        .x = dockedLeft ? mainWorkAreaRect.x + stationWidth : mainWorkAreaRect.x,
        .y = mainWorkAreaRect.y,
        .width = mainWorkAreaRect.width - stationWidth,
        .height = mainWorkAreaRect.height,
    };
    return Result<ToolStationGeometry>::Ok(
        {.contentRect = contentRect, .toolStationRect = stationRect});
}

[[nodiscard]] auto ReplaceSubtreeGeometry(EditorWorkspaceTreeGeometry& destination,
                                          const EditorWorkspaceTreeGeometry& subtree)
    -> Result<void> {
    for (const auto& node : subtree.nodes) {
        const auto found =
            std::ranges::find(destination.nodes, node.nodeId, &EditorWorkspaceNodeGeometry::nodeId);
        if (found == destination.nodes.end()) {
            return InvalidGeometry<void>(
                "Workspace geometry cannot replace a missing subtree node");
        }
        found->rect = node.rect;
    }
    for (const auto& splitter : subtree.splitters) {
        const auto found = std::ranges::find(destination.splitters, splitter.splitNodeId,
                                             &EditorWorkspaceSplitterGeometry::splitNodeId);
        if (found == destination.splitters.end()) {
            return InvalidGeometry<void>(
                "Workspace geometry cannot replace a missing subtree splitter");
        }
        found->rect = splitter.rect;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveWorkspaceScopeCorridors(const EditorWorkspaceScopeGeometry& scopes,
                                                  float uiScale)
    -> Result<EditorWorkspaceScopeCorridors> {
    if (!RectHasPositiveSize(scopes.workspace) || !RectHasPositiveSize(scopes.mainWorkArea) ||
        !RectContains(scopes.workspace, scopes.mainWorkArea)) {
        return InvalidGeometry<EditorWorkspaceScopeCorridors>(
            "Workspace scope corridors require a positive main work area inside the workspace");
    }

    const float workspaceCorridorThickness = kWorkspaceScopeCorridorThickness * uiScale;
    const float mainWorkAreaCorridorThickness = kMainWorkAreaScopeCorridorThickness * uiScale;
    if (scopes.workspace.width < 2.0F * workspaceCorridorThickness ||
        scopes.workspace.height < workspaceCorridorThickness) {
        return InvalidGeometry<EditorWorkspaceScopeCorridors>(
            "Workspace rectangle cannot fit its scope corridors");
    }

    const float workspaceRight = RectRight(scopes.workspace);
    const float workspaceBottom = RectBottom(scopes.workspace);
    const EditorWorkspaceEdgeCorridors workspaceCorridors{
        .left = {.x = scopes.workspace.x,
                 .y = scopes.workspace.y,
                 .width = workspaceCorridorThickness,
                 .height = scopes.workspace.height},
        .right = {.x = workspaceRight - workspaceCorridorThickness,
                  .y = scopes.workspace.y,
                  .width = workspaceCorridorThickness,
                  .height = scopes.workspace.height},
        .bottom = {.x = scopes.workspace.x,
                   .y = workspaceBottom - workspaceCorridorThickness,
                   .width = scopes.workspace.width,
                   .height = workspaceCorridorThickness},
    };

    const float mainWorkAreaRight = RectRight(scopes.mainWorkArea);
    const float mainWorkAreaBottom = RectBottom(scopes.mainWorkArea);
    const float mainCorridorLeft =
        std::max(scopes.mainWorkArea.x, scopes.workspace.x + workspaceCorridorThickness);
    const float mainCorridorRightEdge =
        std::min(mainWorkAreaRight, workspaceRight - workspaceCorridorThickness);
    const float mainCorridorBottomEdge =
        std::min(mainWorkAreaBottom, workspaceBottom - workspaceCorridorThickness);
    if (mainCorridorRightEdge - mainCorridorLeft < 2.0F * mainWorkAreaCorridorThickness ||
        mainCorridorBottomEdge - scopes.mainWorkArea.y < mainWorkAreaCorridorThickness) {
        return InvalidGeometry<EditorWorkspaceScopeCorridors>(
            "Main work area cannot fit disjoint scope corridors at full thickness");
    }

    const EditorWorkspaceEdgeCorridors mainWorkAreaCorridors{
        .left = {.x = mainCorridorLeft,
                 .y = scopes.mainWorkArea.y,
                 .width = mainWorkAreaCorridorThickness,
                 .height = scopes.mainWorkArea.height},
        .right = {.x = mainCorridorRightEdge - mainWorkAreaCorridorThickness,
                  .y = scopes.mainWorkArea.y,
                  .width = mainWorkAreaCorridorThickness,
                  .height = scopes.mainWorkArea.height},
        .bottom = {.x = scopes.mainWorkArea.x,
                   .y = mainCorridorBottomEdge - mainWorkAreaCorridorThickness,
                   .width = scopes.mainWorkArea.width,
                   .height = mainWorkAreaCorridorThickness},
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
                        float splitterThickness, float uiScale, std::vector<bool>& resolving,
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
        resolved = ScaleSizeContract(viewportSizeContract, uiScale);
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
            const auto paneContract =
                ScaleSizeContract(descriptor.Unwrap().get().sizeContract, uiScale);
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
                                             splitterThickness, uiScale, resolving, nodeContracts);
        if (first.IsErr()) {
            return Result<EditorWorkspaceSizeContract>::Err(std::move(first).TakeError());
        }
        auto second =
            ResolveNodeSizeContract(nodes, split.second, paneRegistry, viewportSizeContract,
                                    splitterThickness, uiScale, resolving, nodeContracts);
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
                                      EditorWorkspaceTreeGeometry& geometry,
                                      bool insideCollapsedStrip = false) -> Result<void> {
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

    const bool collapsedStripRoot = sizeConstraints != nullptr &&
                                    sizeConstraints->collapsedBottomStrip.has_value() &&
                                    sizeConstraints->collapsedBottomStrip->root == nodeId;
    const bool inCollapsedStrip = insideCollapsedStrip || collapsedStripRoot;
    const bool collapsedAttachment = sizeConstraints != nullptr &&
                                     sizeConstraints->collapsedBottomStrip.has_value() &&
                                     split->axis == EditorWorkspaceSplitAxis::TopBottom &&
                                     split->second == sizeConstraints->collapsedBottomStrip->root;

    bool isLeftRight = split->axis == EditorWorkspaceSplitAxis::LeftRight;
    if (!isLeftRight && split->axis != EditorWorkspaceSplitAxis::TopBottom) {
        return InvalidGeometry<void>("Workspace geometry split axis is invalid");
    }
    if (inCollapsedStrip && !collapsedAttachment && !isLeftRight) {
        isLeftRight = true;
    }

    const bool freezeSplitter = collapsedAttachment || inCollapsedStrip;
    const float laidSplitter = freezeSplitter ? 0.0F : splitterThickness;
    const float axisLength = isLeftRight ? rect.width : rect.height;
    const float availableLength = axisLength - laidSplitter;
    if (!std::isfinite(availableLength) || availableLength <= 0.0F) {
        return InvalidGeometry<void>(
            "Workspace geometry splitter leaves no positive space for split children");
    }

    float firstLength = availableLength * split->ratio;
    float secondLength = availableLength - firstLength;
    if (collapsedAttachment) {
        const float tabHeight = sizeConstraints->collapsedBottomStrip->tabHeight;
        if (!std::isfinite(tabHeight) || tabHeight <= 0.0F || tabHeight >= availableLength) {
            return InvalidGeometry<void>(
                "Workspace geometry cannot collapse the Bottom Strip into the Tab row");
        }
        secondLength = tabHeight;
        firstLength = availableLength - secondLength;
    }
    if (sizeConstraints != nullptr && !inCollapsedStrip) {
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
        const float secondAxisMinimum =
            collapsedAttachment ? sizeConstraints->collapsedBottomStrip->tabHeight
                                : (isLeftRight ? secondMinimum.width : secondMinimum.height);
        const float crossAxisLength = isLeftRight ? rect.height : rect.width;
        const float crossAxisMinimum =
            collapsedAttachment ? firstMinimum.width
                                : (isLeftRight ? std::max(firstMinimum.height, secondMinimum.height)
                                               : std::max(firstMinimum.width, secondMinimum.width));
        if (crossAxisLength < crossAxisMinimum ||
            availableLength < firstAxisMinimum + secondAxisMinimum) {
            return InvalidGeometry<void>(
                "Workspace geometry rectangle cannot satisfy child size constraints");
        }
        if (!collapsedAttachment) {
            firstLength =
                std::clamp(firstLength, firstAxisMinimum, availableLength - secondAxisMinimum);
            secondLength = availableLength - firstLength;
        } else if (firstLength < firstAxisMinimum) {
            return InvalidGeometry<void>(
                "Workspace geometry cannot collapse the Bottom Strip without starving its sibling");
        }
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
        splitterRect.width = laidSplitter;
        secondRect.x = splitterRect.x + laidSplitter;
        secondRect.width = secondLength;
    } else {
        firstRect.height = firstLength;
        splitterRect.y = rect.y + firstLength;
        splitterRect.height = laidSplitter;
        secondRect.y = splitterRect.y + laidSplitter;
        secondRect.height = secondLength;
    }
    if (!RectHasPositiveSize(firstRect) || !RectHasPositiveSize(secondRect) ||
        (!freezeSplitter && !RectIsFinite(splitterRect))) {
        return InvalidGeometry<void>("Workspace geometry split produced a non-finite rectangle");
    }

    if (!freezeSplitter) {
        geometry.splitters.push_back(
            EditorWorkspaceSplitterGeometry{.splitNodeId = nodeId, .rect = splitterRect});
    }

    const bool firstInsideStrip = inCollapsedStrip;
    const bool secondInsideStrip = inCollapsedStrip || collapsedAttachment;
    auto firstResult = AppendTreeGeometry(nodes, split->first, firstRect, splitterThickness,
                                          visited, sizeConstraints, geometry, firstInsideStrip);
    if (firstResult.IsErr()) {
        return firstResult;
    }
    return AppendTreeGeometry(nodes, split->second, secondRect, splitterThickness, visited,
                              sizeConstraints, geometry, secondInsideStrip);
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

struct DockedToolStationContracts {
    EditorWorkspaceNodeId contentRoot;
    EditorWorkspaceSizeContract content;
    EditorWorkspaceSizeContract toolStation;
};

struct WorkspaceGeometryContracts {
    std::vector<std::optional<EditorWorkspaceSizeContract>> rawNodeContracts;
    std::vector<std::optional<EditorWorkspaceSizeContract>> constrainedNodeContracts;
    EditorWorkspaceSizeContract root;
    EditorWorkspaceSizeContract mainWorkArea;
    std::optional<DockedToolStationContracts> dockedToolStation;
};

[[nodiscard]] auto ResolveWorkspaceGeometryContracts(const EditorWorkspaceGeometryRequest& request,
                                                     float uiScale)
    -> Result<WorkspaceGeometryContracts> {
    const auto nodeCount = request.layout.nodes.Nodes().size();
    std::vector<bool> resolving(nodeCount, false);
    std::vector<std::optional<EditorWorkspaceSizeContract>> rawNodeContracts(nodeCount);
    auto rawRootContract =
        ResolveNodeSizeContract(request.layout.nodes.Nodes(), request.layout.primaryRoot,
                                request.paneRegistry, request.viewportSizeContract,
                                request.splitterThickness, uiScale, resolving, rawNodeContracts);
    if (rawRootContract.IsErr()) {
        return Result<WorkspaceGeometryContracts>::Err(std::move(rawRootContract).TakeError());
    }

    auto mainWorkAreaContentContract =
        ResolveNodeContract(request.anchors.mainWorkAreaRoot, rawNodeContracts);
    if (mainWorkAreaContentContract.IsErr()) {
        return Result<WorkspaceGeometryContracts>::Err(
            std::move(mainWorkAreaContentContract).TakeError());
    }

    const bool hasDockedToolStation =
        request.toolStation.visible &&
        std::holds_alternative<EditorWorkspaceDockedToolStationPlacement>(
            request.toolStation.placement);
    const bool toolStationSpansBottomStrip =
        !request.anchors.bottomStrip.has_value() ||
        request.anchors.bottomStrip->span.left == EditorBottomStripLeftBoundary::Viewport;
    const EditorWorkspaceNodeId toolStationContentRoot =
        toolStationSpansBottomStrip ? request.layout.primaryRoot : request.anchors.mainWorkAreaRoot;
    DUCT_TRY_ASSIGN(auto toolStationContentContract,
                    ResolveNodeContract(toolStationContentRoot, rawNodeContracts));

    std::optional<DockedToolStationContracts> dockedToolStation;
    EditorWorkspaceSizeContract mainWorkAreaContract = mainWorkAreaContentContract.Unwrap().get();
    std::vector<std::optional<EditorWorkspaceSizeContract>> constrainedNodeContracts =
        rawNodeContracts;
    EditorWorkspaceSizeContract rootContract = rawRootContract.Unwrap();
    if (hasDockedToolStation) {
        DUCT_TRY_ASSIGN(
            auto toolStationContract,
            ResolveToolStationSizeContract(request.toolStation, request.workspaceRect, uiScale));
        DUCT_TRY_ASSIGN(mainWorkAreaContract,
                        toolStationContentRoot == request.anchors.mainWorkAreaRoot
                            ? CombineToolStationContract(mainWorkAreaContentContract.Unwrap().get(),
                                                         toolStationContract)
                            : Result<EditorWorkspaceSizeContract>::Ok(
                                  mainWorkAreaContentContract.Unwrap().get()));
        DUCT_TRY_ASSIGN(
            auto constrainedToolStationContentContract,
            CombineToolStationContract(toolStationContentContract.get(), toolStationContract));
        if (toolStationContentRoot == request.layout.primaryRoot) {
            constrainedNodeContracts = rawNodeContracts;
            constrainedNodeContracts[static_cast<std::size_t>(
                toolStationContentRoot.Value() - 1U)] = constrainedToolStationContentContract;
            rootContract = constrainedToolStationContentContract;
        } else {
            constrainedNodeContracts.assign(nodeCount, std::nullopt);
            DUCT_TRY_ASSIGN(rootContract,
                            ResolveConstrainedNodeSizeContract(
                                request.layout.nodes.Nodes(), request.layout.primaryRoot,
                                toolStationContentRoot, constrainedToolStationContentContract,
                                request.splitterThickness, rawNodeContracts,
                                constrainedNodeContracts));
        }
        dockedToolStation = DockedToolStationContracts{
            .contentRoot = toolStationContentRoot,
            .content = toolStationContentContract.get(),
            .toolStation = toolStationContract,
        };
    }

    const auto& rootMinimum = MinimumExtent(rootContract, request.sizeTier);
    if (request.workspaceRect.width < rootMinimum.width ||
        request.workspaceRect.height < rootMinimum.height) {
        return InvalidGeometry<WorkspaceGeometryContracts>(
            "Workspace rectangle cannot satisfy the requested size constraints");
    }

    return Result<WorkspaceGeometryContracts>::Ok({
        .rawNodeContracts = std::move(rawNodeContracts),
        .constrainedNodeContracts = std::move(constrainedNodeContracts),
        .root = rootContract,
        .mainWorkArea = mainWorkAreaContract,
        .dockedToolStation = dockedToolStation,
    });
}

struct WorkspaceTreeSolveResult {
    EditorWorkspaceTreeGeometry tree;
    EditorWorkspaceLogicalRect mainWorkAreaRect;
    std::optional<EditorWorkspaceLogicalRect> toolStationRect;
};

[[nodiscard]] auto SolveWorkspaceProductTree(const EditorWorkspaceGeometryRequest& request,
                                             const WorkspaceGeometryContracts& contracts)
    -> Result<WorkspaceTreeSolveResult> {
    TreeSizeConstraints sizeConstraints{
        .nodeContracts = contracts.constrainedNodeContracts,
        .sizeTier = request.sizeTier,
    };
    if (request.anchors.bottomStrip.has_value() && request.anchors.bottomStrip->collapsed) {
        sizeConstraints.collapsedBottomStrip = CollapsedBottomStripGeometry{
            .root = request.anchors.bottomStrip->root,
            .tabHeight = request.paneTabHeight,
        };
    }
    auto tree = SolveTreeGeometry(request.layout, request.layout.primaryRoot, request.workspaceRect,
                                  request.splitterThickness, &sizeConstraints);
    if (tree.IsErr()) {
        return Result<WorkspaceTreeSolveResult>::Err(std::move(tree).TakeError());
    }

    auto mainWorkAreaNodeGeometry =
        ResolveNodeGeometry(tree.Unwrap().nodes, request.anchors.mainWorkAreaRoot);
    if (mainWorkAreaNodeGeometry.IsErr()) {
        return Result<WorkspaceTreeSolveResult>::Err(
            std::move(mainWorkAreaNodeGeometry).TakeError());
    }
    const auto mainWorkAreaRect = mainWorkAreaNodeGeometry.Unwrap().get().rect;
    ToolStationGeometry toolStationGeometry{.contentRect = mainWorkAreaRect};
    if (contracts.dockedToolStation.has_value()) {
        const auto& dockedToolStation = *contracts.dockedToolStation;
        DUCT_TRY_ASSIGN(auto toolStationContentGeometry,
                        ResolveNodeGeometry(tree.Unwrap().nodes, dockedToolStation.contentRoot));
        DUCT_TRY_ASSIGN(toolStationGeometry,
                        ResolveToolStationGeometry(
                            request.toolStation, request.sizeTier, dockedToolStation.content,
                            dockedToolStation.toolStation, toolStationContentGeometry.get().rect));
        TreeSizeConstraints contentSizeConstraints{
            .nodeContracts = contracts.rawNodeContracts,
            .sizeTier = request.sizeTier,
            .collapsedBottomStrip = sizeConstraints.collapsedBottomStrip,
        };
        DUCT_TRY_ASSIGN(auto contentTree,
                        SolveTreeGeometry(request.layout, dockedToolStation.contentRoot,
                                          toolStationGeometry.contentRect,
                                          request.splitterThickness, &contentSizeConstraints));
        DUCT_TRY(ReplaceSubtreeGeometry(tree.Unwrap(), contentTree));
    }

    return Result<WorkspaceTreeSolveResult>::Ok({
        .tree = std::move(tree).Unwrap(),
        .mainWorkAreaRect = mainWorkAreaRect,
        .toolStationRect = toolStationGeometry.toolStationRect,
    });
}

[[nodiscard]] auto BuildWorkspaceGeometry(const EditorWorkspaceGeometryRequest& request,
                                          const WorkspaceGeometryContracts& contracts,
                                          WorkspaceTreeSolveResult solved)
    -> Result<EditorWorkspaceGeometry> {
    const float uiScale = request.uiScale.Value();
    auto scopes = ResolveWorkspaceScopeGeometry(
        request.layout, request.anchors, solved.tree, request.workspaceRect,
        solved.mainWorkAreaRect, solved.toolStationRect, uiScale, request.paneTabHeight);
    if (scopes.IsErr()) {
        return Result<EditorWorkspaceGeometry>::Err(std::move(scopes).TakeError());
    }

    auto scopeCorridors = ResolveWorkspaceScopeCorridors(scopes.Unwrap(), uiScale);
    if (scopeCorridors.IsErr()) {
        return Result<EditorWorkspaceGeometry>::Err(std::move(scopeCorridors).TakeError());
    }

    EditorWorkspaceGeometry geometry{
        .tree = std::move(solved.tree),
        .scopes = std::move(scopes).Unwrap(),
        .scopeSizeContracts =
            {
                .workspace = contracts.root,
                .viewport = ScaleSizeContract(request.viewportSizeContract, uiScale),
                .mainWorkArea = contracts.mainWorkArea,
            },
        .scopeCorridors = std::move(scopeCorridors).Unwrap(),
        .viewportSizeContract = request.viewportSizeContract,
        .splitterThickness = request.splitterThickness,
        .paneTabHeight = request.paneTabHeight,
        .uiScale = request.uiScale,
        .sizeTier = request.sizeTier,
    };
    geometry.nodeSizeContracts.reserve(geometry.tree.nodes.size());
    for (const auto& nodeGeometry : geometry.tree.nodes) {
        const auto nodeIndex = static_cast<std::size_t>(nodeGeometry.nodeId.Value() - 1U);
        geometry.nodeSizeContracts.push_back({
            .nodeId = nodeGeometry.nodeId,
            .contract = *contracts.rawNodeContracts[nodeIndex],
        });
    }
    return Result<EditorWorkspaceGeometry>::Ok(std::move(geometry));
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
    const float uiScale = request.uiScale.Value();
    if (!std::isfinite(request.paneTabHeight) || request.paneTabHeight <= 0.0F) {
        return InvalidGeometry<EditorWorkspaceGeometry>(
            "Workspace geometry requires a positive Pane Tab height");
    }
    if (!IsValidEditorWorkspaceSizeContract(request.viewportSizeContract)) {
        return InvalidGeometry<EditorWorkspaceGeometry>(
            "Workspace viewport size contract requires finite positive emergency, usable, and "
            "ideal extents in ascending order");
    }
    DUCT_TRY(ValidateToolStationGeometryInput(request.toolStation));

    DUCT_TRY_ASSIGN(auto contracts, ResolveWorkspaceGeometryContracts(request, uiScale));
    DUCT_TRY_ASSIGN(auto solvedTree, SolveWorkspaceProductTree(request, contracts));
    return BuildWorkspaceGeometry(request, contracts, std::move(solvedTree));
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

    const float hitOutset =
        (kDockTargetHitExtent - kDockTargetVisibleExtent) * geometry.uiScale.Value() * 0.5F;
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
        const auto visibleRect =
            usesLocalSlots ? ResolveLocalDockTargetRect(scope, placement, geometry.uiScale.Value())
                           : ResolveOuterDockTargetRect(scope, placement, geometry.uiScale.Value());
        const auto hitRect = ExpandRect(visibleRect, hitOutset);
        if (!RectContains(scope.rect, hitRect)) {
            return Result<std::vector<EditorWorkspaceDockTargetGeometry>>::Ok({});
        }
        resolvedTargets.push_back({
            .target = target,
            .visibleRect = visibleRect,
            .hitRect = hitRect,
        });
    }

    const float gapOutset = kDockTargetMinimumHitGap * geometry.uiScale.Value() * 0.5F;
    for (std::size_t first = 0; first < resolvedTargets.size(); ++first) {
        const auto expandedFirst = ExpandRect(resolvedTargets[first].hitRect, gapOutset);
        for (std::size_t second = first + 1; second < resolvedTargets.size(); ++second) {
            const auto expandedSecond = ExpandRect(resolvedTargets[second].hitRect, gapOutset);
            if (RectsOverlap(expandedFirst, expandedSecond)) {
                return Result<std::vector<EditorWorkspaceDockTargetGeometry>>::Ok({});
            }
        }
    }

    return Result<std::vector<EditorWorkspaceDockTargetGeometry>>::Ok(std::move(resolvedTargets));
}

auto ResolveBottomStripSpanTargets(const EditorWorkspaceGeometry& geometry,
                                   std::span<const EditorBottomStripSpan> policyApprovedSpans)
    -> Result<std::vector<EditorBottomStripSpanTargetGeometry>> {
    std::vector<EditorBottomStripSpanTargetGeometry> targets;
    if (policyApprovedSpans.empty() || !geometry.scopes.bottomStripSpanGrip.has_value()) {
        return Result<std::vector<EditorBottomStripSpanTargetGeometry>>::Ok(std::move(targets));
    }

    const float scale = geometry.uiScale.Value();
    const float visibleExtent = kDockTargetVisibleExtent * scale;
    const float hitExtent = kDockTargetHitExtent * scale;
    const float centerDistance = kDockTargetSlotCenterDistance * scale;
    const float targetGap = kBottomStripSpanTargetGap * scale;
    const auto& grip = *geometry.scopes.bottomStripSpanGrip;
    const float right = RectRight(grip);
    const float bottom = grip.y - targetGap;
    const float top = bottom - visibleExtent;
    const float firstCenter =
        right - visibleExtent * 0.5F -
        centerDistance * static_cast<float>(kEditorBottomStripSpans.size() - 1U);
    if (top < geometry.scopes.workspace.y ||
        firstCenter - hitExtent * 0.5F < geometry.scopes.workspace.x ||
        right > RectRight(geometry.scopes.workspace)) {
        return Result<std::vector<EditorBottomStripSpanTargetGeometry>>::Ok(std::move(targets));
    }

    targets.reserve(policyApprovedSpans.size());
    for (const auto span : policyApprovedSpans) {
        const auto slot = std::ranges::find(kEditorBottomStripSpans, span);
        if (slot == kEditorBottomStripSpans.end()) {
            return InvalidGeometry<std::vector<EditorBottomStripSpanTargetGeometry>>(
                "Bottom Strip span target is not one of the four product widths");
        }
        const auto index = static_cast<std::size_t>(slot - kEditorBottomStripSpans.begin());
        const float centerX = firstCenter + centerDistance * static_cast<float>(index);
        targets.push_back({
            .span = span,
            .visibleRect = {.x = centerX - visibleExtent * 0.5F,
                            .y = top,
                            .width = visibleExtent,
                            .height = visibleExtent},
            .hitRect = {.x = centerX - hitExtent * 0.5F,
                        .y = top - (hitExtent - visibleExtent) * 0.5F,
                        .width = hitExtent,
                        .height = hitExtent},
        });
    }
    return Result<std::vector<EditorBottomStripSpanTargetGeometry>>::Ok(std::move(targets));
}

auto ResolveWorkspaceSplitRatio(const EditorWorkspaceSplitRatioRequest& request) -> Result<float> {
    if (!std::isfinite(request.pointer.x) || !std::isfinite(request.pointer.y) ||
        !std::isfinite(request.geometry.splitterThickness) ||
        request.geometry.splitterThickness <= 0.0F || !SizeTierIsValid(request.sizeTier)) {
        return InvalidGeometry<float>(
            "Workspace split resize requires a finite pointer, positive splitter, and valid size "
            "tier");
    }
    DUCT_TRY_ASSIGN(auto node, ResolveNode(request.splitNode, request.layout.nodes.Nodes()));
    const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node.get().content);
    if (split == nullptr) {
        return InvalidGeometry<float>("Workspace split resize target must identify a binary split");
    }
    DUCT_TRY_ASSIGN(auto nodeGeometry,
                    ResolveNodeGeometry(request.geometry.tree.nodes, request.splitNode));
    DUCT_TRY_ASSIGN(auto firstContract, ResolveNodeSizeContract(request.geometry, split->first));
    DUCT_TRY_ASSIGN(auto secondContract, ResolveNodeSizeContract(request.geometry, split->second));

    const bool isLeftRight = split->axis == EditorWorkspaceSplitAxis::LeftRight;
    if (!isLeftRight && split->axis != EditorWorkspaceSplitAxis::TopBottom) {
        return InvalidGeometry<float>("Workspace split resize axis is invalid");
    }
    const auto& rect = nodeGeometry.get().rect;
    const float axisLength = isLeftRight ? rect.width : rect.height;
    const float availableLength = axisLength - request.geometry.splitterThickness;
    const auto& firstMinimum = MinimumExtent(firstContract.get(), request.sizeTier);
    const auto& secondMinimum = MinimumExtent(secondContract.get(), request.sizeTier);
    const float firstAxisMinimum = isLeftRight ? firstMinimum.width : firstMinimum.height;
    const float secondAxisMinimum = isLeftRight ? secondMinimum.width : secondMinimum.height;
    if (!RectHasPositiveSize(rect) || !std::isfinite(availableLength) || availableLength <= 0.0F ||
        availableLength < firstAxisMinimum + secondAxisMinimum) {
        return InvalidGeometry<float>("Workspace split resize cannot satisfy both child minimums");
    }

    const float pointerAxis = isLeftRight ? request.pointer.x : request.pointer.y;
    const float rectOrigin = isLeftRight ? rect.x : rect.y;
    const float requestedFirstLength =
        pointerAxis - rectOrigin - request.geometry.splitterThickness * 0.5F;
    const float firstLength =
        std::clamp(requestedFirstLength, firstAxisMinimum, availableLength - secondAxisMinimum);
    const float ratio = firstLength / availableLength;
    if (!std::isfinite(ratio) || ratio <= 0.0F || ratio >= 1.0F) {
        return InvalidGeometry<float>("Workspace split resize produced an invalid ratio");
    }
    return Result<float>::Ok(ratio);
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
    EditorWorkspaceLogicalRect targetRect;
    EditorWorkspaceSizeContract targetSize;
    switch (target.scope) {
    case DockTargetScopeKind::PaneLeaf: {
        DUCT_TRY_ASSIGN(auto targetGeometry,
                        ResolveNodeGeometry(request.geometry.tree.nodes, target.nodeId));
        DUCT_TRY_ASSIGN(auto targetContract,
                        ResolveNodeSizeContract(request.geometry, target.nodeId));
        targetRect = targetGeometry.get().rect;
        targetSize = targetContract.get();
        break;
    }
    case DockTargetScopeKind::Viewport:
        targetRect = request.geometry.scopes.viewport;
        targetSize = request.geometry.scopeSizeContracts.viewport;
        break;
    case DockTargetScopeKind::MainWorkArea:
        targetRect = request.geometry.scopes.mainWorkArea;
        targetSize = request.geometry.scopeSizeContracts.mainWorkArea;
        break;
    case DockTargetScopeKind::Workspace:
        targetRect = request.geometry.scopes.workspace;
        targetSize = request.geometry.scopeSizeContracts.workspace;
        break;
    }
    auto movingDescriptor = request.paneRegistry.Find(request.movingPane);
    if (movingDescriptor.IsErr()) {
        return Result<EditorWorkspaceDockSplit>::Err(std::move(movingDescriptor).TakeError());
    }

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

namespace {

[[nodiscard]] auto DockAxis(SceneDockPlacement placement) -> Result<EditorWorkspaceSplitAxis> {
    if (placement == SceneDockPlacement::Left || placement == SceneDockPlacement::Right) {
        return Result<EditorWorkspaceSplitAxis>::Ok(EditorWorkspaceSplitAxis::LeftRight);
    }
    if (placement == SceneDockPlacement::Top || placement == SceneDockPlacement::Bottom) {
        return Result<EditorWorkspaceSplitAxis>::Ok(EditorWorkspaceSplitAxis::TopBottom);
    }
    return InvalidGeometry<EditorWorkspaceSplitAxis>(
        "Equal pane split requires a directional dock placement");
}

[[nodiscard]] auto DockLeafPlacement(SceneDockPlacement placement)
    -> Result<EditorWorkspaceSplitPlacement> {
    if (placement == SceneDockPlacement::Left || placement == SceneDockPlacement::Top) {
        return Result<EditorWorkspaceSplitPlacement>::Ok(EditorWorkspaceSplitPlacement::Before);
    }
    if (placement == SceneDockPlacement::Right || placement == SceneDockPlacement::Bottom) {
        return Result<EditorWorkspaceSplitPlacement>::Ok(EditorWorkspaceSplitPlacement::After);
    }
    return InvalidGeometry<EditorWorkspaceSplitPlacement>(
        "Equal pane split requires a directional dock placement");
}

[[nodiscard]] auto FindGroupContainingPane(const EditorWorkspaceLayout& layout,
                                           const EditorPaneStableKey& pane)
    -> const EditorWorkspaceNode* {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node.content);
        if (group != nullptr && std::ranges::find(group->tabs, pane) != group->tabs.end()) {
            return &node;
        }
    }
    return nullptr;
}

[[nodiscard]] auto TileRemainsOccupied(EditorWorkspaceNodeId tile,
                                       EditorWorkspaceNodeId sourceGroup, bool sourceWillBeEmpty)
    -> bool {
    return tile != sourceGroup || !sourceWillBeEmpty;
}

[[nodiscard]] auto AxisMinimum(const EditorWorkspaceSizeContract& contract,
                               EditorWorkspaceSplitAxis axis,
                               EditorWorkspaceSizeTier sizeTier) noexcept -> float {
    const auto& minimum = MinimumExtent(contract, sizeTier);
    return axis == EditorWorkspaceSplitAxis::LeftRight ? minimum.width : minimum.height;
}

[[nodiscard]] auto AxisCrossMinimum(const EditorWorkspaceSizeContract& contract,
                                    EditorWorkspaceSplitAxis axis,
                                    EditorWorkspaceSizeTier sizeTier) noexcept -> float {
    const auto& minimum = MinimumExtent(contract, sizeTier);
    return axis == EditorWorkspaceSplitAxis::LeftRight ? minimum.height : minimum.width;
}

[[nodiscard]] auto AxisLength(const EditorWorkspaceLogicalRect& rect,
                              EditorWorkspaceSplitAxis axis) noexcept -> float {
    return axis == EditorWorkspaceSplitAxis::LeftRight ? rect.width : rect.height;
}

[[nodiscard]] auto AxisCrossLength(const EditorWorkspaceLogicalRect& rect,
                                   EditorWorkspaceSplitAxis axis) noexcept -> float {
    return axis == EditorWorkspaceSplitAxis::LeftRight ? rect.height : rect.width;
}

struct WorkspaceParentSplit {
    EditorWorkspaceNodeId id;
    const EditorWorkspaceBinarySplit* split = nullptr;
};

[[nodiscard]] auto FindParentSplit(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId node)
    -> std::optional<WorkspaceParentSplit> {
    for (const auto& candidate : layout.nodes.Nodes()) {
        const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&candidate.content);
        if (split != nullptr && (split->first == node || split->second == node)) {
            return WorkspaceParentSplit{.id = candidate.id, .split = split};
        }
    }
    return std::nullopt;
}

void CollectSameAxisTiles(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId node,
                          EditorWorkspaceSplitAxis axis,
                          std::vector<EditorWorkspaceNodeId>& tiles) {
    auto resolved = ResolveNode(node, layout.nodes.Nodes());
    if (resolved.IsErr()) {
        return;
    }
    const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&resolved.Unwrap().get().content);
    if (split != nullptr && split->axis == axis) {
        CollectSameAxisTiles(layout, split->first, axis, tiles);
        CollectSameAxisTiles(layout, split->second, axis, tiles);
        return;
    }
    tiles.push_back(node);
}

void CollectSameAxisSplits(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId node,
                           EditorWorkspaceSplitAxis axis,
                           std::vector<EditorWorkspaceNodeId>& splits) {
    auto resolved = ResolveNode(node, layout.nodes.Nodes());
    if (resolved.IsErr()) {
        return;
    }
    const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&resolved.Unwrap().get().content);
    if (split == nullptr || split->axis != axis) {
        return;
    }
    splits.push_back(node);
    CollectSameAxisSplits(layout, split->first, axis, splits);
    CollectSameAxisSplits(layout, split->second, axis, splits);
}

} // namespace

auto ResolveWorkspaceEqualPaneSplit(const EditorWorkspaceLayout& layout,
                                    const EditorWorkspaceGeometry& geometry,
                                    const FrozenEditorPaneRegistry& paneRegistry,
                                    const EditorPaneStableKey& movingPane,
                                    EditorWorkspaceNodeId targetGroup, SceneDockPlacement placement,
                                    bool moveEntireSourceGroup)
    -> Result<EditorWorkspaceEqualPaneSplit> {
    DUCT_TRY_ASSIGN(const auto axis, DockAxis(placement));
    DUCT_TRY_ASSIGN(const auto leafPlacement, DockLeafPlacement(placement));
    auto movingDescriptor = paneRegistry.Find(movingPane);
    if (movingDescriptor.IsErr()) {
        return Result<EditorWorkspaceEqualPaneSplit>::Err(std::move(movingDescriptor).TakeError());
    }
    const auto* sourceNode = FindGroupContainingPane(layout, movingPane);
    if (sourceNode == nullptr) {
        return InvalidGeometry<EditorWorkspaceEqualPaneSplit>(
            "Equal pane split requires the moving pane to belong to a group");
    }
    const auto* sourceGroup = std::get_if<EditorWorkspacePaneGroup>(&sourceNode->content);
    if (sourceGroup == nullptr) {
        return InvalidGeometry<EditorWorkspaceEqualPaneSplit>(
            "Equal pane split source must be a pane group");
    }
    const bool sourceWillBeEmpty = moveEntireSourceGroup || sourceGroup->tabs.size() == 1U;

    DUCT_TRY_ASSIGN(auto pair, FindSameAxisTilePair(layout, targetGroup, axis));
    const bool insertsIntoExistingRun =
        pair.has_value() && TileRemainsOccupied(pair->leading, sourceNode->id, sourceWillBeEmpty) &&
        TileRemainsOccupied(pair->trailing, sourceNode->id, sourceWillBeEmpty);

    EditorWorkspaceEqualPaneSplit plan{
        .axis = axis,
        .insertsIntoExistingRun = insertsIntoExistingRun,
        .leafPlacement = leafPlacement,
        .leafTarget = targetGroup,
    };

    const auto movingContract =
        ScaleSizeContract(movingDescriptor.Unwrap().get().sizeContract, geometry.uiScale.Value());
    float movingMin = AxisMinimum(movingContract, axis, geometry.sizeTier);
    float movingCross = AxisCrossMinimum(movingContract, axis, geometry.sizeTier);
    if (moveEntireSourceGroup) {
        for (const auto& pane : sourceGroup->tabs) {
            auto descriptor = paneRegistry.Find(pane);
            if (descriptor.IsErr()) {
                return Result<EditorWorkspaceEqualPaneSplit>::Err(
                    std::move(descriptor).TakeError());
            }
            const auto paneContract =
                ScaleSizeContract(descriptor.Unwrap().get().sizeContract, geometry.uiScale.Value());
            movingMin = std::max(movingMin, AxisMinimum(paneContract, axis, geometry.sizeTier));
            movingCross =
                std::max(movingCross, AxisCrossMinimum(paneContract, axis, geometry.sizeTier));
        }
    }

    if (!insertsIntoExistingRun) {
        DUCT_TRY_ASSIGN(auto targetGeometry, ResolveNodeGeometry(geometry.tree.nodes, targetGroup));
        DUCT_TRY_ASSIGN(auto targetContract, ResolveNodeSizeContract(geometry, targetGroup));
        const auto& targetRect = targetGeometry.get().rect;
        const float available = AxisLength(targetRect, axis) - geometry.splitterThickness;
        const float targetMin = AxisMinimum(targetContract.get(), axis, geometry.sizeTier);
        const float targetCross = AxisCrossMinimum(targetContract.get(), axis, geometry.sizeTier);
        if (!std::isfinite(available) || available <= 0.0F ||
            available < 2.0F * std::max(movingMin, targetMin) ||
            AxisCrossLength(targetRect, axis) < std::max(movingCross, targetCross)) {
            return InvalidGeometry<EditorWorkspaceEqualPaneSplit>(
                "Equal pane split cannot satisfy the active size minimums");
        }
        plan.firstChildRatio = 0.5F;
        return Result<EditorWorkspaceEqualPaneSplit>::Ok(plan);
    }

    plan.leadingTile = pair->leading;
    plan.trailingTile = pair->trailing;
    if (targetGroup == pair->leading) {
        plan.runSlot =
            (placement == SceneDockPlacement::Left || placement == SceneDockPlacement::Top)
                ? EditorWorkspaceSameAxisRunSlot::Leading
                : EditorWorkspaceSameAxisRunSlot::Middle;
    } else if (targetGroup == pair->trailing) {
        plan.runSlot =
            (placement == SceneDockPlacement::Left || placement == SceneDockPlacement::Top)
                ? EditorWorkspaceSameAxisRunSlot::Middle
                : EditorWorkspaceSameAxisRunSlot::Trailing;
    } else {
        return InvalidGeometry<EditorWorkspaceEqualPaneSplit>(
            "Equal pane split run insertion must hit a tile of the aligned run");
    }

    DUCT_TRY_ASSIGN(auto runGeometry, ResolveNodeGeometry(geometry.tree.nodes, pair->split));
    DUCT_TRY_ASSIGN(auto leadingContract, ResolveNodeSizeContract(geometry, pair->leading));
    DUCT_TRY_ASSIGN(auto trailingContract, ResolveNodeSizeContract(geometry, pair->trailing));
    const auto& runRect = runGeometry.get().rect;
    const float splitter = geometry.splitterThickness;
    const float axisLength = AxisLength(runRect, axis);
    const float availableThree = axisLength - 2.0F * splitter;
    const float region = availableThree / 3.0F;
    const float leadingMin = AxisMinimum(leadingContract.get(), axis, geometry.sizeTier);
    const float trailingMin = AxisMinimum(trailingContract.get(), axis, geometry.sizeTier);
    const float leadingCross = AxisCrossMinimum(leadingContract.get(), axis, geometry.sizeTier);
    const float trailingCross = AxisCrossMinimum(trailingContract.get(), axis, geometry.sizeTier);
    if (!std::isfinite(availableThree) || availableThree <= 0.0F || !std::isfinite(region) ||
        region < std::max({movingMin, leadingMin, trailingMin}) ||
        AxisCrossLength(runRect, axis) < std::max({movingCross, leadingCross, trailingCross})) {
        return InvalidGeometry<EditorWorkspaceEqualPaneSplit>(
            "Equal three-region split cannot satisfy the active size minimums");
    }
    const float parentAvailable = axisLength - splitter;
    plan.firstChildRatio = region / parentAvailable;
    plan.nestedChildRatio = 0.5F;
    if (!std::isfinite(plan.firstChildRatio) || plan.firstChildRatio <= 0.0F ||
        plan.firstChildRatio >= 1.0F) {
        return InvalidGeometry<EditorWorkspaceEqualPaneSplit>(
            "Equal three-region split produced an invalid parent ratio");
    }
    return Result<EditorWorkspaceEqualPaneSplit>::Ok(plan);
}

auto ResolveWorkspaceDockPreviewGeometry(const EditorWorkspaceLayout& candidate,
                                         const EditorWorkspaceGeometry& candidateGeometry,
                                         EditorWorkspaceNodeId incomingGroup)
    -> Result<EditorWorkspaceDockPreviewGeometry> {
    DUCT_TRY_ASSIGN(auto incomingGeometry,
                    ResolveNodeGeometry(candidateGeometry.tree.nodes, incomingGroup));
    if (!RectHasPositiveSize(incomingGeometry.get().rect)) {
        return InvalidGeometry<EditorWorkspaceDockPreviewGeometry>(
            "Dock preview requires a finite positive incoming rectangle");
    }

    EditorWorkspaceNodeId runRoot = incomingGroup;
    std::optional<EditorWorkspaceSplitAxis> runAxis;
    while (true) {
        const auto parent = FindParentSplit(candidate, runRoot);
        if (!parent.has_value()) {
            break;
        }
        if (!runAxis.has_value()) {
            runAxis = parent->split->axis;
        } else if (parent->split->axis != *runAxis) {
            break;
        }
        runRoot = parent->id;
    }

    EditorWorkspaceDockPreviewGeometry preview{
        .affectedRect = incomingGeometry.get().rect,
        .incomingRect = incomingGeometry.get().rect,
    };
    if (!runAxis.has_value() || runRoot == incomingGroup) {
        return Result<EditorWorkspaceDockPreviewGeometry>::Ok(std::move(preview));
    }

    DUCT_TRY_ASSIGN(auto affectedGeometry,
                    ResolveNodeGeometry(candidateGeometry.tree.nodes, runRoot));
    if (!RectHasPositiveSize(affectedGeometry.get().rect)) {
        return InvalidGeometry<EditorWorkspaceDockPreviewGeometry>(
            "Dock preview requires a finite positive affected rectangle");
    }
    preview.affectedRect = affectedGeometry.get().rect;
    preview.splitterAxis = runAxis;

    std::vector<EditorWorkspaceNodeId> tiles;
    CollectSameAxisTiles(candidate, runRoot, *runAxis, tiles);
    for (const auto tile : tiles) {
        if (tile == incomingGroup) {
            continue;
        }
        DUCT_TRY_ASSIGN(auto tileGeometry, ResolveNodeGeometry(candidateGeometry.tree.nodes, tile));
        if (!RectHasPositiveSize(tileGeometry.get().rect)) {
            return InvalidGeometry<EditorWorkspaceDockPreviewGeometry>(
                "Dock preview requires finite positive neighbor rectangles");
        }
        preview.neighborRects.push_back(tileGeometry.get().rect);
    }

    std::vector<EditorWorkspaceNodeId> splits;
    CollectSameAxisSplits(candidate, runRoot, *runAxis, splits);
    for (const auto splitId : splits) {
        const auto found = std::ranges::find(candidateGeometry.tree.splitters, splitId,
                                             &EditorWorkspaceSplitterGeometry::splitNodeId);
        if (found == candidateGeometry.tree.splitters.end() || !RectIsFinite(found->rect)) {
            return InvalidGeometry<EditorWorkspaceDockPreviewGeometry>(
                "Dock preview requires solved splitter rectangles for the aligned run");
        }
        preview.splitterRects.push_back(found->rect);
    }
    return Result<EditorWorkspaceDockPreviewGeometry>::Ok(std::move(preview));
}

} // namespace duct::editor
