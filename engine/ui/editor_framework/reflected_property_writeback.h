#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/entity_handle.h"

#include <cstdint>

namespace duct::core {
struct PropertyInfo;
} // namespace duct::core

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

/// Apply one reflected-property edit to a live component instance.
///
/// This is the shared editor writeback policy used by panels and command-based
/// editing: write through reflection, then re-enter scene dirty propagation for
/// Transform edits. Failures are returned to the caller; there is no fallback
/// write path.
[[nodiscard]] auto WriteReflectedProperty(const core::PropertyInfo& prop, void* instance,
                                          const void* newValue, scene::SceneWorld& sceneWorld,
                                          ecs::EntityHandle entity, std::uint64_t componentTypeHash)
    -> Result<void>;

} // namespace duct::editor
