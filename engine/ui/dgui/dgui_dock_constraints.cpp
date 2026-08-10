#include "engine/ui/dgui/dgui_dock_constraints.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <string>

namespace duct::dgui {

namespace {

[[nodiscard]] auto ValidateLimits(const DguiDockExtentLimits& limits) noexcept -> bool {
    return std::isfinite(limits.minimum) && limits.minimum >= 0.0F &&
           (!limits.maximum.has_value() ||
            (std::isfinite(*limits.maximum) && *limits.maximum >= 0.0F &&
             *limits.maximum >= limits.minimum));
}

[[nodiscard]] constexpr auto LimitsForAxis(const DguiDockPaneSizeConstraints& constraints,
                                           DguiDockSplitAxis axis) noexcept
    -> const DguiDockExtentLimits& {
    return axis == DguiDockSplitAxis::Horizontal ? constraints.width : constraints.height;
}

[[nodiscard]] constexpr auto OverrideForAxis(const DguiDockNodeSizeConstraints& constraints,
                                             DguiDockSplitAxis axis) noexcept
    -> const std::optional<DguiDockExtentLimits>& {
    return axis == DguiDockSplitAxis::Horizontal ? constraints.width : constraints.height;
}

[[nodiscard]] auto FindNode(const DguiDockTopologySnapshot& topology,
                            DguiDockSemanticNodeId id) noexcept -> const DguiDockSemanticNode* {
    const auto found = std::ranges::find(topology.nodes, id, &DguiDockSemanticNode::id);
    return found == topology.nodes.end() ? nullptr : &*found;
}

[[nodiscard]] auto FindPane(const DguiDockTopologySnapshot& topology, DguiDockPaneId id) noexcept
    -> const DguiDockPaneTopology* {
    const auto found = std::ranges::find(topology.panes, id, &DguiDockPaneTopology::id);
    return found == topology.panes.end() ? nullptr : &*found;
}

[[nodiscard]] auto FindParent(const DguiDockTopologySnapshot& topology,
                              DguiDockSemanticNodeId child) noexcept
    -> const DguiDockSemanticNode* {
    const auto found = std::ranges::find_if(topology.nodes, [child](const auto& node) {
        const auto* split = std::get_if<DguiDockSplitNode>(&node.content);
        return split != nullptr && (split->firstChild == child || split->secondChild == child);
    });
    return found == topology.nodes.end() ? nullptr : &*found;
}

[[nodiscard]] auto CombineLimits(const DguiDockExtentLimits& first,
                                 const DguiDockExtentLimits& second, bool splitOnQueriedAxis,
                                 float separator) -> DguiDockExtentLimits {
    if (splitOnQueriedAxis) {
        DguiDockExtentLimits combined{.minimum = first.minimum + separator + second.minimum};
        if (first.maximum.has_value() && second.maximum.has_value()) {
            combined.maximum = *first.maximum + separator + *second.maximum;
        }
        return combined;
    }

    DguiDockExtentLimits combined{.minimum = std::max(first.minimum, second.minimum)};
    if (first.maximum.has_value() && second.maximum.has_value()) {
        combined.maximum = std::min(*first.maximum, *second.maximum);
    } else if (first.maximum.has_value()) {
        combined.maximum = first.maximum;
    } else if (second.maximum.has_value()) {
        combined.maximum = second.maximum;
    }
    if (combined.maximum.has_value() && *combined.maximum < combined.minimum) {
        // A user may tab or orthogonally dock panes whose independently valid ranges do not
        // intersect. The shared native region still needs one total answer: preserve the strongest
        // usability minimum and contract the preference maximum to that point.
        combined.maximum = combined.minimum;
    }
    return combined;
}

[[nodiscard]] auto ResolveNodeLimits(const DguiDockTopologySnapshot& topology,
                                     DguiDockSemanticNodeId nodeId, DguiDockSplitAxis queriedAxis,
                                     float separator) -> Result<DguiDockExtentLimits> {
    const auto* node = FindNode(topology, nodeId);
    if (node == nullptr) {
        return Result<DguiDockExtentLimits>::Err(
            ErrorCode::InvalidData, "DGUI dock constraint model references a missing node",
            ErrorSubsystem::Editor);
    }

    DguiDockExtentLimits limits{};
    if (const auto* leaf = std::get_if<DguiDockLeafNode>(&node->content)) {
        for (const auto paneId : leaf->tabs) {
            const auto* pane = FindPane(topology, paneId);
            if (pane == nullptr) {
                return Result<DguiDockExtentLimits>::Err(
                    ErrorCode::InvalidData, "DGUI dock constraint model references a missing pane",
                    ErrorSubsystem::Editor);
            }
            const auto& paneLimits = LimitsForAxis(pane->sizeConstraints, queriedAxis);
            limits.minimum = std::max(limits.minimum, paneLimits.minimum);
            if (paneLimits.maximum.has_value()) {
                limits.maximum = limits.maximum.has_value()
                                     ? std::min(*limits.maximum, *paneLimits.maximum)
                                     : paneLimits.maximum;
            }
        }
    } else if (const auto* split = std::get_if<DguiDockSplitNode>(&node->content)) {
        auto first = ResolveNodeLimits(topology, split->firstChild, queriedAxis, separator);
        if (first.IsErr()) {
            return first;
        }
        auto second = ResolveNodeLimits(topology, split->secondChild, queriedAxis, separator);
        if (second.IsErr()) {
            return second;
        }
        limits = CombineLimits(first.Unwrap(), second.Unwrap(), split->axis == queriedAxis,
                               split->axis == queriedAxis ? separator : 0.0F);
    } else {
        return Result<DguiDockExtentLimits>::Err(ErrorCode::InvalidData,
                                                 "DGUI dock constraint node content is invalid",
                                                 ErrorSubsystem::Editor);
    }

    if (const auto& overrideLimits = OverrideForAxis(node->sizeConstraints, queriedAxis);
        overrideLimits.has_value()) {
        limits = *overrideLimits;
    }
    if (limits.maximum.has_value() && *limits.maximum < limits.minimum) {
        limits.maximum = limits.minimum;
    }
    if (!ValidateLimits(limits)) {
        return Result<DguiDockExtentLimits>::Err(
            ErrorCode::InvalidData,
            "DGUI dock constraint model resolves a maximum below its minimum",
            ErrorSubsystem::Editor);
    }
    return Result<DguiDockExtentLimits>::Ok(limits);
}

void ApplyEquivalentAncestorOverrides(const DguiDockTopologySnapshot& topology,
                                      DguiDockSemanticNodeId leaf, DguiDockSplitAxis queriedAxis,
                                      DguiDockExtentLimits& limits) noexcept {
    const DguiDockSemanticNode* current = FindNode(topology, leaf);
    while (current != nullptr) {
        const DguiDockSemanticNode* parent = FindParent(topology, current->id);
        const auto* split =
            parent != nullptr ? std::get_if<DguiDockSplitNode>(&parent->content) : nullptr;
        if (split == nullptr || split->axis == queriedAxis) {
            return;
        }
        const auto& overrideLimits = OverrideForAxis(parent->sizeConstraints, queriedAxis);
        if (overrideLimits.has_value()) {
            limits = *overrideLimits;
        }
        current = parent;
    }
}

} // namespace

auto ValidateDguiDockPaneSizeConstraints(const DguiDockPaneSizeConstraints& constraints)
    -> Result<void> {
    if (!ValidateLimits(constraints.width) || !ValidateLimits(constraints.height)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DGUI dock pane limits require finite non-negative minimums and maximums with "
            "minimum <= maximum",
            ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto ValidateDguiDockNodeSizeConstraints(const DguiDockNodeSizeConstraints& constraints)
    -> Result<void> {
    if ((constraints.width.has_value() && !ValidateLimits(*constraints.width)) ||
        (constraints.height.has_value() && !ValidateLimits(*constraints.height))) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DGUI dock node overrides require finite non-negative minimums and maximums with "
            "minimum <= maximum",
            ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto ResolveDguiDockTopologySplitConstraints(const DguiDockTopologySnapshot& topology,
                                             float dockingSeparatorSize)
    -> Result<std::vector<DguiDockSplitConstraint>> {
    if (!std::isfinite(dockingSeparatorSize) || dockingSeparatorSize < 0.0F) {
        return Result<std::vector<DguiDockSplitConstraint>>::Err(
            ErrorCode::InvalidData,
            "DGUI dock constraint projection requires a finite non-negative separator size",
            ErrorSubsystem::Editor);
    }
    auto validTopology = ValidateDguiDockTopology(topology);
    if (validTopology.IsErr()) {
        return Result<std::vector<DguiDockSplitConstraint>>::Err(
            std::move(validTopology).TakeError());
    }

    std::vector<DguiDockSplitConstraint> constraints;
    constraints.reserve(topology.nodes.size());
    for (const auto& node : topology.nodes) {
        const auto* split = std::get_if<DguiDockSplitNode>(&node.content);
        if (split == nullptr) {
            continue;
        }
        auto first =
            ResolveNodeLimits(topology, split->firstChild, split->axis, dockingSeparatorSize);
        if (first.IsErr()) {
            return Result<std::vector<DguiDockSplitConstraint>>::Err(std::move(first).TakeError());
        }
        auto second =
            ResolveNodeLimits(topology, split->secondChild, split->axis, dockingSeparatorSize);
        if (second.IsErr()) {
            return Result<std::vector<DguiDockSplitConstraint>>::Err(std::move(second).TakeError());
        }
        constraints.push_back({
            .node = node.id,
            .first = first.Unwrap(),
            .second = second.Unwrap(),
        });
    }
    return Result<std::vector<DguiDockSplitConstraint>>::Ok(std::move(constraints));
}

auto ResolveDguiDockLeafSizeConstraints(const DguiDockTopologySnapshot& topology,
                                        DguiDockSemanticNodeId leaf)
    -> Result<DguiDockPaneSizeConstraints> {
    auto valid = ValidateDguiDockTopology(topology);
    if (valid.IsErr()) {
        return Result<DguiDockPaneSizeConstraints>::Err(std::move(valid).TakeError());
    }
    const auto* node = FindNode(topology, leaf);
    if (node == nullptr || !std::holds_alternative<DguiDockLeafNode>(node->content)) {
        return Result<DguiDockPaneSizeConstraints>::Err(
            ErrorCode::InvalidData,
            "DGUI dock leaf constraint resolution requires an existing semantic leaf",
            ErrorSubsystem::Editor);
    }

    auto width = ResolveNodeLimits(topology, leaf, DguiDockSplitAxis::Horizontal, 0.0F);
    if (width.IsErr()) {
        return Result<DguiDockPaneSizeConstraints>::Err(std::move(width).TakeError());
    }
    auto height = ResolveNodeLimits(topology, leaf, DguiDockSplitAxis::Vertical, 0.0F);
    if (height.IsErr()) {
        return Result<DguiDockPaneSizeConstraints>::Err(std::move(height).TakeError());
    }
    DguiDockPaneSizeConstraints constraints{
        .width = width.Unwrap(),
        .height = height.Unwrap(),
    };
    ApplyEquivalentAncestorOverrides(topology, leaf, DguiDockSplitAxis::Horizontal,
                                     constraints.width);
    ApplyEquivalentAncestorOverrides(topology, leaf, DguiDockSplitAxis::Vertical,
                                     constraints.height);
    return Result<DguiDockPaneSizeConstraints>::Ok(constraints);
}

auto ResolveDguiDockSplitExtents(float availableExtent, const DguiDockExtentLimits& first,
                                 const DguiDockExtentLimits& second)
    -> Result<DguiDockResolvedSplitExtents> {
    if (!ValidateLimits(first) || !ValidateLimits(second)) {
        return Result<DguiDockResolvedSplitExtents>::Err(
            ErrorCode::InvalidData,
            "DGUI dock split limits require finite non-negative minimums and maximums with "
            "minimum <= maximum",
            ErrorSubsystem::Editor);
    }

    const float available =
        std::isfinite(availableExtent) && availableExtent > 0.0F ? availableExtent : 0.0F;
    const double minimumSum =
        static_cast<double>(first.minimum) + static_cast<double>(second.minimum);
    const bool compressed = static_cast<double>(available) < minimumSum;

    float firstMinimum = first.minimum;
    float secondMinimum = second.minimum;
    if (compressed) {
        const double scale = minimumSum > 0.0 ? static_cast<double>(available) / minimumSum : 0.0;
        firstMinimum = static_cast<float>(static_cast<double>(first.minimum) * scale);
        secondMinimum = static_cast<float>(static_cast<double>(second.minimum) * scale);
    }

    const float firstMaximum = compressed ? available
                                          : std::min(first.maximum.value_or(available),
                                                     std::max(0.0F, available - secondMinimum));
    const float secondMaximum = compressed ? available
                                           : std::min(second.maximum.value_or(available),
                                                      std::max(0.0F, available - firstMinimum));

    return Result<DguiDockResolvedSplitExtents>::Ok({
        .availableExtent = available,
        .firstMinimum = firstMinimum,
        .secondMinimum = secondMinimum,
        .firstMaximum = firstMaximum,
        .secondMaximum = secondMaximum,
        .minimumsCompressed = compressed,
    });
}

} // namespace duct::dgui
