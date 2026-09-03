#pragma once

#include "editor-app/app/product/projection/editor_scene_controls_projector.h"
#include "engine/core/error/result.h"

#include <optional>
#include <span>

namespace duct::editor {

class EditorSceneEditCoordinator;

[[nodiscard]] auto DispatchEditorToolboxIntents(EditorSceneControlsUiState& state,
                                                std::span<const EditorToolboxIntent> intents,
                                                EditorSceneEditCoordinator& sceneEdit,
                                                std::optional<EditorSceneTool> deckTool)
    -> Result<void>;
[[nodiscard]] auto
DispatchEditorSceneContextToolbarIntents(std::span<const EditorContextToolbarIntent> intents)
    -> Result<void>;

} // namespace duct::editor
