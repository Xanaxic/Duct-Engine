#include "editor_workspace_size.h"

#include <cmath>

namespace duct::editor::workspace {

namespace {

[[nodiscard]] constexpr auto ExtentFitsWithin(const LogicalExtent& inner,
                                              const LogicalExtent& outer) noexcept -> bool {
    return inner.width <= outer.width && inner.height <= outer.height;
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

} // namespace duct::editor::workspace
