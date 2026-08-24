#pragma once

#include "editor-app/app/workspace/editor_scene_workspace_layout_defaults.h"
#include "editor-app/app/workspace/editor_workspace_size.h"
#include "engine/core/error/result.h"

namespace duct::editor {

struct EditorProductLayout {
    EditorWorkspaceLogicalRect titleBar;
    EditorWorkspaceLogicalRect globalToolbar;
    EditorWorkspaceLogicalRect workspaceBackground;
    EditorWorkspaceLogicalRect contextToolbar;
    EditorWorkspaceLogicalRect workspace;
    EditorWorkspaceLogicalRect statusBar;
    EditorWorkspaceSizeContract viewportSizeContract;
    EditorSceneWorkspaceLayoutMetrics workspaceMetrics;
};

struct EditorResetConfirmationLayout {
    EditorWorkspaceLogicalRect modal;
    EditorWorkspaceLogicalRect header;
    EditorWorkspaceLogicalRect body;
    EditorWorkspaceLogicalRect footer;
};

[[nodiscard]] auto ResolveEditorProductLayout(float width, float height, float uiScale)
    -> Result<EditorProductLayout>;
[[nodiscard]] auto ResolveEditorResetConfirmationLayout(float originX, float originY, float uiScale)
    -> Result<EditorResetConfirmationLayout>;

} // namespace duct::editor
