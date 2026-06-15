#include "engine/scene/transform_dirty.h"

#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"

namespace duct::scene {

auto MarkTransformDirty(ecs::World& world, ecs::EntityHandle entity) -> duct::Result<void> {
    if (!world.IsEntityValid(entity)) {
        return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound,
                                       "Entity not found or invalid");
    }
    auto* dirty = world.TryGetComponent<TransformDirty>(entity);
    if (dirty == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentRequired,
                                       "TransformDirty component required");
    }
    auto queueResult = world.GetSingleton<TransformDirtyQueue>();
    if (queueResult.IsErr()) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentRequired,
                                       "TransformDirtyQueue singleton required");
    }
    dirty->value = true;
    auto& queue = queueResult.Unwrap().get();
    if (queue.queued.insert(entity).second) {
        queue.entities.push_back(entity);
    }
    return duct::Result<void>::Ok();
}

} // namespace duct::scene
