#include "world.h"

#include <utility>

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
    if (entity.index == 0) {
        return Result<void>::Err(ErrorCode::EntityNotFound, "Entity is null",
                                 duct::ErrorSubsystem::ECS);
    }
    auto e = detail::ToEnttEntity(entity);
    if (!registry_.valid(e)) {
        return Result<void>::Err(ErrorCode::EntityNotFound, "Entity not found",
                                 duct::ErrorSubsystem::ECS);
    }
    registry_.destroy(e);
    --entityCount_;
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

auto World::GetEntityCount() const noexcept -> std::size_t {
    return entityCount_;
}

} // namespace duct::ecs
