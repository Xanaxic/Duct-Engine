#pragma once

#include "editor_pane_registry.h"
#include "editor_scene_pane_keys.h"
#include "editor_scene_workspace_state.h"

namespace duct::editor {

struct SceneWorkspaceLayoutMetrics {
    workspace::LogicalExtent workspaceExtent;
    workspace::LogicalExtent viewportUsableMinimum;
    workspace::LogicalExtent toolStationUsableMinimum;
    float splitterThickness = 0.0F;
};

struct SceneWorkspaceDefaultLayout {
    workspace::Layout layout;
    SceneWorkspaceAnchors anchors;
};

[[nodiscard]] auto BuildDefaultSceneWorkspaceLayout(const FrozenPaneRegistry& paneRegistry,
                                                    const SceneWorkspacePaneKeys& paneKeys,
                                                    const SceneWorkspaceLayoutMetrics& metrics)
    -> Result<SceneWorkspaceDefaultLayout>;

} // namespace duct::editor
