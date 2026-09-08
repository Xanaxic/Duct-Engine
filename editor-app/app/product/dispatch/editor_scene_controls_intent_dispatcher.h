#pragma once

#include "editor-app/app/product/projection/editor_scene_controls_projector.h"
#include "engine/core/error/result.h"

#include <optional>
#include <span>

namespace duct::editor {

class SceneEditCoordinator;

[[nodiscard]] auto DispatchToolboxIntents(SceneControlsUiState& state,
                                                std::span<const ToolboxIntent> intents,
                                                SceneEditCoordinator& sceneEdit,
                                                std::optional<SceneTool> deckTool)
    -> Result<void>;
[[nodiscard]] auto
DispatchSceneContextToolbarIntents(std::span<const ContextToolbarIntent> intents)
    -> Result<void>;

} // namespace duct::editor
