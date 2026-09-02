#pragma once

#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "engine/core/error/result.h"

#include <span>

namespace duct::editor {

class EditorSceneEditCoordinator;

[[nodiscard]] auto DispatchEditorHierarchyIntents(
    EditorHierarchyUiState& state, const EditorHierarchyProjection& projection,
    std::span<const EditorSceneHierarchyIntent> intents, EditorSceneEditCoordinator& sceneEdit,
    EditorHierarchyCapabilities capabilities = {}) -> Result<void>;

} // namespace duct::editor
