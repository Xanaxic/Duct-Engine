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
}

namespace duct::editor::workspace {

struct NodeGeometry {
    NodeId nodeId{};
    LogicalRect rect{};
};

struct SplitterGeometry {
    NodeId splitNodeId{};
    LogicalRect rect{};
};

struct TreeGeometry {
    std::vector<NodeGeometry> nodes{};
    std::vector<SplitterGeometry> splitters{};
};

enum class ShellSplitter : std::uint8_t {
    LeftSide,
    RightSide,
    BottomStrip,
};

struct ShellSplitterGeometry {
    ShellSplitter splitter = ShellSplitter::RightSide;
    LogicalRect rect;
};

enum class SizeTier : std::uint8_t {
    UsableMinimum,
    EmergencyMinimum,
};

[[nodiscard]] constexpr auto IsSizeTier(SizeTier tier) noexcept -> bool {
    return tier == SizeTier::UsableMinimum || tier == SizeTier::EmergencyMinimum;
}

[[nodiscard]] constexpr auto IsShellSplitter(ShellSplitter splitter) noexcept -> bool {
    return splitter == ShellSplitter::LeftSide || splitter == ShellSplitter::RightSide ||
           splitter == ShellSplitter::BottomStrip;
}

struct NodeSizeContract {
    NodeId nodeId{};
    SizeContract contract{};
};

struct ScopeGeometry {
    LogicalRect workspace{};
    LogicalRect viewport{};
    LogicalRect viewportDockHost{};
    LogicalRect mainWorkArea{};
    std::optional<LogicalRect> leftSide{};
    std::optional<LogicalRect> rightSide{};
    std::optional<LogicalRect> toolStation{};
    std::optional<LogicalRect> bottomStrip{};
    std::optional<LogicalRect> bottomStripSpanGrip{};
    std::optional<LogicalRect> bottomStripCollapse{};
};

struct ShellExtentRange {
    float minimum = 0.0F;
    float maximum = 0.0F;
};

struct ShellExtentRanges {
    std::optional<ShellExtentRange> leftSideWidth{};
    std::optional<ShellExtentRange> rightSideWidth{};
    std::optional<ShellExtentRange> bottomStripHeight{};
};

struct GeometryRequest {
    const Layout& layout;
    const FrozenPaneRegistry& paneRegistry;
    const SceneWorkspaceAnchors& anchors;
    const ToolStationState& toolStation;
    LogicalRect workspaceRect;
    SizeContract viewportSizeContract;
    float splitterThickness = 0.0F;
    ui_runtime::LayoutScale uiScale;
    SizeTier sizeTier = SizeTier::UsableMinimum;
    float paneTabHeight = 0.0F;
};

struct Geometry {
    TreeGeometry tree{};
    std::vector<ShellSplitterGeometry> shellSplitters{};
    std::vector<NodeSizeContract> nodeSizeContracts{};
    ScopeGeometry scopes{};
    ShellExtentRanges shellExtentRanges{};
    SizeContract viewportSizeContract{};
    float splitterThickness = 0.0F;
    float paneTabHeight = 0.0F;
    ui_runtime::LayoutScale uiScale;
    SizeTier sizeTier = SizeTier::UsableMinimum;
};

struct DockTargetGeometry {
    SceneDockTarget target;
    LogicalRect visibleRect;
    LogicalRect hitRect;
    bool enabled = true;
};

struct BottomStripCoverageTargetGeometry {
    BottomStripCoverage coverage;
    LogicalRect visibleRect;
    LogicalRect hitRect;
    bool enabled = true;
};

struct SplitRatioRequest {
    const Layout& layout;
    const Geometry& geometry;
    NodeId splitNode;
    LogicalPoint pointer;
    SizeTier sizeTier = SizeTier::UsableMinimum;
};

struct ShellResizeRequest {
    const Geometry& geometry;
    ShellSplitter splitter = ShellSplitter::RightSide;
    LogicalPoint pointer;
};

struct EdgeSplitRequest {
    const FrozenPaneRegistry& paneRegistry;
    const SceneWorkspaceAnchors& anchors;
    const Geometry& geometry;
    NodeId sourceGroup;
    const PaneStableKey& movingPane;
    SceneDockEdgeTarget target;
    bool moveEntireGroup = false;
};

struct SplitPlan {
    NodeId targetNode;
    SplitAxis axis = SplitAxis::LeftRight;
    float firstChildRatio = 0.5F;
};

struct EqualPaneSplit {
    SplitAxis axis = SplitAxis::LeftRight;
    bool requiresAlignedAncestorReflow = false;
    SplitPlacement leafPlacement = SplitPlacement::After;
    NodeId leafTarget;
    float firstChildRatio = 0.5F;
    float requiredAxisLength = 0.0F;
};

struct DockPreviewGeometry {
    LogicalRect affectedRect{};
    LogicalRect incomingRect{};
    std::optional<LogicalRect> bottomStripRect{};
    std::vector<LogicalRect> neighborRects{};
    std::vector<LogicalRect> splitterRects{};
    std::optional<SplitAxis> splitterAxis{};
};

struct CandidateUnavailable {};

using GeometryCandidate = std::variant<Geometry, CandidateUnavailable>;
using SplitCandidate = std::variant<SplitPlan, CandidateUnavailable>;
using EqualPaneSplitCandidate = std::variant<EqualPaneSplit, CandidateUnavailable>;

[[nodiscard]] auto SolveTreeGeometry(const Layout& layout, NodeId root, LogicalRect rootRect,
                                     float splitterThickness) -> Result<TreeGeometry>;

[[nodiscard]] auto SolveGeometry(const GeometryRequest& request) -> Result<Geometry>;

[[nodiscard]] auto SolveCandidateGeometry(const GeometryRequest& request)
    -> Result<GeometryCandidate>;

[[nodiscard]] auto ResolveDockTargets(const Geometry& geometry,
                                      std::span<const SceneDockTarget> publishedTargets)
    -> Result<std::vector<DockTargetGeometry>>;

[[nodiscard]] auto
ResolveBottomStripCoverageTargets(const Geometry& geometry,
                                  std::span<const BottomStripCoverage> publishedCoverages)
    -> Result<std::vector<BottomStripCoverageTargetGeometry>>;

[[nodiscard]] auto ResolveSplitRatio(const SplitRatioRequest& request) -> Result<float>;

[[nodiscard]] auto ResolveShellExtent(const ShellResizeRequest& request) -> Result<float>;

[[nodiscard]] auto ResolveSideWidth(const SceneWorkspaceAnchors& anchors, const Geometry& geometry,
                                    SceneDockEdge edge) -> Result<float>;

[[nodiscard]] auto ResolveSidePreferredWidth(const SceneWorkspaceAnchors& anchors,
                                             const Geometry& geometry, SceneDockEdge edge,
                                             const SizeContract& columnContract) -> Result<float>;

[[nodiscard]] auto ResolveEdgeSplit(const EdgeSplitRequest& request) -> Result<SplitCandidate>;

[[nodiscard]] auto ResolveDetachedSplit(const Geometry& geometry,
                                        const FrozenPaneRegistry& paneRegistry,
                                        const PaneStableKey& movingPane, NodeId targetGroup,
                                        SceneDockPlacement placement) -> Result<SplitPlan>;

[[nodiscard]] auto ResolveEqualPaneSplit(const Layout& layout, const Geometry& geometry,
                                         const FrozenPaneRegistry& paneRegistry,
                                         const PaneStableKey& movingPane, NodeId targetGroup,
                                         SceneDockPlacement placement,
                                         bool moveEntireSourceGroup = false)
    -> Result<EqualPaneSplitCandidate>;

[[nodiscard]] auto ResolveDockPreviewGeometry(const Layout& candidate,
                                              const Geometry& candidateGeometry,
                                              NodeId incomingGroup) -> Result<DockPreviewGeometry>;

} // namespace duct::editor::workspace
