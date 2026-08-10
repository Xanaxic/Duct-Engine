#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_dock_topology.h"

#include <vector>

namespace duct::dgui {

struct DguiDockSplitConstraint {
    DguiDockSemanticNodeId node;
    DguiDockExtentLimits first;
    DguiDockExtentLimits second;
};

struct DguiDockResolvedSplitExtents {
    float availableExtent = 0.0F;
    float firstMinimum = 0.0F;
    float secondMinimum = 0.0F;
    float firstMaximum = 0.0F;
    float secondMaximum = 0.0F;
    bool minimumsCompressed = false;
};

/// Validate the static width/height limits submitted for a dock pane.
[[nodiscard]] auto
ValidateDguiDockPaneSizeConstraints(const DguiDockPaneSizeConstraints& constraints) -> Result<void>;

/// Validate optional semantic-node overrides. Each present axis is a complete replacement for the
/// limits derived from the node's panes/subtrees.
[[nodiscard]] auto
ValidateDguiDockNodeSizeConstraints(const DguiDockNodeSizeConstraints& constraints) -> Result<void>;

/// Project pane constraints and semantic-node overrides through the topology. The returned split
/// limits are ordered exactly like the snapshot's split nodes and are the sole input to native
/// SizeRef clamping.
[[nodiscard]] auto ResolveDguiDockTopologySplitConstraints(const DguiDockTopologySnapshot& topology,
                                                           float dockingSeparatorSize)
    -> Result<std::vector<DguiDockSplitConstraint>>;

/// Resolve the common native window constraints for every tab in one semantic leaf.
///
/// A dock leaf is one native resizable region, so all of its tabs must submit the same aggregate
/// limits to the native docking host. Minimums are unioned by taking the largest requirement;
/// maximums are intersected. If an arbitrary tab merge creates an empty intersection, the minimum
/// wins and the maximum contracts to that minimum. Invalid static topology still returns Err.
[[nodiscard]] auto ResolveDguiDockLeafSizeConstraints(const DguiDockTopologySnapshot& topology,
                                                      DguiDockSemanticNodeId leaf)
    -> Result<DguiDockPaneSizeConstraints>;

/// Resolve nominal split limits against the current available extent.
///
/// Geometry is a total function: negative or non-finite transient extent is treated as zero. When
/// the two nominal minimums do not fit, both are compressed by the same available/sum ratio.
/// Maximums do not participate in that compressed case. Only invalid static limit data returns
/// Err.
[[nodiscard]] auto ResolveDguiDockSplitExtents(float availableExtent,
                                               const DguiDockExtentLimits& first,
                                               const DguiDockExtentLimits& second)
    -> Result<DguiDockResolvedSplitExtents>;

} // namespace duct::dgui
