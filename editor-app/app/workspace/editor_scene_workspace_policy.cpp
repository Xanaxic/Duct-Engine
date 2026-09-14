#include "editor_scene_workspace_policy.h"

#include "editor_workspace_layout_ops.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

constexpr std::size_t kMaximumSceneWorkspaceSplitDepth = 24U;

[[nodiscard]] constexpr auto HasCapability(PaneCapabilities capabilities,
                                           PaneCapabilities required) noexcept -> bool {
    return (static_cast<std::uint8_t>(capabilities) & static_cast<std::uint8_t>(required)) ==
           static_cast<std::uint8_t>(required);
}

[[nodiscard]] auto ValidateSplitDepth(const workspace::Layout& layout, workspace::NodeId nodeId,
                                      std::size_t ancestorSplitCount) -> Result<void> {
    const auto* node = workspace::FindNode(layout, nodeId);
    if (node == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene workspace split depth found an unknown node",
                                 ErrorSubsystem::Editor);
    }
    const auto* split = std::get_if<workspace::BinarySplit>(&node->content);
    if (split == nullptr) {
        return Result<void>::Ok();
    }
    if (ancestorSplitCount >= kMaximumSceneWorkspaceSplitDepth) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene workspace tree exceeds the split depth limit",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateSplitDepth(layout, split->first, ancestorSplitCount + 1U));
    return ValidateSplitDepth(layout, split->second, ancestorSplitCount + 1U);
}

[[nodiscard]] auto ResolveCategory(std::span<const PaneStableKey> panes,
                                   const FrozenPaneRegistry& paneRegistry) -> Result<PaneCategory> {
    if (panes.empty()) {
        return Result<PaneCategory>::Err(ErrorCode::InvalidData,
                                         "Scene dock proposal requires at least one pane",
                                         ErrorSubsystem::Editor);
    }
    std::optional<PaneCategory> category;
    for (const auto& pane : panes) {
        DUCT_TRY_ASSIGN(auto descriptor, paneRegistry.Find(pane));
        if (!category.has_value()) {
            category = descriptor.get().category;
        } else if (*category != descriptor.get().category) {
            return Result<PaneCategory>::Err(ErrorCode::InvalidData,
                                             "Scene dock proposal cannot mix pane categories",
                                             ErrorSubsystem::Editor);
        }
    }
    return Result<PaneCategory>::Ok(*category);
}

[[nodiscard]] auto HasRequiredCapability(std::span<const PaneStableKey> panes,
                                         const FrozenPaneRegistry& paneRegistry,
                                         PaneCapabilities required) -> Result<bool> {
    for (const auto& pane : panes) {
        DUCT_TRY_ASSIGN(auto descriptor, paneRegistry.Find(pane));
        if (!HasCapability(descriptor.get().capabilities, required)) {
            return Result<bool>::Ok(false);
        }
    }
    return Result<bool>::Ok(true);
}

[[nodiscard]] auto ValidateShellTree(const workspace::Layout& layout, workspace::NodeId root,
                                     std::optional<PaneCategory> requiredCategory,
                                     const FrozenPaneRegistry& paneRegistry) -> Result<void> {
    std::vector<workspace::NodeId> pending{root};
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        const auto* node = workspace::FindNode(layout, current);
        if (node == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene workspace container references an unknown node",
                                     ErrorSubsystem::Editor);
        }
        if (std::holds_alternative<workspace::ViewportLeaf>(node->content)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Scene workspace non-main container cannot contain the viewport",
                ErrorSubsystem::Editor);
        }
        if (const auto* group = std::get_if<workspace::PaneGroup>(&node->content)) {
            for (const auto& pane : group->tabs) {
                DUCT_TRY_ASSIGN(auto descriptor, paneRegistry.Find(pane));
                if (requiredCategory.has_value() &&
                    descriptor.get().category != *requiredCategory) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Scene workspace Bottom Strip only accepts Utility panes",
                        ErrorSubsystem::Editor);
                }
            }
            continue;
        }
        const auto& split = std::get<workspace::BinarySplit>(node->content);
        pending.push_back(split.second);
        pending.push_back(split.first);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ViewportHasOwnedBottom(const workspace::Layout& layout,
                                          workspace::NodeId viewportLeaf) -> bool {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* split = std::get_if<workspace::BinarySplit>(&node.content);
        if (split == nullptr || split->axis != workspace::SplitAxis::TopBottom) {
            continue;
        }
        auto containsViewport = workspace::SubtreeContainsNode(layout, split->first, viewportLeaf);
        if (containsViewport.IsOk() && containsViewport.Unwrap()) {
            return true;
        }
    }
    return false;
}

} // namespace

auto ValidateSceneWorkspacePolicy(const workspace::Layout& candidate,
                                  const SceneWorkspaceAnchors& anchors,
                                  const FrozenPaneRegistry& paneRegistry) -> Result<void> {
    if (!std::isfinite(anchors.leftSideRememberedWidth) ||
        anchors.leftSideRememberedWidth <= 0.0F ||
        !std::isfinite(anchors.rightSideRememberedWidth) ||
        anchors.rightSideRememberedWidth <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene workspace side widths must be positive",
                                 ErrorSubsystem::Editor);
    }
    if (!IsBottomStripCoverage(anchors.bottomStrip.coverage) ||
        !std::isfinite(anchors.bottomStrip.rememberedHeight) ||
        anchors.bottomStrip.rememberedHeight <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene workspace Bottom Strip state is invalid",
                                 ErrorSubsystem::Editor);
    }

    const auto roots = SceneWorkspaceProductRoots(anchors);
    DUCT_TRY(workspace::ValidateLayout(candidate, roots, paneRegistry));
    const auto* viewport = workspace::FindNode(candidate, anchors.viewportLeaf);
    if (viewport == nullptr ||
        !std::holds_alternative<workspace::ViewportLeaf>(viewport->content)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene workspace viewport anchor must identify the viewport leaf",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(
        const auto viewportInMain,
        workspace::SubtreeContainsNode(candidate, anchors.mainWorkAreaRoot, anchors.viewportLeaf));
    if (!viewportInMain) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene workspace main work area must contain the viewport leaf",
                                 ErrorSubsystem::Editor);
    }

    for (const auto root : roots) {
        DUCT_TRY(ValidateSplitDepth(candidate, root, 0U));
    }
    for (const auto& floating : candidate.floatingRoots) {
        DUCT_TRY(ValidateSplitDepth(candidate, floating.root, 0U));
    }
    if (anchors.leftSideRoot.has_value()) {
        DUCT_TRY(ValidateShellTree(candidate, *anchors.leftSideRoot, std::nullopt, paneRegistry));
    }
    if (anchors.rightSideRoot.has_value()) {
        DUCT_TRY(ValidateShellTree(candidate, *anchors.rightSideRoot, std::nullopt, paneRegistry));
    }
    if (anchors.bottomStrip.root.has_value()) {
        DUCT_TRY(ValidateShellTree(candidate, *anchors.bottomStrip.root, PaneCategory::Utility,
                                   paneRegistry));
    }
    return Result<void>::Ok();
}

auto EvaluateSceneDockPolicy(const workspace::Layout& candidate,
                             const SceneWorkspaceAnchors& anchors,
                             const FrozenPaneRegistry& paneRegistry,
                             const SceneDockPolicyProposal& proposal)
    -> Result<SceneDockAvailability> {
    DUCT_TRY(ValidateSceneWorkspacePolicy(candidate, anchors, paneRegistry));

    if (const auto* edgeTarget = std::get_if<SceneDockEdgeTarget>(&proposal.target)) {
        if (!IsDockScope(edgeTarget->scope) || !IsDockEdge(edgeTarget->edge)) {
            return Result<SceneDockAvailability>::Err(
                ErrorCode::InvalidData, "Workspace edge target is invalid", ErrorSubsystem::Editor);
        }
        DUCT_TRY_ASSIGN(auto movingCategory, ResolveCategory(proposal.movingPanes, paneRegistry));
        DUCT_TRY_ASSIGN(
            const bool canSplit,
            HasRequiredCapability(proposal.movingPanes, paneRegistry, PaneCapabilities::Split));
        if (!canSplit) {
            return Result<SceneDockAvailability>::Ok(SceneDockAvailability::Unavailable);
        }
        if (movingCategory != PaneCategory::Panel && movingCategory != PaneCategory::Utility) {
            return Result<SceneDockAvailability>::Ok(SceneDockAvailability::Unavailable);
        }
        if (edgeTarget->scope == SceneDockScope::Outer &&
            edgeTarget->edge == SceneDockEdge::Bottom && movingCategory != PaneCategory::Utility) {
            return Result<SceneDockAvailability>::Ok(SceneDockAvailability::Unavailable);
        }
        if (edgeTarget->scope == SceneDockScope::Local &&
            edgeTarget->edge == SceneDockEdge::Bottom &&
            ViewportHasOwnedBottom(candidate, anchors.viewportLeaf)) {
            return Result<SceneDockAvailability>::Ok(SceneDockAvailability::Unavailable);
        }
        return Result<SceneDockAvailability>::Ok(SceneDockAvailability::Available);
    }

    const auto* paneTarget = std::get_if<SceneDockPaneTarget>(&proposal.target);
    if (paneTarget == nullptr) {
        return Result<SceneDockAvailability>::Err(ErrorCode::InvalidData,
                                                  "Scene dock policy does not accept this target",
                                                  ErrorSubsystem::Editor);
    }
    PaneCapabilities required = PaneCapabilities::Split;
    if (paneTarget->placement == SceneDockPlacement::Tab) {
        required = PaneCapabilities::Tab;
    } else if (paneTarget->placement != SceneDockPlacement::Left &&
               paneTarget->placement != SceneDockPlacement::Right &&
               paneTarget->placement != SceneDockPlacement::Top &&
               paneTarget->placement != SceneDockPlacement::Bottom) {
        return Result<SceneDockAvailability>::Err(ErrorCode::InvalidData,
                                                  "Scene dock pane target has an unknown placement",
                                                  ErrorSubsystem::Editor);
    }

    const auto* node = workspace::FindNode(candidate, paneTarget->paneGroup);
    const auto* targetGroup =
        node == nullptr ? nullptr : std::get_if<workspace::PaneGroup>(&node->content);
    if (targetGroup == nullptr) {
        return Result<SceneDockAvailability>::Err(
            ErrorCode::InvalidData, "Scene dock pane target must identify a pane group",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto movingCategory, ResolveCategory(proposal.movingPanes, paneRegistry));
    DUCT_TRY_ASSIGN(auto targetCategory, ResolveCategory(targetGroup->tabs, paneRegistry));
    DUCT_TRY_ASSIGN(const bool movingSupportsTarget,
                    HasRequiredCapability(proposal.movingPanes, paneRegistry, required));
    DUCT_TRY_ASSIGN(const bool targetSupportsTarget,
                    HasRequiredCapability(targetGroup->tabs, paneRegistry, required));
    if (!movingSupportsTarget || !targetSupportsTarget) {
        return Result<SceneDockAvailability>::Ok(SceneDockAvailability::Unavailable);
    }
    if (movingCategory != targetCategory) {
        return Result<SceneDockAvailability>::Ok(SceneDockAvailability::Unavailable);
    }
    if (anchors.bottomStrip.root.has_value() && anchors.bottomStrip.collapsed &&
        paneTarget->placement != SceneDockPlacement::Tab) {
        DUCT_TRY_ASSIGN(const auto targetInBottom,
                        workspace::SubtreeContainsNode(candidate, *anchors.bottomStrip.root,
                                                       paneTarget->paneGroup));
        if (targetInBottom) {
            return Result<SceneDockAvailability>::Ok(SceneDockAvailability::Unavailable);
        }
    }
    return Result<SceneDockAvailability>::Ok(SceneDockAvailability::Available);
}

} // namespace duct::editor
