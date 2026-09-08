#pragma once

#include "editor_pane_registry.h"
#include "editor_scene_pane_keys.h"

namespace duct::editor {

class ScenePaneFrameContext;

[[nodiscard]] auto RegisterScenePanes(PaneRegistry& registry,
                                            ScenePaneFrameContext& frameContext)
    -> Result<SceneWorkspacePaneKeys>;

} // namespace duct::editor
