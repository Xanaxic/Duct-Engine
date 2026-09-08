#include "editor_workspace_size.h"

#include <cmath>

namespace duct::editor {

namespace {

[[nodiscard]] constexpr auto ExtentFitsWithin(const WorkspaceLogicalExtent& inner,
                                              const WorkspaceLogicalExtent& outer) noexcept
    -> bool {
    return inner.width <= outer.width && inner.height <= outer.height;
}

} // namespace

auto IsValidWorkspaceLogicalExtent(const WorkspaceLogicalExtent& extent) noexcept
    -> bool {
    return std::isfinite(extent.width) && std::isfinite(extent.height) && extent.width > 0.0F &&
           extent.height > 0.0F;
}

auto IsValidWorkspaceSizeContract(const WorkspaceSizeContract& contract) noexcept
    -> bool {
    return IsValidWorkspaceLogicalExtent(contract.ideal) &&
           IsValidWorkspaceLogicalExtent(contract.usableMinimum) &&
           IsValidWorkspaceLogicalExtent(contract.emergencyMinimum) &&
           ExtentFitsWithin(contract.emergencyMinimum, contract.usableMinimum) &&
           ExtentFitsWithin(contract.usableMinimum, contract.ideal);
}

} // namespace duct::editor
