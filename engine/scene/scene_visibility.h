#pragma once

#include "engine/core/identity/scene_entity_id.h"
#include "engine/scene/components/mesh_renderer.h"

#include <unordered_set>

namespace duct::scene {

// Combines persisted mesh visibility with borrowed per-view exclusions. Locking only affects
// picking.
[[nodiscard]] inline auto IsMeshVisible(
    const MeshRenderer& meshRenderer, core::SceneEntityId sceneId,
    const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>* hidden = nullptr)
    -> bool {
    return meshRenderer.visible && (hidden == nullptr || !hidden->contains(sceneId));
}

} // namespace duct::scene
