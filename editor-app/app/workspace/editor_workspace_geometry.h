#pragma once

#include "editor_scene_workspace_policy.h"
#include "editor_scene_workspace_state.h"
#include "editor_workspace_accepted_state.h"
#include "editor_workspace_size.h"
#include "editor_workspace_state.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace duct::editor {

class FrozenEditorPaneRegistry;

struct EditorWorkspaceNodeGeometry {
    EditorWorkspaceNodeId nodeId{};
    EditorWorkspaceLogicalRect rect{};
};

struct EditorWorkspaceSplitterGeometry {
    EditorWorkspaceNodeId splitNodeId{};
    EditorWorkspaceLogicalRect rect{};
};

struct EditorWorkspaceTreeGeometry {
    std::vector<EditorWorkspaceNodeGeometry> nodes{};
    std::vector<EditorWorkspaceSplitterGeometry> splitters{};
};

enum class EditorWorkspaceShellSplitter : std::uint8_t {
    LeftSide,
    RightSide,
    BottomStrip,
};

struct EditorWorkspaceShellSplitterGeometry {
    EditorWorkspaceShellSplitter splitter = EditorWorkspaceShellSplitter::RightSide;
    EditorWorkspaceLogicalRect rect;
};

enum class EditorWorkspaceSizeTier : std::uint8_t {
    UsableMinimum,
    EmergencyMinimum,
};

[[nodiscard]] constexpr auto IsSizeTier(EditorWorkspaceSizeTier tier) noexcept -> bool {
    return tier == EditorWorkspaceSizeTier::UsableMinimum ||
           tier == EditorWorkspaceSizeTier::EmergencyMinimum;
}

[[nodiscard]] constexpr auto IsShellSplitter(EditorWorkspaceShellSplitter splitter) noexcept
    -> bool {
    return splitter == EditorWorkspaceShellSplitter::LeftSide ||
           splitter == EditorWorkspaceShellSplitter::RightSide ||
           splitter == EditorWorkspaceShellSplitter::BottomStrip;
}

struct EditorWorkspaceNodeSizeContract {
    EditorWorkspaceNodeId nodeId{};
    EditorWorkspaceSizeContract contract{};
};

struct EditorWorkspaceScopeGeometry {
    EditorWorkspaceLogicalRect workspace{};
    EditorWorkspaceLogicalRect viewport{};
    EditorWorkspaceLogicalRect viewportDockHost{};
    EditorWorkspaceLogicalRect mainWorkArea{};
    std::optional<EditorWorkspaceLogicalRect> leftSide{};
    std::optional<EditorWorkspaceLogicalRect> rightSide{};
    std::optional<EditorWorkspaceLogicalRect> toolStation{};
    std::optional<EditorWorkspaceLogicalRect> bottomStrip{};
    std::optional<EditorWorkspaceLogicalRect> bottomStripSpanGrip{};
    std::optional<EditorWorkspaceLogicalRect> bottomStripCollapse{};
};

struct EditorWorkspaceShellExtentRange {
    float minimum = 0.0F;
    float maximum = 0.0F;
};

struct EditorWorkspaceShellExtentRanges {
    std::optional<EditorWorkspaceShellExtentRange> leftSideWidth{};
    std::optional<EditorWorkspaceShellExtentRange> rightSideWidth{};
    std::optional<EditorWorkspaceShellExtentRange> bottomStripHeight{};
};

struct EditorWorkspaceGeometryRequest {
    const EditorWorkspaceLayout& layout;
    const FrozenEditorPaneRegistry& paneRegistry;
    const SceneWorkspaceAnchors& anchors;
    const EditorWorkspaceToolStationState& toolStation;
    EditorWorkspaceLogicalRect workspaceRect;
    EditorWorkspaceSizeContract viewportSizeContract;
    float splitterThickness = 0.0F;
    ui_runtime::UiLayoutScale uiScale;
    EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
    float paneTabHeight = 0.0F;
};

struct EditorWorkspaceGeometry {
    EditorWorkspaceTreeGeometry tree{};
    std::vector<EditorWorkspaceShellSplitterGeometry> shellSplitters{};
    std::vector<EditorWorkspaceNodeSizeContract> nodeSizeContracts{};
    EditorWorkspaceScopeGeometry scopes{};
    EditorWorkspaceShellExtentRanges shellExtentRanges{};
    EditorWorkspaceSizeContract viewportSizeContract{};
    float splitterThickness = 0.0F;
    float paneTabHeight = 0.0F;
    ui_runtime::UiLayoutScale uiScale;
    EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
};

struct EditorWorkspaceDockTargetGeometry {
    SceneDockTarget target;
    EditorWorkspaceLogicalRect visibleRect;
    EditorWorkspaceLogicalRect hitRect;
    bool enabled = true;
};

struct EditorBottomStripCoverageTargetGeometry {
    EditorBottomStripCoverage coverage;
    EditorWorkspaceLogicalRect visibleRect;
    EditorWorkspaceLogicalRect hitRect;
    bool enabled = true;
};

struct EditorWorkspaceSplitRatioRequest {
    const EditorWorkspaceLayout& layout;
    const EditorWorkspaceGeometry& geometry;
    EditorWorkspaceNodeId splitNode;
    EditorWorkspaceLogicalPoint pointer;
    EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
};

struct EditorWorkspaceShellResizeRequest {
    const EditorWorkspaceGeometry& geometry;
    EditorWorkspaceShellSplitter splitter = EditorWorkspaceShellSplitter::RightSide;
    EditorWorkspaceLogicalPoint pointer;
};

struct EditorWorkspaceEdgeSplitRequest {
    const FrozenEditorPaneRegistry& paneRegistry;
    const SceneWorkspaceAnchors& anchors;
    const EditorWorkspaceGeometry& geometry;
    EditorWorkspaceNodeId sourceGroup;
    const EditorPaneStableKey& movingPane;
    SceneDockEdgeTarget target;
    bool moveEntireGroup = false;
};

struct EditorWorkspaceSplitPlan {
    EditorWorkspaceNodeId targetNode;
    EditorWorkspaceSplitAxis axis = EditorWorkspaceSplitAxis::LeftRight;
    float firstChildRatio = 0.5F;
};

struct EditorWorkspaceEqualPaneSplit {
    EditorWorkspaceSplitAxis axis = EditorWorkspaceSplitAxis::LeftRight;
    bool requiresAlignedAncestorReflow = false;
    EditorWorkspaceSplitPlacement leafPlacement = EditorWorkspaceSplitPlacement::After;
    EditorWorkspaceNodeId leafTarget;
    float firstChildRatio = 0.5F;
    float requiredAxisLength = 0.0F;
};

struct EditorWorkspaceDockPreviewGeometry {
    EditorWorkspaceLogicalRect affectedRect{};
    EditorWorkspaceLogicalRect incomingRect{};
    std::optional<EditorWorkspaceLogicalRect> bottomStripRect{};
    std::vector<EditorWorkspaceLogicalRect> neighborRects{};
    std::vector<EditorWorkspaceLogicalRect> splitterRects{};
    std::optional<EditorWorkspaceSplitAxis> splitterAxis{};
};

struct EditorWorkspaceCandidateUnavailable {};

using EditorWorkspaceGeometryCandidate =
    std::variant<EditorWorkspaceGeometry, EditorWorkspaceCandidateUnavailable>;
using EditorWorkspaceSplitCandidate =
    std::variant<EditorWorkspaceSplitPlan, EditorWorkspaceCandidateUnavailable>;
using EditorWorkspaceEqualPaneSplitCandidate =
    std::variant<EditorWorkspaceEqualPaneSplit, EditorWorkspaceCandidateUnavailable>;

[[nodiscard]] auto
SolveWorkspaceTreeGeometry(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId root,
                           EditorWorkspaceLogicalRect rootRect, float splitterThickness)
    -> Result<EditorWorkspaceTreeGeometry>;

[[nodiscard]] auto SolveWorkspaceGeometry(const EditorWorkspaceGeometryRequest& request)
    -> Result<EditorWorkspaceGeometry>;

[[nodiscard]] auto SolveWorkspaceCandidateGeometry(const EditorWorkspaceGeometryRequest& request)
    -> Result<EditorWorkspaceGeometryCandidate>;

[[nodiscard]] auto ResolveWorkspaceDockTargets(const EditorWorkspaceGeometry& geometry,
                                               std::span<const SceneDockTarget> publishedTargets)
    -> Result<std::vector<EditorWorkspaceDockTargetGeometry>>;

[[nodiscard]] auto
ResolveBottomStripCoverageTargets(const EditorWorkspaceGeometry& geometry,
                                  std::span<const EditorBottomStripCoverage> publishedCoverages)
    -> Result<std::vector<EditorBottomStripCoverageTargetGeometry>>;

[[nodiscard]] auto ResolveWorkspaceSplitRatio(const EditorWorkspaceSplitRatioRequest& request)
    -> Result<float>;

[[nodiscard]] auto ResolveWorkspaceShellExtent(const EditorWorkspaceShellResizeRequest& request)
    -> Result<float>;

[[nodiscard]] auto ResolveWorkspaceSideWidth(const SceneWorkspaceAnchors& anchors,
                                             const EditorWorkspaceGeometry& geometry,
                                             SceneDockEdge edge) -> Result<float>;

[[nodiscard]] auto ResolveWorkspaceSidePreferredWidth(
    const SceneWorkspaceAnchors& anchors, const EditorWorkspaceGeometry& geometry,
    SceneDockEdge edge, const EditorWorkspaceSizeContract& columnContract) -> Result<float>;

[[nodiscard]] auto ResolveWorkspaceEdgeSplit(const EditorWorkspaceEdgeSplitRequest& request)
    -> Result<EditorWorkspaceSplitCandidate>;

[[nodiscard]] auto ResolveWorkspaceDetachedSplit(const EditorWorkspaceGeometry& geometry,
                                                 const FrozenEditorPaneRegistry& paneRegistry,
                                                 const EditorPaneStableKey& movingPane,
                                                 EditorWorkspaceNodeId targetGroup,
                                                 SceneDockPlacement placement)
    -> Result<EditorWorkspaceSplitPlan>;

[[nodiscard]] auto ResolveWorkspaceEqualPaneSplit(
    const EditorWorkspaceLayout& layout, const EditorWorkspaceGeometry& geometry,
    const FrozenEditorPaneRegistry& paneRegistry, const EditorPaneStableKey& movingPane,
    EditorWorkspaceNodeId targetGroup, SceneDockPlacement placement,
    bool moveEntireSourceGroup = false) -> Result<EditorWorkspaceEqualPaneSplitCandidate>;

[[nodiscard]] auto ResolveWorkspaceDockPreviewGeometry(
    const EditorWorkspaceLayout& candidate, const EditorWorkspaceGeometry& candidateGeometry,
    EditorWorkspaceNodeId incomingGroup) -> Result<EditorWorkspaceDockPreviewGeometry>;

} // namespace duct::editor
