#include "editor_scene_workspace_policy.h"

#include "editor_workspace_layout_ops.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

constexpr std::size_t kMaximumSceneWorkspaceSplitDepth = 8U;

enum class HorizontalEdge : std::uint8_t {
    Leading,
    Trailing,
};

struct BottomStripAttachment {
    EditorWorkspaceNodeId parent;
    EditorWorkspaceNodeId upperContent;
};

[[nodiscard]] auto PolicyError(std::string message) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto FindNode(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId nodeId)
    -> const EditorWorkspaceNode* {
    const auto found = std::ranges::find(layout.nodes.Nodes(), nodeId, &EditorWorkspaceNode::id);
    return found == layout.nodes.Nodes().end() ? nullptr : &*found;
}

[[nodiscard]] auto ResolveBottomStripAttachment(const EditorWorkspaceLayout& layout,
                                                EditorWorkspaceNodeId bottomStripRoot)
    -> Result<BottomStripAttachment> {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node.content);
        if (split == nullptr || split->second != bottomStripRoot) {
            continue;
        }
        if (split->axis != EditorWorkspaceSplitAxis::TopBottom) {
            return Result<BottomStripAttachment>::Err(
                ErrorCode::InvalidData, "Bottom Strip requires a TopBottom attachment",
                ErrorSubsystem::Editor);
        }
        return Result<BottomStripAttachment>::Ok({
            .parent = node.id,
            .upperContent = split->first,
        });
    }
    return Result<BottomStripAttachment>::Err(ErrorCode::InvalidData,
                                              "Bottom Strip requires a direct attachment",
                                              ErrorSubsystem::Editor);
}

[[nodiscard]] auto VirtualSubtreeContainsViewport(const EditorWorkspaceLayout& layout,
                                                  EditorWorkspaceNodeId subtreeRoot,
                                                  EditorWorkspaceNodeId viewport,
                                                  const BottomStripAttachment& bottomStrip)
    -> Result<bool> {
    if (subtreeRoot == bottomStrip.parent) {
        subtreeRoot = bottomStrip.upperContent;
    }
    if (subtreeRoot == viewport) {
        return Result<bool>::Ok(true);
    }
    const auto* node = FindNode(layout, subtreeRoot);
    const auto* split =
        node == nullptr ? nullptr : std::get_if<EditorWorkspaceBinarySplit>(&node->content);
    if (split == nullptr) {
        return Result<bool>::Ok(false);
    }
    DUCT_TRY_ASSIGN(const auto inFirst,
                    VirtualSubtreeContainsViewport(layout, split->first, viewport, bottomStrip));
    if (inFirst) {
        return Result<bool>::Ok(true);
    }
    return VirtualSubtreeContainsViewport(layout, split->second, viewport, bottomStrip);
}

[[nodiscard]] auto VirtualViewportTouchesHorizontalEdge(const EditorWorkspaceLayout& layout,
                                                        EditorWorkspaceNodeId subtreeRoot,
                                                        EditorWorkspaceNodeId viewport,
                                                        const BottomStripAttachment& bottomStrip,
                                                        HorizontalEdge edge) -> Result<bool> {
    if (subtreeRoot == bottomStrip.parent) {
        subtreeRoot = bottomStrip.upperContent;
    }
    if (subtreeRoot == viewport) {
        return Result<bool>::Ok(true);
    }
    const auto* node = FindNode(layout, subtreeRoot);
    const auto* split =
        node == nullptr ? nullptr : std::get_if<EditorWorkspaceBinarySplit>(&node->content);
    if (split == nullptr) {
        return Result<bool>::Ok(false);
    }

    if (split->axis == EditorWorkspaceSplitAxis::TopBottom) {
        DUCT_TRY_ASSIGN(const auto inFirst, VirtualSubtreeContainsViewport(layout, split->first,
                                                                           viewport, bottomStrip));
        const auto viewportChild = inFirst ? split->first : split->second;
        return VirtualViewportTouchesHorizontalEdge(layout, viewportChild, viewport, bottomStrip,
                                                    edge);
    }

    const auto edgeChild = edge == HorizontalEdge::Leading ? split->first : split->second;
    DUCT_TRY_ASSIGN(const auto inEdgeChild,
                    VirtualSubtreeContainsViewport(layout, edgeChild, viewport, bottomStrip));
    if (!inEdgeChild) {
        return Result<bool>::Ok(false);
    }
    return VirtualViewportTouchesHorizontalEdge(layout, edgeChild, viewport, bottomStrip, edge);
}

[[nodiscard]] auto ResolveViewportAlignedSpanRoot(const EditorWorkspaceLayout& layout,
                                                  EditorWorkspaceNodeId workspaceUpperRoot,
                                                  EditorWorkspaceNodeId viewport,
                                                  const BottomStripAttachment& bottomStrip,
                                                  HorizontalEdge edge)
    -> Result<EditorWorkspaceNodeId> {
    EditorWorkspaceNodeId current = workspaceUpperRoot;
    while (true) {
        const auto candidate = current == bottomStrip.parent ? bottomStrip.upperContent : current;
        DUCT_TRY_ASSIGN(
            const auto touchesEdge,
            VirtualViewportTouchesHorizontalEdge(layout, candidate, viewport, bottomStrip, edge));
        if (touchesEdge) {
            return Result<EditorWorkspaceNodeId>::Ok(candidate);
        }

        const auto* node = FindNode(layout, candidate);
        const auto* split =
            node == nullptr ? nullptr : std::get_if<EditorWorkspaceBinarySplit>(&node->content);
        if (split == nullptr) {
            return Result<EditorWorkspaceNodeId>::Err(ErrorCode::InvalidData,
                                                      "Bottom Strip span cannot reach the viewport",
                                                      ErrorSubsystem::Editor);
        }
        DUCT_TRY_ASSIGN(const auto inFirst, VirtualSubtreeContainsViewport(layout, split->first,
                                                                           viewport, bottomStrip));
        current = inFirst ? split->first : split->second;
    }
}

[[nodiscard]] constexpr auto HasCapability(EditorPaneCapabilities capabilities,
                                           EditorPaneCapabilities required) noexcept -> bool {
    return (static_cast<std::uint8_t>(capabilities) & static_cast<std::uint8_t>(required)) ==
           static_cast<std::uint8_t>(required);
}

[[nodiscard]] auto ValidateAnchors(const EditorWorkspaceLayout& layout,
                                   const SceneWorkspaceAnchors& anchors) -> Result<void> {
    const auto* viewportNode = FindNode(layout, anchors.viewportLeaf);
    if (viewportNode == nullptr ||
        !std::holds_alternative<EditorWorkspaceViewportLeaf>(viewportNode->content)) {
        return PolicyError("Scene workspace viewport anchor must identify the viewport leaf");
    }
    DUCT_TRY_ASSIGN(
        const auto mainWorkAreaInPrimary,
        EditorWorkspaceSubtreeContainsNode(layout, layout.primaryRoot, anchors.mainWorkAreaRoot));
    DUCT_TRY_ASSIGN(
        const auto viewportInMainWorkArea,
        EditorWorkspaceSubtreeContainsNode(layout, anchors.mainWorkAreaRoot, anchors.viewportLeaf));
    if (FindNode(layout, anchors.mainWorkAreaRoot) == nullptr || !mainWorkAreaInPrimary ||
        !viewportInMainWorkArea) {
        return PolicyError(
            "Scene workspace main work area anchor must contain the viewport in the primary tree");
    }
    if (anchors.bottomStrip.has_value()) {
        DUCT_TRY_ASSIGN(const auto bottomStripInPrimary,
                        EditorWorkspaceSubtreeContainsNode(layout, layout.primaryRoot,
                                                           anchors.bottomStrip->root));
        if (FindNode(layout, anchors.bottomStrip->root) == nullptr || !bottomStripInPrimary) {
            return PolicyError(
                "Scene workspace bottom strip anchor must belong to the primary tree");
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateBottomStripSubtree(const EditorWorkspaceLayout& layout,
                                              EditorWorkspaceNodeId nodeId,
                                              const FrozenEditorPaneRegistry& paneRegistry)
    -> Result<void> {
    const auto* node = FindNode(layout, nodeId);
    if (node == nullptr) {
        return PolicyError("Scene workspace bottom strip contains an unknown node");
    }
    if (std::holds_alternative<EditorWorkspaceViewportLeaf>(node->content)) {
        return PolicyError("Scene workspace bottom strip cannot contain the viewport");
    }
    if (const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node->content)) {
        for (const auto& pane : group->tabs) {
            DUCT_TRY_ASSIGN(auto descriptor, paneRegistry.Find(pane));
            if (descriptor.get().category != EditorPaneCategory::Utility) {
                return PolicyError("Scene workspace bottom strip only accepts utility panes");
            }
        }
        return Result<void>::Ok();
    }
    const auto& split = std::get<EditorWorkspaceBinarySplit>(node->content);
    DUCT_TRY(ValidateBottomStripSubtree(layout, split.first, paneRegistry));
    return ValidateBottomStripSubtree(layout, split.second, paneRegistry);
}

[[nodiscard]] auto IsBottomAligned(const EditorWorkspaceLayout& layout,
                                   EditorWorkspaceNodeId subtreeRoot,
                                   EditorWorkspaceNodeId bottomStripRoot) -> Result<bool> {
    if (subtreeRoot == bottomStripRoot) {
        return Result<bool>::Ok(true);
    }
    const auto* node = FindNode(layout, subtreeRoot);
    const auto* split =
        node == nullptr ? nullptr : std::get_if<EditorWorkspaceBinarySplit>(&node->content);
    if (split == nullptr) {
        return Result<bool>::Ok(false);
    }
    DUCT_TRY_ASSIGN(const auto inFirst,
                    EditorWorkspaceSubtreeContainsNode(layout, split->first, bottomStripRoot));
    if (inFirst) {
        if (split->axis == EditorWorkspaceSplitAxis::TopBottom) {
            return Result<bool>::Ok(false);
        }
        return IsBottomAligned(layout, split->first, bottomStripRoot);
    }
    DUCT_TRY_ASSIGN(const auto inSecond,
                    EditorWorkspaceSubtreeContainsNode(layout, split->second, bottomStripRoot));
    if (!inSecond) {
        return Result<bool>::Ok(false);
    }
    return IsBottomAligned(layout, split->second, bottomStripRoot);
}

[[nodiscard]] auto ValidateBottomStripSpanPlacement(const EditorWorkspaceLayout& layout,
                                                    const SceneWorkspaceAnchors& anchors)
    -> Result<void> {
    const auto& bottomStrip = *anchors.bottomStrip;
    const bool leftKnown = bottomStrip.span.left == EditorBottomStripLeftBoundary::Workspace ||
                           bottomStrip.span.left == EditorBottomStripLeftBoundary::Viewport;
    const bool rightKnown = bottomStrip.span.right == EditorBottomStripRightBoundary::Viewport ||
                            bottomStrip.span.right == EditorBottomStripRightBoundary::Workspace;
    if (!leftKnown || !rightKnown) {
        return PolicyError("Scene workspace Bottom Strip span boundary is invalid");
    }

    for (const auto& node : layout.nodes.Nodes()) {
        const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node.content);
        if (split == nullptr || split->second != bottomStrip.root) {
            continue;
        }
        if (split->axis != EditorWorkspaceSplitAxis::TopBottom) {
            return PolicyError("Scene workspace Bottom Strip requires a TopBottom parent");
        }
        DUCT_TRY_ASSIGN(const auto expectedAttachment,
                        ResolveSceneBottomStripAttachmentTarget(layout, anchors, bottomStrip.span));
        return split->first == expectedAttachment
                   ? Result<void>::Ok()
                   : PolicyError(
                         "Viewport-width Bottom Strip attachment does not match its horizontal "
                         "span");
    }
    return PolicyError("Scene workspace Bottom Strip has no direct parent split");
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
    const std::size_t childSplitCount = ancestorSplitCount + 1U;
    DUCT_TRY(ValidateSplitDepth(layout, split->first, childSplitCount));
    return ValidateSplitDepth(layout, split->second, childSplitCount);
}

[[nodiscard]] auto ResolveCategory(std::span<const EditorPaneStableKey> panes,
                                   const FrozenEditorPaneRegistry& paneRegistry,
                                   EditorPaneCapabilities requiredCapability)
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
        } else if (descriptor.get().category != *category) {
            return Result<EditorPaneCategory>::Err(ErrorCode::InvalidData,
                                                   "Scene dock proposal cannot mix pane categories",
                                                   ErrorSubsystem::Editor);
        }
        if (!HasCapability(descriptor.get().capabilities, requiredCapability)) {
            return Result<EditorPaneCategory>::Err(
                ErrorCode::InvalidData, "Scene dock proposal requires a missing pane capability",
                ErrorSubsystem::Editor);
        }
    }
    return Result<EditorPaneCategory>::Ok(*category);
}

[[nodiscard]] auto OuterPlacement(const SceneDockTarget& target)
    -> std::optional<SceneDockPlacement> {
    if (const auto* viewport = std::get_if<SceneDockViewportTarget>(&target)) {
        return viewport->placement;
    }
    if (const auto* mainWorkArea = std::get_if<SceneDockMainWorkAreaTarget>(&target)) {
        return mainWorkArea->placement;
    }
    if (const auto* workspace = std::get_if<SceneDockWorkspaceTarget>(&target)) {
        return workspace->placement;
    }
    return std::nullopt;
}

} // namespace

auto ResolveSceneBottomStripAttachmentTarget(const EditorWorkspaceLayout& layout,
                                             const SceneWorkspaceAnchors& anchors,
                                             EditorBottomStripSpan span)
    -> Result<EditorWorkspaceNodeId> {
    const bool leftKnown = span.left == EditorBottomStripLeftBoundary::Workspace ||
                           span.left == EditorBottomStripLeftBoundary::Viewport;
    const bool rightKnown = span.right == EditorBottomStripRightBoundary::Viewport ||
                            span.right == EditorBottomStripRightBoundary::Workspace;
    if (!leftKnown || !rightKnown) {
        return Result<EditorWorkspaceNodeId>::Err(ErrorCode::InvalidData,
                                                  "Bottom Strip span boundary is invalid",
                                                  ErrorSubsystem::Editor);
    }
    if (!anchors.bottomStrip.has_value()) {
        return Result<EditorWorkspaceNodeId>::Err(
            ErrorCode::InvalidData, "Bottom Strip attachment target requires a visible strip",
            ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(const auto attachment,
                    ResolveBottomStripAttachment(layout, anchors.bottomStrip->root));
    const auto workspaceUpperRoot =
        attachment.parent == layout.primaryRoot ? attachment.upperContent : layout.primaryRoot;
    if (span.left == EditorBottomStripLeftBoundary::Viewport &&
        span.right == EditorBottomStripRightBoundary::Viewport) {
        return Result<EditorWorkspaceNodeId>::Ok(anchors.viewportLeaf);
    }
    if (span.left == EditorBottomStripLeftBoundary::Workspace &&
        span.right == EditorBottomStripRightBoundary::Workspace) {
        return Result<EditorWorkspaceNodeId>::Ok(workspaceUpperRoot);
    }
    if (span.left == EditorBottomStripLeftBoundary::Workspace) {
        return ResolveViewportAlignedSpanRoot(layout, workspaceUpperRoot, anchors.viewportLeaf,
                                              attachment, HorizontalEdge::Trailing);
    }
    return ResolveViewportAlignedSpanRoot(layout, workspaceUpperRoot, anchors.viewportLeaf,
                                          attachment, HorizontalEdge::Leading);
}

auto ValidateSceneWorkspacePolicy(const EditorWorkspaceLayout& candidate,
                                  const SceneWorkspaceAnchors& anchors,
                                  const FrozenEditorPaneRegistry& paneRegistry) -> Result<void> {
    DUCT_TRY(ValidateAnchors(candidate, anchors));
    DUCT_TRY(ValidateSplitDepth(candidate, candidate.primaryRoot, 0U));
    for (const auto& floatingRoot : candidate.floatingRoots) {
        DUCT_TRY(ValidateSplitDepth(candidate, floatingRoot.root, 0U));
    }
    if (anchors.bottomStrip.has_value()) {
        DUCT_TRY(ValidateBottomStripSubtree(candidate, anchors.bottomStrip->root, paneRegistry));
        DUCT_TRY_ASSIGN(const auto bottomAligned, IsBottomAligned(candidate, candidate.primaryRoot,
                                                                  anchors.bottomStrip->root));
        if (!bottomAligned) {
            return PolicyError("Scene workspace bottom strip must stay on the bottom edge");
        }
        DUCT_TRY(ValidateBottomStripSpanPlacement(candidate, anchors));
    }
    return Result<void>::Ok();
}

auto EvaluateSceneDockPolicy(const EditorWorkspaceLayout& candidate,
                             const SceneWorkspaceAnchors& anchors,
                             const FrozenEditorPaneRegistry& paneRegistry,
                             const SceneDockPolicyProposal& proposal) -> Result<void> {
    DUCT_TRY(ValidateSceneWorkspacePolicy(candidate, anchors, paneRegistry));
    if (const auto outerPlacement = OuterPlacement(proposal.target); outerPlacement.has_value()) {
        DUCT_TRY_ASSIGN(
            const auto movingCategory,
            ResolveCategory(proposal.movingPanes, paneRegistry, EditorPaneCapabilities::Split));
        if (*outerPlacement == SceneDockPlacement::Left ||
            *outerPlacement == SceneDockPlacement::Right) {
            return Result<void>::Ok();
        }
        if (*outerPlacement == SceneDockPlacement::Bottom &&
            movingCategory == EditorPaneCategory::Utility) {
            if (anchors.bottomStrip.has_value() && anchors.bottomStrip->collapsed) {
                return PolicyError(
                    "Collapsed Bottom Strip does not accept Bottom Split or strip-wide Split");
            }
            return Result<void>::Ok();
        }
        return PolicyError("Scene dock policy rejects this outer placement");
    }

    const auto* paneTarget = std::get_if<SceneDockPaneLeafTarget>(&proposal.target);
    if (paneTarget == nullptr) {
        return PolicyError("Scene dock policy does not accept this target");
    }

    EditorPaneCapabilities requiredCapability = EditorPaneCapabilities::Split;
    switch (paneTarget->placement) {
    case SceneDockPlacement::Tab:
        requiredCapability = EditorPaneCapabilities::Tab;
        break;
    case SceneDockPlacement::Left:
    case SceneDockPlacement::Right:
    case SceneDockPlacement::Top:
    case SceneDockPlacement::Bottom:
        break;
    default:
        return PolicyError("Scene dock pane target has an unknown placement");
    }

    const auto* targetNode = FindNode(candidate, paneTarget->paneGroup);
    const auto* targetGroup = targetNode == nullptr
                                  ? nullptr
                                  : std::get_if<EditorWorkspacePaneGroup>(&targetNode->content);
    if (targetGroup == nullptr) {
        return PolicyError("Scene dock pane target must identify a pane group");
    }

    DUCT_TRY_ASSIGN(const auto movingCategory,
                    ResolveCategory(proposal.movingPanes, paneRegistry, requiredCapability));
    DUCT_TRY_ASSIGN(const auto targetCategory,
                    ResolveCategory(targetGroup->tabs, paneRegistry, requiredCapability));
    if (movingCategory != targetCategory) {
        return PolicyError("Scene dock pane target requires matching pane categories");
    }
    if (anchors.bottomStrip.has_value() && anchors.bottomStrip->collapsed &&
        paneTarget->placement != SceneDockPlacement::Tab) {
        DUCT_TRY_ASSIGN(const auto targetInBottomStrip,
                        EditorWorkspaceSubtreeContainsNode(candidate, anchors.bottomStrip->root,
                                                           paneTarget->paneGroup));
        if (targetInBottomStrip) {
            return PolicyError("Collapsed Bottom Strip only accepts Tab merge");
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
