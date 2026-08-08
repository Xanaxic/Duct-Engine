#pragma once

#include "editor-app/app/product/projection/editor_scene_controls_projector.h"
#include "engine/core/error/result.h"

#include <span>

namespace duct::editor {

class EditorToolManager;

[[nodiscard]] auto DispatchEditorToolboxIntents(EditorSceneControlsUiState& state,
                                                std::span<const EditorToolboxPaneIntent> intents,
                                                EditorToolManager& tools) -> Result<void>;
[[nodiscard]] auto
DispatchEditorSceneContextToolbarIntents(std::span<const EditorContextToolbarIntent> intents)
    -> Result<void>;

} // namespace duct::editor
