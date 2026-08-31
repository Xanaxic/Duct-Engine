#include "world.h"

#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::ecs {

World::World() = default;

World::~World() {
    Clear();
}

World::World(World&&) noexcept = default;
World& World::operator=(World&&) noexcept = default;

auto World::CreateEntity() -> EntityHandle {
    auto e = registry_.create();
    ++entityCount_;
    return detail::FromEnttEntity(e);
}

auto World::DestroyEntity(EntityHandle entity) -> Result<void> {
    return DestroyEntities(std::span<const EntityHandle>(&entity, 1));
}

auto World::DestroyEntities(std::span<const EntityHandle> entities) -> Result<void> {
    std::unordered_set<EntityHandle, EntityHandle::Hash> unique;
    unique.reserve(entities.size());
    std::vector<entt::entity> enttEntities;
    enttEntities.reserve(entities.size());

    for (const auto entity : entities) {
        if (entity.index == 0) {
            return Result<void>::Err(ErrorCode::EntityNotFound, "Entity is null",
                                     duct::ErrorSubsystem::ECS);
        }
        const auto enttEntity = detail::ToEnttEntity(entity);
        if (!registry_.valid(enttEntity)) {
            return Result<void>::Err(ErrorCode::EntityNotFound, "Entity not found",
                                     duct::ErrorSubsystem::ECS);
        }
        if (!unique.insert(entity).second) {
            return Result<void>::Err(ErrorCode::AlreadyExists,
                                     "DestroyEntities received a duplicate entity",
                                     duct::ErrorSubsystem::ECS);
        }
        enttEntities.push_back(enttEntity);
    }

    // The complete validation above is the only fallible phase. EnTT destruction
    // and the count update are the non-fallible commit phase.
    for (const auto entity : enttEntities) {
        registry_.destroy(entity);
    }
    entityCount_ -= enttEntities.size();
    return Result<void>::Ok();
}

auto World::IsEntityValid(EntityHandle entity) const noexcept -> bool {
    if (entity.index == 0) {
        return false;
    }
    auto e = detail::ToEnttEntity(entity);
    return registry_.valid(e);
}

void World::Compact() {
    registry_.compact();
}

void World::Clear() {
    registry_.clear();
    entityCount_ = 0;
}

auto World::RegisterComponentStorage(entt::id_type storageId, ComponentTypeId type,
                                     std::string_view diagnosticName,
                                     ComponentInstanceAccessor instanceAccessor) -> Result<void> {
    if (instanceAccessor == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Component storage instance accessor must not be empty",
                                 duct::ErrorSubsystem::ECS);
    }
    if (const auto existing = componentStorageMetadata_.find(storageId);
        existing != componentStorageMetadata_.end()) {
        if (existing->second.type != type ||
            existing->second.instanceAccessor != instanceAccessor ||
            existing->second.diagnosticName != diagnosticName) {
            return Result<void>::Err(
                ErrorCode::ComponentTypeMismatch,
                "EnTT storage id is already mapped to conflicting ECS component metadata",
                duct::ErrorSubsystem::ECS);
        }
        return Result<void>::Ok();
    }

    if (const auto existing = componentTypeToStorage_.find(type);
        existing != componentTypeToStorage_.end() && existing->second != storageId) {
        return Result<void>::Err(
            ErrorCode::ComponentTypeMismatch,
            "ECS ComponentTypeId is already mapped to a different EnTT storage",
            duct::ErrorSubsystem::ECS);
    }

    componentStorageMetadata_.emplace(
        storageId, ComponentStorageMetadata{.type = type,
                                            .diagnosticName = std::string(diagnosticName),
                                            .instanceAccessor = instanceAccessor});
    componentTypeToStorage_.emplace(type, storageId);
    return Result<void>::Ok();
}

auto World::ForEachComponentOnEntity(
    EntityHandle entity, const std::function<Result<void>(const ComponentPresence&)>& visit) const
    -> Result<void> {
    if (!IsEntityValid(entity)) {
        return Result<void>::Err(ErrorCode::EntityNotFound, "Entity not found",
                                 duct::ErrorSubsystem::ECS);
    }
    if (!visit) {
        return Result<void>::Err(ErrorCode::InvalidData, "Component visitor must not be empty",
                                 duct::ErrorSubsystem::ECS);
    }

    const auto enttEntity = detail::ToEnttEntity(entity);
    const auto entityStorageId = registry_.storage<entt::entity>()->info().hash();
    for (auto&& [storageId, storage] : registry_.storage()) {
        if (storageId == entityStorageId) {
            continue;
        }
        if (!storage.contains(enttEntity)) {
            continue;
        }
        const auto metadata = componentStorageMetadata_.find(storageId);
        if (metadata == componentStorageMetadata_.end()) {
            return Result<void>::Err(ErrorCode::ComponentTypeNotFound,
                                     "Entity component storage has no ECS metadata (storage id " +
                                         std::to_string(storageId) + ")",
                                     duct::ErrorSubsystem::ECS);
        }
        const auto typeStorage = componentTypeToStorage_.find(metadata->second.type);
        if (typeStorage == componentTypeToStorage_.end() || typeStorage->second != storageId ||
            metadata->second.instanceAccessor == nullptr) {
            return Result<void>::Err(
                ErrorCode::ComponentTypeMismatch,
                "Entity component storage metadata has a conflicting ECS identity",
                duct::ErrorSubsystem::ECS);
        }
        const auto* instance = metadata->second.instanceAccessor(storage, enttEntity);
        if (instance == nullptr) {
            return Result<void>::Err(ErrorCode::ComponentTypeMismatch,
                                     "Entity component storage returned a null instance",
                                     duct::ErrorSubsystem::ECS);
        }
        auto visited = visit(ComponentPresence{.type = metadata->second.type,
                                               .diagnosticName = metadata->second.diagnosticName,
                                               .instance = instance});
        if (visited.IsErr()) {
            return visited;
        }
    }
    return Result<void>::Ok();
}

auto World::GetEntityCount() const noexcept -> std::size_t {
    return entityCount_;
}

} // namespace duct::ecs
