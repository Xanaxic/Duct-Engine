#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/scene/components/scene_unknown_component_store.h"
#include "engine/scene/components/transform.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace duct::ecs {
class World;
} // namespace duct::ecs

namespace duct::scene {

class SceneWorld {
  public:
    explicit SceneWorld(duct::ecs::World& world);

    [[nodiscard]] auto GetWorld() noexcept -> duct::ecs::World&;
    [[nodiscard]] auto GetWorld() const noexcept -> const duct::ecs::World&;

    // Creates an entity with a fresh persistent identity. Adds the standard
    // Transform/LocalToWorld/TransformDirty/SceneId components; on any failure
    // the half-built entity is rolled back and an error is returned so callers
    // never observe a partially constructed entity.
    [[nodiscard]] auto CreateEntity() -> duct::Result<duct::ecs::EntityHandle>;

    // Creates an entity bound to an existing persistent identity (load path).
    // Fails if the id is null or already present in this scene.
    [[nodiscard]] auto CreateEntityWithId(duct::core::SceneEntityId id)
        -> duct::Result<duct::ecs::EntityHandle>;

    [[nodiscard]] auto DestroyEntity(duct::ecs::EntityHandle entity) -> duct::Result<void>;

    // ── Persistent identity ──
    [[nodiscard]] auto GetSceneId(duct::ecs::EntityHandle entity) const
        -> std::optional<duct::core::SceneEntityId>;
    [[nodiscard]] auto FindBySceneId(duct::core::SceneEntityId id) const
        -> std::optional<duct::ecs::EntityHandle>;

    [[nodiscard]] auto MarkTransformDirty(duct::ecs::EntityHandle entity) -> duct::Result<void>;
    [[nodiscard]] auto SetTransform(duct::ecs::EntityHandle entity, Transform value)
        -> duct::Result<void>;

    [[nodiscard]] auto SetParent(duct::ecs::EntityHandle child, duct::ecs::EntityHandle parent)
        -> duct::Result<void>;
    // Reparents child and inserts it at siblingIndex in the destination
    // parent's resulting Children list. siblingIndex is interpreted after
    // removing child from its current position, so same-parent reorder is
    // deterministic. SetParent retains append semantics.
    [[nodiscard]] auto SetParentAt(duct::ecs::EntityHandle child, duct::ecs::EntityHandle parent,
                                   std::size_t siblingIndex) -> duct::Result<void>;
    [[nodiscard]] auto ClearParent(duct::ecs::EntityHandle child) -> duct::Result<void>;
    [[nodiscard]] auto GetParent(duct::ecs::EntityHandle entity) const
        -> std::optional<duct::ecs::EntityHandle>;
    [[nodiscard]] auto GetChildren(duct::ecs::EntityHandle entity) const
        -> std::vector<duct::ecs::EntityHandle>;

    [[nodiscard]] auto SetName(duct::ecs::EntityHandle entity, std::string name)
        -> duct::Result<void>;
    [[nodiscard]] auto GetName(duct::ecs::EntityHandle entity) const -> std::string;
    [[nodiscard]] auto FindByName(std::string_view name) const
        -> std::vector<duct::ecs::EntityHandle>;

    [[nodiscard]] auto SetTag(duct::ecs::EntityHandle entity, std::string tag)
        -> duct::Result<void>;
    [[nodiscard]] auto RemoveTag(duct::ecs::EntityHandle entity) -> duct::Result<void>;
    [[nodiscard]] auto FindByTag(std::string_view tag) const
        -> std::optional<duct::ecs::EntityHandle>;

    [[nodiscard]] auto RebuildIndices() -> duct::Result<void>;
    [[nodiscard]] auto GetSceneEntityCount() const -> std::size_t;

    // ── Unknown component records ──
    // Query the World singleton store; the only public surface for opaque
    // unknown-component payloads loaded from a scene file. A missing store is
    // a scene runtime mis-wire: debug/development assert, then treat as empty.
    [[nodiscard]] auto HasUnknownComponents(duct::core::SceneEntityId id) const -> bool;
    [[nodiscard]] auto GetUnknownComponents(duct::core::SceneEntityId id) const
        -> std::vector<UnknownComponentRecord>;

  private:
    [[nodiscard]] auto SetParentInternal(duct::ecs::EntityHandle child,
                                         duct::ecs::EntityHandle parent,
                                         std::optional<std::size_t> siblingIndex)
        -> duct::Result<void>;

    duct::ecs::World* world_ = nullptr;
    std::unordered_map<std::string, duct::ecs::EntityHandle, std::hash<std::string>,
                       std::equal_to<std::string>>
        tagIndex_;
    std::unordered_map<duct::core::SceneEntityId, duct::ecs::EntityHandle,
                       duct::core::SceneEntityIdHash>
        idToEntity_;
};

} // namespace duct::scene
