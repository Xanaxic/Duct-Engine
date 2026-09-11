#pragma once

#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "engine/core/error/result.h"

#include <span>

namespace duct::editor {

class SceneEditCoordinator;

[[nodiscard]] auto
DispatchHierarchyIntents(HierarchyUiState& state, const HierarchyProjection& projection,
                         std::span<const hierarchy::Intent> intents,
                         SceneEditCoordinator& sceneEdit, HierarchyCapabilities capabilities = {})
    -> Result<void>;

} // namespace duct::editor
