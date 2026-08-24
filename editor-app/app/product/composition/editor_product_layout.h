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

[[nodiscard]] auto ResolveEditorProductLayout(float width, float height, float uiScale)
    -> Result<EditorProductLayout>;

} // namespace duct::editor
