#pragma once

#include "engine/core/identity/scene_entity_id.h"

namespace duct::scene {

// SceneId carries the stable persistent identity of a scene entity. It is pure
// data: SceneWorld mints the value on entity creation and serialization writes
// it to disk. Parent/child links, prefab overrides, save deltas, and editor
// references resolve through this id, never through the runtime EntityHandle or
// record order.
struct SceneId {
    duct::core::SceneEntityId value{};
};

} // namespace duct::scene
