#include "engine/replication/replication_component_set.h"

#include <algorithm>
#include <string>

namespace duct::replication {

auto ReplicationComponentSet::Contains(std::uint64_t typeHash) const noexcept -> bool {
    return std::find(registeredTypeHashes_.begin(), registeredTypeHashes_.end(), typeHash) !=
           registeredTypeHashes_.end();
}

auto ReplicationComponentSet::RegisteredTypeHashes() const noexcept
    -> std::span<const std::uint64_t> {
    return registeredTypeHashes_;
}

auto ReplicationComponentSet::GetReadOnlyInstance(const ecs::World& world, ecs::EntityHandle entity,
                                                  std::uint64_t typeHash) const
    -> Result<ecs::ComponentInstanceView> {
    if (!Contains(typeHash)) {
        return Result<ecs::ComponentInstanceView>::Err(
            ErrorCode::ComponentTypeNotFound,
            "ReplicationComponentSet: component type is not registered",
            duct::ErrorSubsystem::Networking);
    }
    auto result = inspectors_.GetInstance(world, entity, typeHash);
    if (result.IsErr()) {
        return Result<ecs::ComponentInstanceView>::Err(std::move(result).TakeError());
    }
    return result;
}

auto ReplicationComponentSet::GetMutableInstance(ecs::World& world, ecs::EntityHandle entity,
                                                 std::uint64_t typeHash) const
    -> Result<ecs::MutableComponentInstanceView> {
    if (!Contains(typeHash)) {
        return Result<ecs::MutableComponentInstanceView>::Err(
            ErrorCode::ComponentTypeNotFound,
            "ReplicationComponentSet: component type is not registered",
            duct::ErrorSubsystem::Networking);
    }
    auto result = editors_.GetInstance(world, entity, typeHash);
    if (result.IsErr()) {
        return Result<ecs::MutableComponentInstanceView>::Err(std::move(result).TakeError());
    }
    return result;
}

} // namespace duct::replication
