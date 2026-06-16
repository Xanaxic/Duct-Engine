#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/networking/network_ids.h"

#include <span>
#include <unordered_map>
#include <vector>

namespace duct::replication {

struct ReplicationIdMapEntry {
    networking::NetworkEntityId networkId;
    ecs::EntityHandle entity;
};

/// Runtime-only map between session-scoped network ids and local ECS handles.
///
/// SceneEntityId is intentionally not stored here; it is used only by announce
/// packets to reconcile each peer's local EntityHandle.
class ReplicationIdMap {
public:
    [[nodiscard]] auto Allocate(ecs::EntityHandle entity)
        -> Result<networking::NetworkEntityId>;
    [[nodiscard]] auto Insert(networking::NetworkEntityId networkId,
                              ecs::EntityHandle entity) -> Result<void>;
    [[nodiscard]] auto Resolve(networking::NetworkEntityId networkId) const
        -> Result<ecs::EntityHandle>;
    [[nodiscard]] auto Resolve(ecs::EntityHandle entity) const
        -> Result<networking::NetworkEntityId>;
    [[nodiscard]] auto Contains(networking::NetworkEntityId networkId) const noexcept -> bool;
    [[nodiscard]] auto Entries() const noexcept -> std::span<const ReplicationIdMapEntry>;

    void Clear() noexcept;

private:
    networking::NetworkEntityId nextId_{1};
    std::unordered_map<networking::NetworkEntityId,
                       ecs::EntityHandle,
                       networking::NetworkEntityId::Hash> networkToEntity_;
    std::unordered_map<ecs::EntityHandle,
                       networking::NetworkEntityId,
                       ecs::EntityHandle::Hash> entityToNetwork_;
    std::vector<ReplicationIdMapEntry> entries_;
};

} // namespace duct::replication
