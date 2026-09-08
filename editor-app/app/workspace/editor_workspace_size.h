#pragma once

namespace duct::editor {

struct WorkspaceLogicalExtent {
    float width = 0.0F;
    float height = 0.0F;
};

struct WorkspaceSizeContract {
    WorkspaceLogicalExtent ideal;
    WorkspaceLogicalExtent usableMinimum;
    WorkspaceLogicalExtent emergencyMinimum;
};

[[nodiscard]] auto
IsValidWorkspaceLogicalExtent(const WorkspaceLogicalExtent& extent) noexcept -> bool;

[[nodiscard]] auto
IsValidWorkspaceSizeContract(const WorkspaceSizeContract& contract) noexcept -> bool;

} // namespace duct::editor
