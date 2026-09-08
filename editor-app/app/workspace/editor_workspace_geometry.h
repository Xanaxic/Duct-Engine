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

class FrozenPaneRegistry;

struct WorkspaceNodeGeometry {
    WorkspaceNodeId nodeId{};
    WorkspaceLogicalRect rect{};
};

struct WorkspaceSplitterGeometry {
    WorkspaceNodeId splitNodeId{};
    WorkspaceLogicalRect rect{};
};

struct WorkspaceTreeGeometry {
    std::vector<WorkspaceNodeGeometry> nodes{};
    std::vector<WorkspaceSplitterGeometry> splitters{};
};

enum class WorkspaceShellSplitter : std::uint8_t {
    LeftSide,
    RightSide,
    BottomStrip,
};

struct WorkspaceShellSplitterGeometry {
    WorkspaceShellSplitter splitter = WorkspaceShellSplitter::RightSide;
    WorkspaceLogicalRect rect;
};

enum class WorkspaceSizeTier : std::uint8_t {
    UsableMinimum,
    EmergencyMinimum,
};

[[nodiscard]] constexpr auto IsSizeTier(WorkspaceSizeTier tier) noexcept -> bool {
    return tier == WorkspaceSizeTier::UsableMinimum ||
           tier == WorkspaceSizeTier::EmergencyMinimum;
}

[[nodiscard]] constexpr auto IsShellSplitter(WorkspaceShellSplitter splitter) noexcept
    -> bool {
    return splitter == WorkspaceShellSplitter::LeftSide ||
           splitter == WorkspaceShellSplitter::RightSide ||
           splitter == WorkspaceShellSplitter::BottomStrip;
}

struct WorkspaceNodeSizeContract {
    WorkspaceNodeId nodeId{};
    WorkspaceSizeContract contract{};
};

struct WorkspaceScopeGeometry {
    WorkspaceLogicalRect workspace{};
    WorkspaceLogicalRect viewport{};
    WorkspaceLogicalRect viewportDockHost{};
    WorkspaceLogicalRect mainWorkArea{};
    std::optional<WorkspaceLogicalRect> leftSide{};
    std::optional<WorkspaceLogicalRect> rightSide{};
    std::optional<WorkspaceLogicalRect> toolStation{};
    std::optional<WorkspaceLogicalRect> bottomStrip{};
    std::optional<WorkspaceLogicalRect> bottomStripSpanGrip{};
    std::optional<WorkspaceLogicalRect> bottomStripCollapse{};
};

struct WorkspaceShellExtentRange {
    float minimum = 0.0F;
    float maximum = 0.0F;
};

struct WorkspaceShellExtentRanges {
    std::optional<WorkspaceShellExtentRange> leftSideWidth{};
    std::optional<WorkspaceShellExtentRange> rightSideWidth{};
    std::optional<WorkspaceShellExtentRange> bottomStripHeight{};
};

struct WorkspaceGeometryRequest {
    const WorkspaceLayout& layout;
    const FrozenPaneRegistry& paneRegistry;
    const SceneWorkspaceAnchors& anchors;
    const WorkspaceToolStationState& toolStation;
    WorkspaceLogicalRect workspaceRect;
    WorkspaceSizeContract viewportSizeContract;
    float splitterThickness = 0.0F;
    ui_runtime::UiLayoutScale uiScale;
    WorkspaceSizeTier sizeTier = WorkspaceSizeTier::UsableMinimum;
    float paneTabHeight = 0.0F;
};

struct WorkspaceGeometry {
    WorkspaceTreeGeometry tree{};
    std::vector<WorkspaceShellSplitterGeometry> shellSplitters{};
    std::vector<WorkspaceNodeSizeContract> nodeSizeContracts{};
    WorkspaceScopeGeometry scopes{};
    WorkspaceShellExtentRanges shellExtentRanges{};
    WorkspaceSizeContract viewportSizeContract{};
    float splitterThickness = 0.0F;
    float paneTabHeight = 0.0F;
    ui_runtime::UiLayoutScale uiScale;
    WorkspaceSizeTier sizeTier = WorkspaceSizeTier::UsableMinimum;
};

struct WorkspaceDockTargetGeometry {
    SceneDockTarget target;
    WorkspaceLogicalRect visibleRect;
    WorkspaceLogicalRect hitRect;
    bool enabled = true;
};

struct BottomStripCoverageTargetGeometry {
    BottomStripCoverage coverage;
    WorkspaceLogicalRect visibleRect;
    WorkspaceLogicalRect hitRect;
    bool enabled = true;
};

struct WorkspaceSplitRatioRequest {
    const WorkspaceLayout& layout;
    const WorkspaceGeometry& geometry;
    WorkspaceNodeId splitNode;
    WorkspaceLogicalPoint pointer;
    WorkspaceSizeTier sizeTier = WorkspaceSizeTier::UsableMinimum;
};

struct WorkspaceShellResizeRequest {
    const WorkspaceGeometry& geometry;
    WorkspaceShellSplitter splitter = WorkspaceShellSplitter::RightSide;
    WorkspaceLogicalPoint pointer;
};

struct WorkspaceEdgeSplitRequest {
    const FrozenPaneRegistry& paneRegistry;
    const SceneWorkspaceAnchors& anchors;
    const WorkspaceGeometry& geometry;
    WorkspaceNodeId sourceGroup;
    const PaneStableKey& movingPane;
    SceneDockEdgeTarget target;
    bool moveEntireGroup = false;
};

struct WorkspaceSplitPlan {
    WorkspaceNodeId targetNode;
    WorkspaceSplitAxis axis = WorkspaceSplitAxis::LeftRight;
    float firstChildRatio = 0.5F;
};

struct WorkspaceEqualPaneSplit {
    WorkspaceSplitAxis axis = WorkspaceSplitAxis::LeftRight;
    bool requiresAlignedAncestorReflow = false;
    WorkspaceSplitPlacement leafPlacement = WorkspaceSplitPlacement::After;
    WorkspaceNodeId leafTarget;
    float firstChildRatio = 0.5F;
    float requiredAxisLength = 0.0F;
};

struct WorkspaceDockPreviewGeometry {
    WorkspaceLogicalRect affectedRect{};
    WorkspaceLogicalRect incomingRect{};
    std::optional<WorkspaceLogicalRect> bottomStripRect{};
    std::vector<WorkspaceLogicalRect> neighborRects{};
    std::vector<WorkspaceLogicalRect> splitterRects{};
    std::optional<WorkspaceSplitAxis> splitterAxis{};
};

struct WorkspaceCandidateUnavailable {};

using WorkspaceGeometryCandidate =
    std::variant<WorkspaceGeometry, WorkspaceCandidateUnavailable>;
using WorkspaceSplitCandidate =
    std::variant<WorkspaceSplitPlan, WorkspaceCandidateUnavailable>;
using WorkspaceEqualPaneSplitCandidate =
    std::variant<WorkspaceEqualPaneSplit, WorkspaceCandidateUnavailable>;

[[nodiscard]] auto
SolveWorkspaceTreeGeometry(const WorkspaceLayout& layout, WorkspaceNodeId root,
                           WorkspaceLogicalRect rootRect, float splitterThickness)
    -> Result<WorkspaceTreeGeometry>;

[[nodiscard]] auto SolveWorkspaceGeometry(const WorkspaceGeometryRequest& request)
    -> Result<WorkspaceGeometry>;

[[nodiscard]] auto SolveWorkspaceCandidateGeometry(const WorkspaceGeometryRequest& request)
    -> Result<WorkspaceGeometryCandidate>;

[[nodiscard]] auto ResolveWorkspaceDockTargets(const WorkspaceGeometry& geometry,
                                               std::span<const SceneDockTarget> publishedTargets)
    -> Result<std::vector<WorkspaceDockTargetGeometry>>;

[[nodiscard]] auto
ResolveBottomStripCoverageTargets(const WorkspaceGeometry& geometry,
                                  std::span<const BottomStripCoverage> publishedCoverages)
    -> Result<std::vector<BottomStripCoverageTargetGeometry>>;

[[nodiscard]] auto ResolveWorkspaceSplitRatio(const WorkspaceSplitRatioRequest& request)
    -> Result<float>;

[[nodiscard]] auto ResolveWorkspaceShellExtent(const WorkspaceShellResizeRequest& request)
    -> Result<float>;

[[nodiscard]] auto ResolveWorkspaceSideWidth(const SceneWorkspaceAnchors& anchors,
                                             const WorkspaceGeometry& geometry,
                                             SceneDockEdge edge) -> Result<float>;

[[nodiscard]] auto ResolveWorkspaceSidePreferredWidth(
    const SceneWorkspaceAnchors& anchors, const WorkspaceGeometry& geometry,
    SceneDockEdge edge, const WorkspaceSizeContract& columnContract) -> Result<float>;

[[nodiscard]] auto ResolveWorkspaceEdgeSplit(const WorkspaceEdgeSplitRequest& request)
    -> Result<WorkspaceSplitCandidate>;

[[nodiscard]] auto ResolveWorkspaceDetachedSplit(const WorkspaceGeometry& geometry,
                                                 const FrozenPaneRegistry& paneRegistry,
                                                 const PaneStableKey& movingPane,
                                                 WorkspaceNodeId targetGroup,
                                                 SceneDockPlacement placement)
    -> Result<WorkspaceSplitPlan>;

[[nodiscard]] auto ResolveWorkspaceEqualPaneSplit(
    const WorkspaceLayout& layout, const WorkspaceGeometry& geometry,
    const FrozenPaneRegistry& paneRegistry, const PaneStableKey& movingPane,
    WorkspaceNodeId targetGroup, SceneDockPlacement placement,
    bool moveEntireSourceGroup = false) -> Result<WorkspaceEqualPaneSplitCandidate>;

[[nodiscard]] auto ResolveWorkspaceDockPreviewGeometry(
    const WorkspaceLayout& candidate, const WorkspaceGeometry& candidateGeometry,
    WorkspaceNodeId incomingGroup) -> Result<WorkspaceDockPreviewGeometry>;

} // namespace duct::editor
