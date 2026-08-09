#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_dock_topology.h"

#include <optional>

namespace duct::dgui {

struct DguiDockExtentLimits {
    float minimum = 0.0F;
    std::optional<float> maximum;
};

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
