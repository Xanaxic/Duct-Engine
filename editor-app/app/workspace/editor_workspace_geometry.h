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
#include <vector>

namespace duct::editor {

class FrozenEditorPaneRegistry;

struct EditorWorkspaceNodeGeometry {
    EditorWorkspaceNodeId nodeId;
    EditorWorkspaceLogicalRect rect;
};

struct EditorWorkspaceSplitterGeometry {
    EditorWorkspaceNodeId splitNodeId;
    EditorWorkspaceLogicalRect rect;
};

struct EditorWorkspaceTreeGeometry {
    std::vector<EditorWorkspaceNodeGeometry> nodes;
    std::vector<EditorWorkspaceSplitterGeometry> splitters;
};

enum class EditorWorkspaceSizeTier : std::uint8_t {
    UsableMinimum,
    EmergencyMinimum,
};

struct EditorWorkspaceNodeSizeContract {
    EditorWorkspaceNodeId nodeId;
    EditorWorkspaceSizeContract contract;
};

struct EditorWorkspaceScopeGeometry {
    EditorWorkspaceLogicalRect workspace;
    EditorWorkspaceLogicalRect viewport;
    EditorWorkspaceLogicalRect mainWorkArea;
    std::optional<EditorWorkspaceLogicalRect> toolStation;
    std::optional<EditorWorkspaceLogicalRect> bottomStrip;
    std::optional<EditorWorkspaceLogicalRect> bottomStripSpanGrip;
    std::optional<EditorWorkspaceLogicalRect> bottomStripCollapse;
};

struct EditorWorkspaceScopeSizeContracts {
    EditorWorkspaceSizeContract workspace;
    EditorWorkspaceSizeContract viewport;
    EditorWorkspaceSizeContract mainWorkArea;
};

struct EditorWorkspaceEdgeCorridors {
    EditorWorkspaceLogicalRect left;
    EditorWorkspaceLogicalRect right;
    EditorWorkspaceLogicalRect bottom;
};

struct EditorWorkspaceScopeCorridors {
    EditorWorkspaceEdgeCorridors workspace;
    EditorWorkspaceEdgeCorridors mainWorkArea;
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
    EditorWorkspaceTreeGeometry tree;
    std::vector<EditorWorkspaceNodeSizeContract> nodeSizeContracts;
    EditorWorkspaceScopeGeometry scopes;
    EditorWorkspaceScopeSizeContracts scopeSizeContracts;
    EditorWorkspaceScopeCorridors scopeCorridors;
    EditorWorkspaceSizeContract viewportSizeContract;
    float splitterThickness = 0.0F;
    float paneTabHeight = 0.0F;
    ui_runtime::UiLayoutScale uiScale;
    EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
};

struct EditorWorkspaceDockTargetGeometry {
    SceneDockTarget target;
    EditorWorkspaceLogicalRect visibleRect;
    EditorWorkspaceLogicalRect hitRect;
};

struct EditorBottomStripSpanTargetGeometry {
    EditorBottomStripSpan span;
    EditorWorkspaceLogicalRect visibleRect;
    EditorWorkspaceLogicalRect hitRect;
};

struct EditorWorkspaceSplitRatioRequest {
    const EditorWorkspaceLayout& layout;
    const EditorWorkspaceGeometry& geometry;
    EditorWorkspaceNodeId splitNode;
    EditorWorkspaceLogicalPoint pointer;
    EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
};

struct EditorWorkspaceDockSplitRequest {
    const EditorWorkspaceLayout& layout;
    const FrozenEditorPaneRegistry& paneRegistry;
    const SceneWorkspaceAnchors& anchors;
    const EditorWorkspaceGeometry& geometry;
    const EditorPaneStableKey& movingPane;
    const SceneDockTarget& target;
};

struct EditorWorkspaceDockSplit {
    EditorWorkspaceNodeId targetNode;
    EditorWorkspaceSplitAxis axis = EditorWorkspaceSplitAxis::LeftRight;
    float firstChildRatio = 0.5F;
};

struct EditorWorkspaceEqualPaneSplit {
    EditorWorkspaceSplitAxis axis = EditorWorkspaceSplitAxis::LeftRight;
    bool insertsIntoExistingRun = false;
    EditorWorkspaceSplitPlacement leafPlacement = EditorWorkspaceSplitPlacement::After;
    EditorWorkspaceSameAxisRunSlot runSlot = EditorWorkspaceSameAxisRunSlot::Trailing;
    EditorWorkspaceNodeId leafTarget;
    EditorWorkspaceNodeId leadingTile;
    EditorWorkspaceNodeId trailingTile;
    float firstChildRatio = 0.5F;
    float nestedChildRatio = 0.5F;
};

struct EditorWorkspaceDockPreviewGeometry {
    EditorWorkspaceLogicalRect affectedRect;
    EditorWorkspaceLogicalRect incomingRect;
    std::vector<EditorWorkspaceLogicalRect> neighborRects;
    std::vector<EditorWorkspaceLogicalRect> splitterRects;
    std::optional<EditorWorkspaceSplitAxis> splitterAxis;
};

[[nodiscard]] auto
SolveWorkspaceTreeGeometry(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId root,
                           EditorWorkspaceLogicalRect rootRect, float splitterThickness)
    -> Result<EditorWorkspaceTreeGeometry>;

[[nodiscard]] auto SolveWorkspaceGeometry(const EditorWorkspaceGeometryRequest& request)
    -> Result<EditorWorkspaceGeometry>;

[[nodiscard]] auto
ResolveWorkspaceDockTargets(const EditorWorkspaceGeometry& geometry,
                            std::span<const SceneDockTarget> policyApprovedTargets)
    -> Result<std::vector<EditorWorkspaceDockTargetGeometry>>;

[[nodiscard]] auto
ResolveBottomStripSpanTargets(const EditorWorkspaceGeometry& geometry,
                              std::span<const EditorBottomStripSpan> policyApprovedSpans)
    -> Result<std::vector<EditorBottomStripSpanTargetGeometry>>;

[[nodiscard]] auto ResolveWorkspaceSplitRatio(const EditorWorkspaceSplitRatioRequest& request)
    -> Result<float>;

[[nodiscard]] auto ResolveWorkspaceDockSplit(const EditorWorkspaceDockSplitRequest& request)
    -> Result<EditorWorkspaceDockSplit>;

[[nodiscard]] auto ResolveWorkspaceDockSplitPreviewRect(
    const EditorWorkspaceLayout& candidate, const EditorWorkspaceGeometry& candidateGeometry,
    EditorWorkspaceNodeId movingRoot) -> Result<EditorWorkspaceLogicalRect>;

[[nodiscard]] auto ResolveWorkspaceEqualPaneSplit(const EditorWorkspaceLayout& layout,
                                                  const EditorWorkspaceGeometry& geometry,
                                                  const FrozenEditorPaneRegistry& paneRegistry,
                                                  const EditorPaneStableKey& movingPane,
                                                  EditorWorkspaceNodeId targetGroup,
                                                  SceneDockPlacement placement,
                                                  bool moveEntireSourceGroup = false)
    -> Result<EditorWorkspaceEqualPaneSplit>;

[[nodiscard]] auto ResolveWorkspaceDockPreviewGeometry(
    const EditorWorkspaceLayout& candidate, const EditorWorkspaceGeometry& candidateGeometry,
    EditorWorkspaceNodeId incomingGroup) -> Result<EditorWorkspaceDockPreviewGeometry>;

} // namespace duct::editor
