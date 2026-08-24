#pragma once

#include "editor_pane_registry.h"
#include "editor_scene_pane_keys.h"

namespace duct::editor {

class EditorScenePaneFrameContext;

[[nodiscard]] auto RegisterEditorScenePanes(EditorPaneRegistry& registry,
                                            EditorScenePaneFrameContext& frameContext)
    -> Result<SceneWorkspacePaneKeys>;

} // namespace duct::editor
