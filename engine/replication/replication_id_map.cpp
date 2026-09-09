#include "engine/replication/replication_id_map.h"

#include <limits>
#include <string>

namespace duct::replication {

auto IdMap::Allocate(ecs::EntityHandle entity) -> Result<networking::NetworkEntityId> {
    if (nextId_.Value() == 0 || nextId_.Value() == std::numeric_limits<std::uint32_t>::max()) {
        return Result<networking::NetworkEntityId>::Err(ErrorCode::InvalidData,
                                                        "NetworkEntityId allocator exhausted",
                                                        duct::ErrorSubsystem::Networking);
    }
    const auto id = nextId_;
    auto insertResult = Insert(id, entity);
    if (insertResult.IsErr()) {
        return Result<networking::NetworkEntityId>::Err(std::move(insertResult).TakeError());
    }
    nextId_ = networking::NetworkEntityId{nextId_.Value() + 1};
    return Result<networking::NetworkEntityId>::Ok(id);
}

auto IdMap::Insert(networking::NetworkEntityId networkId, ecs::EntityHandle entity)
    -> Result<void> {
    if (networkId == networking::kInvalidNetworkEntityId) {
        return Result<void>::Err(ErrorCode::InvalidData, "NetworkEntityId 0 is reserved as invalid",
                                 duct::ErrorSubsystem::Networking);
    }
    if (entity.IsNull()) {
        return Result<void>::Err(ErrorCode::EntityNotFound, "Cannot map a null ECS entity",
                                 duct::ErrorSubsystem::Networking);
    }
    if (networkToEntity_.contains(networkId)) {
        return Result<void>::Err(ErrorCode::AlreadyExists, "NetworkEntityId is already mapped",
                                 duct::ErrorSubsystem::Networking);
    }
    if (entityToNetwork_.contains(entity)) {
        return Result<void>::Err(ErrorCode::AlreadyExists, "ECS entity is already mapped",
                                 duct::ErrorSubsystem::Networking);
    }

    networkToEntity_.emplace(networkId, entity);
    entityToNetwork_.emplace(entity, networkId);
    entries_.push_back(IdMapEntry{.networkId = networkId, .entity = entity});
    return Result<void>::Ok();
}

auto IdMap::Resolve(networking::NetworkEntityId networkId) const
    -> Result<ecs::EntityHandle> {
    auto it = networkToEntity_.find(networkId);
    if (it == networkToEntity_.end()) {
        return Result<ecs::EntityHandle>::Err(ErrorCode::EntityNotFound,
                                              "NetworkEntityId is not mapped",
                                              duct::ErrorSubsystem::Networking);
    }
    return Result<ecs::EntityHandle>::Ok(it->second);
}

auto IdMap::Resolve(ecs::EntityHandle entity) const
    -> Result<networking::NetworkEntityId> {
    auto it = entityToNetwork_.find(entity);
    if (it == entityToNetwork_.end()) {
        return Result<networking::NetworkEntityId>::Err(ErrorCode::EntityNotFound,
                                                        "ECS entity is not mapped",
                                                        duct::ErrorSubsystem::Networking);
    }
    return Result<networking::NetworkEntityId>::Ok(it->second);
}

auto IdMap::Contains(networking::NetworkEntityId networkId) const noexcept -> bool {
    return networkToEntity_.contains(networkId);
}

auto IdMap::Entries() const noexcept -> std::span<const IdMapEntry> {
    return entries_;
}

void IdMap::Clear() noexcept {
    networkToEntity_.clear();
    entityToNetwork_.clear();
    entries_.clear();
    nextId_ = networking::NetworkEntityId{1};
}

} // namespace duct::replication
