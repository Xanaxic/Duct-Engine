#include "editor_workspace_size.h"

#include <cmath>

namespace duct::editor::workspace {

namespace {

[[nodiscard]] constexpr auto ExtentFitsWithin(const LogicalExtent& inner,
                                              const LogicalExtent& outer) noexcept -> bool {
    return inner.width <= outer.width && inner.height <= outer.height;
}

[[nodiscard]] auto MinimumExtent(const SizeContract& contract, SizeTier tier) noexcept
    -> const LogicalExtent& {
    return tier == SizeTier::UsableMinimum ? contract.usableMinimum : contract.emergencyMinimum;
}

} // namespace

auto IsValidLogicalExtent(const LogicalExtent& extent) noexcept -> bool {
    return std::isfinite(extent.width) && std::isfinite(extent.height) && extent.width > 0.0F &&
           extent.height > 0.0F;
}

auto IsValidSizeContract(const SizeContract& contract) noexcept -> bool {
    return IsValidLogicalExtent(contract.ideal) && IsValidLogicalExtent(contract.usableMinimum) &&
           IsValidLogicalExtent(contract.emergencyMinimum) &&
           ExtentFitsWithin(contract.emergencyMinimum, contract.usableMinimum) &&
           ExtentFitsWithin(contract.usableMinimum, contract.ideal);
}

auto AxisMinimum(const SizeContract& contract, SplitAxis axis, SizeTier tier) noexcept -> float {
    const auto& minimum = MinimumExtent(contract, tier);
    return axis == SplitAxis::LeftRight ? minimum.width : minimum.height;
}

auto AxisCrossMinimum(const SizeContract& contract, SplitAxis axis, SizeTier tier) noexcept
    -> float {
    const auto& minimum = MinimumExtent(contract, tier);
    return axis == SplitAxis::LeftRight ? minimum.height : minimum.width;
}

auto AxisLength(const LogicalRect& rect, SplitAxis axis) noexcept -> float {
    return axis == SplitAxis::LeftRight ? rect.width : rect.height;
}

auto AxisCrossLength(const LogicalRect& rect, SplitAxis axis) noexcept -> float {
    return axis == SplitAxis::LeftRight ? rect.height : rect.width;
}

} // namespace duct::editor::workspace
