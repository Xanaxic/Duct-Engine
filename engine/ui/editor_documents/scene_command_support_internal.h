#pragma once

// Module-private support for scene edit commands: resolving the SceneWorld from
// the command context and the shared create-command rollback/revert protocol.
// Command sources include this header; it is not part of the module's public API.

#include "engine/core/error/error.h"
#include "engine/core/error/result.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/ui/editor_framework/editor_command_context.h"

#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

namespace duct::scene {
class World;
} // namespace duct::scene

namespace duct::editor_documents::detail {

[[nodiscard]] auto FilterSelectedRoots(const scene::World& world,
                                       std::span<const core::SceneEntityId> selected)
    -> Result<std::vector<core::SceneEntityId>>;

/// Resolves the SceneWorld behind a SceneCommandContext. `commandName` prefixes
/// the diagnostic so each command keeps its own message identity.
[[nodiscard]] auto ResolveSceneWorld(editor_framework::ICommandContext& ctx,
                                     std::string_view commandName) -> Result<scene::World*>;

[[nodiscard]] auto FindSiblingIndex(const scene::World& world, ecs::EntityHandle parent,
                                    ecs::EntityHandle child, std::string_view commandName)
    -> Result<std::size_t>;

/// Destroys a half-built entity after a failed create-command apply. Returns
/// `error`, with a destroy failure attached as a related error.
[[nodiscard]] auto RollbackCreatedEntity(scene::World& world, ecs::EntityHandle entity, Error error)
    -> Result<void>;

/// Shared create-command revert: resolves the persistent id, refuses while the
/// entity owns children, then destroys it with `commandName` in diagnostics.
[[nodiscard]] auto RevertCreatedEntity(editor_framework::ICommandContext& ctx,
                                       core::SceneEntityId entityId, std::string_view commandName)
    -> Result<void>;

} // namespace duct::editor_documents::detail
