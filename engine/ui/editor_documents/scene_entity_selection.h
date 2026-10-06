#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"

#include <span>
#include <vector>

namespace duct::scene {
class World;
}

namespace duct::editor_documents {

/// Preserves selection order and removes entities with a selected ancestor.
[[nodiscard]] auto FilterSelectedRoots(const scene::World& world,
                                       std::span<const core::SceneEntityId> selected)
    -> Result<std::vector<core::SceneEntityId>>;

} // namespace duct::editor_documents
