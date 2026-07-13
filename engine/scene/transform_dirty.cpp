#include "engine/scene/transform_dirty.h"

#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"

namespace duct::scene {

auto ValidateTransformDirtyTarget(ecs::World& world, ecs::EntityHandle entity)
    -> duct::Result<void> {
    if (!world.IsEntityValid(entity)) {
        return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound,
                                       "Entity not found or invalid",
                                       duct::ErrorSubsystem::Application);
    }
    if (world.TryGetComponent<TransformDirty>(entity) == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentRequired,
                                       "TransformDirty component required",
                                       duct::ErrorSubsystem::Application);
    }
    auto queueResult = world.GetSingleton<TransformDirtyQueue>();
    if (queueResult.IsErr()) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentRequired,
                                       "TransformDirtyQueue singleton required",
                                       duct::ErrorSubsystem::Application);
    }
    return duct::Result<void>::Ok();
}

auto MarkTransformDirty(ecs::World& world, ecs::EntityHandle entity) -> duct::Result<void> {
    if (auto valid = ValidateTransformDirtyTarget(world, entity); valid.IsErr()) {
        return valid;
    }
    auto* dirty = world.TryGetComponent<TransformDirty>(entity);
    auto queueResult = world.GetSingleton<TransformDirtyQueue>();
    dirty->value = true;
    auto& queue = queueResult.Unwrap().get();
    if (queue.queued.insert(entity).second) {
        queue.entities.push_back(entity);
    }
    return duct::Result<void>::Ok();
}

} // namespace duct::scene
