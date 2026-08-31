#pragma once

namespace duct::editor {

struct EditorWorkspaceLogicalExtent {
    float width = 0.0F;
    float height = 0.0F;
};

struct EditorWorkspaceSizeContract {
    EditorWorkspaceLogicalExtent ideal;
    EditorWorkspaceLogicalExtent usableMinimum;
    EditorWorkspaceLogicalExtent emergencyMinimum;
};

[[nodiscard]] auto
IsValidEditorWorkspaceLogicalExtent(const EditorWorkspaceLogicalExtent& extent) noexcept -> bool;

[[nodiscard]] auto
IsValidEditorWorkspaceSizeContract(const EditorWorkspaceSizeContract& contract) noexcept -> bool;

} // namespace duct::editor
