#pragma once

#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "engine/core/error/result.h"

#include <span>

namespace duct::editor_framework {
struct EditContext;
} // namespace duct::editor_framework

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

[[nodiscard]] auto DispatchEditorHierarchyIntents(
    EditorHierarchyUiState& state, const EditorHierarchyProjection& projection,
    std::span<const EditorSceneHierarchyIntent> intents, scene::SceneWorld& sceneWorld,
    editor_framework::EditContext& editContext, EditorHierarchyCapabilities capabilities = {})
    -> Result<void>;

} // namespace duct::editor
