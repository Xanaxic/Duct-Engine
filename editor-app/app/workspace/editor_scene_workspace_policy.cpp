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

[[nodiscard]] auto PolicyError(std::string message) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto DockPolicyError(std::string message) -> Result<SceneDockAvailability> {
    return Result<SceneDockAvailability>::Err(ErrorCode::InvalidData, std::move(message),
                                              ErrorSubsystem::Editor);
}

[[nodiscard]] auto FindNode(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId id)
    -> const EditorWorkspaceNode* {
    const auto found = std::ranges::find(layout.nodes.Nodes(), id, &EditorWorkspaceNode::id);
    return found == layout.nodes.Nodes().end() ? nullptr : &*found;
}

[[nodiscard]] constexpr auto HasCapability(EditorPaneCapabilities capabilities,
                                           EditorPaneCapabilities required) noexcept -> bool {
    return (static_cast<std::uint8_t>(capabilities) & static_cast<std::uint8_t>(required)) ==
           static_cast<std::uint8_t>(required);
}

[[nodiscard]] auto ValidateSplitDepth(const EditorWorkspaceLayout& layout,
                                      EditorWorkspaceNodeId nodeId, std::size_t ancestorSplitCount)
    -> Result<void> {
    const auto* node = FindNode(layout, nodeId);
    if (node == nullptr) {
        return PolicyError("Scene workspace split depth found an unknown node");
    }
    const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node->content);
    if (split == nullptr) {
        return Result<void>::Ok();
    }
    if (ancestorSplitCount >= kMaximumSceneWorkspaceSplitDepth) {
        return PolicyError("Scene workspace tree exceeds the split depth limit");
    }
    DUCT_TRY(ValidateSplitDepth(layout, split->first, ancestorSplitCount + 1U));
    return ValidateSplitDepth(layout, split->second, ancestorSplitCount + 1U);
}

[[nodiscard]] auto ResolveCategory(std::span<const EditorPaneStableKey> panes,
                                   const FrozenEditorPaneRegistry& paneRegistry)
    -> Result<EditorPaneCategory> {
    if (panes.empty()) {
        return Result<EditorPaneCategory>::Err(ErrorCode::InvalidData,
                                               "Scene dock proposal requires at least one pane",
                                               ErrorSubsystem::Editor);
    }
    std::optional<EditorPaneCategory> category;
    for (const auto& pane : panes) {
        DUCT_TRY_ASSIGN(auto descriptor, paneRegistry.Find(pane));
        if (!category.has_value()) {
            category = descriptor.get().category;
        } else if (*category != descriptor.get().category) {
            return Result<EditorPaneCategory>::Err(ErrorCode::InvalidData,
                                                   "Scene dock proposal cannot mix pane categories",
                                                   ErrorSubsystem::Editor);
        }
    }
    return Result<EditorPaneCategory>::Ok(*category);
}

[[nodiscard]] auto HasRequiredCapability(std::span<const EditorPaneStableKey> panes,
                                         const FrozenEditorPaneRegistry& paneRegistry,
                                         EditorPaneCapabilities required) -> Result<bool> {
    for (const auto& pane : panes) {
        DUCT_TRY_ASSIGN(auto descriptor, paneRegistry.Find(pane));
        if (!HasCapability(descriptor.get().capabilities, required)) {
            return Result<bool>::Ok(false);
        }
    }
    return Result<bool>::Ok(true);
}

[[nodiscard]] auto ValidateShellTree(const EditorWorkspaceLayout& layout,
                                     EditorWorkspaceNodeId root,
                                     std::optional<EditorPaneCategory> requiredCategory,
                                     const FrozenEditorPaneRegistry& paneRegistry) -> Result<void> {
    std::vector<EditorWorkspaceNodeId> pending{root};
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        const auto* node = FindNode(layout, current);
        if (node == nullptr) {
            return PolicyError("Scene workspace container references an unknown node");
        }
        if (std::holds_alternative<EditorWorkspaceViewportLeaf>(node->content)) {
            return PolicyError("Scene workspace non-main container cannot contain the viewport");
        }
        if (const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node->content)) {
            for (const auto& pane : group->tabs) {
                DUCT_TRY_ASSIGN(auto descriptor, paneRegistry.Find(pane));
                if (requiredCategory.has_value() &&
                    descriptor.get().category != *requiredCategory) {
                    return PolicyError("Scene workspace Bottom Strip only accepts Utility panes");
                }
            }
            continue;
        }
        const auto& split = std::get<EditorWorkspaceBinarySplit>(node->content);
        pending.push_back(split.second);
        pending.push_back(split.first);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ViewportHasOwnedBottom(const EditorWorkspaceLayout& layout,
                                          EditorWorkspaceNodeId viewportLeaf) -> bool {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node.content);
        if (split == nullptr || split->axis != EditorWorkspaceSplitAxis::TopBottom) {
            continue;
        }
        auto containsViewport =
            EditorWorkspaceSubtreeContainsNode(layout, split->first, viewportLeaf);
        if (containsViewport.IsOk() && containsViewport.Unwrap()) {
            return true;
        }
    }
    return false;
}

} // namespace

auto ValidateSceneWorkspacePolicy(const EditorWorkspaceLayout& candidate,
                                  const SceneWorkspaceAnchors& anchors,
                                  const FrozenEditorPaneRegistry& paneRegistry) -> Result<void> {
    if (!std::isfinite(anchors.leftSideRememberedWidth) ||
        anchors.leftSideRememberedWidth <= 0.0F ||
        !std::isfinite(anchors.rightSideRememberedWidth) ||
        anchors.rightSideRememberedWidth <= 0.0F) {
        return PolicyError("Scene workspace side widths must be positive");
    }
    if (!IsBottomStripCoverage(anchors.bottomStrip.coverage) ||
        !std::isfinite(anchors.bottomStrip.rememberedHeight) ||
        anchors.bottomStrip.rememberedHeight <= 0.0F) {
        return PolicyError("Scene workspace Bottom Strip state is invalid");
    }

    const auto roots = SceneWorkspaceProductRoots(anchors);
    DUCT_TRY(ValidateEditorWorkspaceLayout(candidate, roots, paneRegistry));
    const auto* viewport = FindNode(candidate, anchors.viewportLeaf);
    if (viewport == nullptr ||
        !std::holds_alternative<EditorWorkspaceViewportLeaf>(viewport->content)) {
        return PolicyError("Scene workspace viewport anchor must identify the viewport leaf");
    }
    DUCT_TRY_ASSIGN(const auto viewportInMain,
                    EditorWorkspaceSubtreeContainsNode(candidate, anchors.mainWorkAreaRoot,
                                                       anchors.viewportLeaf));
    if (!viewportInMain) {
        return PolicyError("Scene workspace main work area must contain the viewport leaf");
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
        DUCT_TRY(ValidateShellTree(candidate, *anchors.bottomStrip.root,
                                   EditorPaneCategory::Utility, paneRegistry));
    }
    return Result<void>::Ok();
}

auto EvaluateSceneDockPolicy(const EditorWorkspaceLayout& candidate,
                             const SceneWorkspaceAnchors& anchors,
                             const FrozenEditorPaneRegistry& paneRegistry,
                             const SceneDockPolicyProposal& proposal)
    -> Result<SceneDockAvailability> {
    DUCT_TRY(ValidateSceneWorkspacePolicy(candidate, anchors, paneRegistry));

    if (const auto* edgeTarget = std::get_if<SceneDockEdgeTarget>(&proposal.target)) {
        if (!IsDockScope(edgeTarget->scope) || !IsDockEdge(edgeTarget->edge)) {
            return DockPolicyError("Workspace edge target is invalid");
        }
        DUCT_TRY_ASSIGN(auto movingCategory, ResolveCategory(proposal.movingPanes, paneRegistry));
        DUCT_TRY_ASSIGN(const bool canSplit,
                        HasRequiredCapability(proposal.movingPanes, paneRegistry,
                                              EditorPaneCapabilities::Split));
        if (!canSplit) {
            return Result<SceneDockAvailability>::Ok(SceneDockAvailability::Unavailable);
        }
        if (movingCategory != EditorPaneCategory::Panel &&
            movingCategory != EditorPaneCategory::Utility) {
            return Result<SceneDockAvailability>::Ok(SceneDockAvailability::Unavailable);
        }
        if (edgeTarget->scope == SceneDockScope::Outer &&
            edgeTarget->edge == SceneDockEdge::Bottom &&
            movingCategory != EditorPaneCategory::Utility) {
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
        return DockPolicyError("Scene dock policy does not accept this target");
    }
    EditorPaneCapabilities required = EditorPaneCapabilities::Split;
    if (paneTarget->placement == SceneDockPlacement::Tab) {
        required = EditorPaneCapabilities::Tab;
    } else if (paneTarget->placement != SceneDockPlacement::Left &&
               paneTarget->placement != SceneDockPlacement::Right &&
               paneTarget->placement != SceneDockPlacement::Top &&
               paneTarget->placement != SceneDockPlacement::Bottom) {
        return DockPolicyError("Scene dock pane target has an unknown placement");
    }

    const auto* node = FindNode(candidate, paneTarget->paneGroup);
    const auto* targetGroup =
        node == nullptr ? nullptr : std::get_if<EditorWorkspacePaneGroup>(&node->content);
    if (targetGroup == nullptr) {
        return DockPolicyError("Scene dock pane target must identify a pane group");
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
                        EditorWorkspaceSubtreeContainsNode(candidate, *anchors.bottomStrip.root,
                                                           paneTarget->paneGroup));
        if (targetInBottom) {
            return Result<SceneDockAvailability>::Ok(SceneDockAvailability::Unavailable);
        }
    }
    return Result<SceneDockAvailability>::Ok(SceneDockAvailability::Available);
}

} // namespace duct::editor
