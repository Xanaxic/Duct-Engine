#pragma once

#include "editor_pane_registry.h"
#include "editor_scene_pane_keys.h"
#include "editor_scene_workspace_state.h"

namespace duct::editor {

struct EditorSceneWorkspaceLayoutMetrics {
    EditorWorkspaceLogicalExtent workspaceExtent;
    EditorWorkspaceLogicalExtent viewportUsableMinimum;
    EditorWorkspaceLogicalExtent toolStationUsableMinimum;
    float splitterThickness = 0.0F;
};

struct EditorSceneWorkspaceDefaultLayout {
    EditorWorkspaceLayout layout;
    SceneWorkspaceAnchors anchors;
};

[[nodiscard]] auto BuildDefaultSceneWorkspaceLayout(
    const FrozenEditorPaneRegistry& paneRegistry, const SceneWorkspacePaneKeys& paneKeys,
    const EditorSceneWorkspaceLayoutMetrics& metrics) -> Result<EditorSceneWorkspaceDefaultLayout>;

} // namespace duct::editor
