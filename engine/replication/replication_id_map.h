#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/networking/network_ids.h"

#include <span>
#include <unordered_map>
#include <vector>

namespace duct::replication {

struct IdMapEntry {
    networking::NetworkEntityId networkId;
    ecs::EntityHandle entity;
};

/// Runtime-only map between session-scoped network ids and local ECS handles.
///
/// SceneEntityId is intentionally not stored here; it is used only by announce
/// packets to reconcile each peer's local EntityHandle.
///
/// Lifecycle contract (deliberate, not missing surface):
///   * `Allocate` hands out session ids from 1 upward and never returns 0
///     (reserved invalid) or UINT32_MAX; exhausting the range fails with
///     InvalidData instead of wrapping.
///   * There is no per-entry Remove: mappings are session-scoped and are dropped
///     only wholesale through `Clear()` at session teardown.
///   * `Clear()` resets the allocator, so a later session may reuse ids that a
///     previous session held.
class IdMap {
  public:
    /// Allocate the next session id for `entity`. Never returns 0 or
    /// UINT32_MAX; returns InvalidData when the allocator range is exhausted.
    [[nodiscard]] auto Allocate(ecs::EntityHandle entity) -> Result<networking::NetworkEntityId>;

    /// Map an explicit wire id (the announce path). Rejects id 0, null entities,
    /// and duplicates in either direction (AlreadyExists), keeping both index
    /// directions consistent.
    [[nodiscard]] auto Insert(networking::NetworkEntityId networkId, ecs::EntityHandle entity)
        -> Result<void>;
    [[nodiscard]] auto Resolve(networking::NetworkEntityId networkId) const
        -> Result<ecs::EntityHandle>;
    [[nodiscard]] auto Resolve(ecs::EntityHandle entity) const
        -> Result<networking::NetworkEntityId>;
    [[nodiscard]] auto Contains(networking::NetworkEntityId networkId) const noexcept -> bool;
    [[nodiscard]] auto Entries() const noexcept -> std::span<const IdMapEntry>;

    /// Drop every mapping and reset the allocator to 1. This is the only way a
    /// mapping leaves the map; ids may be reused by the next session.
    void Clear() noexcept;

  private:
    networking::NetworkEntityId nextId_{1};
    std::unordered_map<networking::NetworkEntityId, ecs::EntityHandle,
                       networking::NetworkEntityId::Hash>
        networkToEntity_;
    std::unordered_map<ecs::EntityHandle, networking::NetworkEntityId, ecs::EntityHandle::Hash>
        entityToNetwork_;
    std::vector<IdMapEntry> entries_;
};

} // namespace duct::replication
