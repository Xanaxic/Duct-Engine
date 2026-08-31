#include "editor_workspace_size.h"

#include <cmath>

namespace duct::editor {

namespace {

[[nodiscard]] constexpr auto ExtentFitsWithin(const EditorWorkspaceLogicalExtent& inner,
                                              const EditorWorkspaceLogicalExtent& outer) noexcept
    -> bool {
    return inner.width <= outer.width && inner.height <= outer.height;
}

} // namespace

auto IsValidEditorWorkspaceLogicalExtent(const EditorWorkspaceLogicalExtent& extent) noexcept
    -> bool {
    return std::isfinite(extent.width) && std::isfinite(extent.height) && extent.width > 0.0F &&
           extent.height > 0.0F;
}

auto IsValidEditorWorkspaceSizeContract(const EditorWorkspaceSizeContract& contract) noexcept
    -> bool {
    return IsValidEditorWorkspaceLogicalExtent(contract.ideal) &&
           IsValidEditorWorkspaceLogicalExtent(contract.usableMinimum) &&
           IsValidEditorWorkspaceLogicalExtent(contract.emergencyMinimum) &&
           ExtentFitsWithin(contract.emergencyMinimum, contract.usableMinimum) &&
           ExtentFitsWithin(contract.usableMinimum, contract.ideal);
}

} // namespace duct::editor
