#pragma once

#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"

namespace duct::tests::scene {

inline auto EnsureTransformDirtyQueue(duct::ecs::World& world)
    -> duct::scene::TransformDirtyQueue& {
    auto queueResult = world.GetSingleton<duct::scene::TransformDirtyQueue>();
    if (queueResult.IsOk()) {
        return queueResult.Unwrap().get();
    }
    return world.SetSingleton<duct::scene::TransformDirtyQueue>();
}

inline void QueueTransformDirty(duct::ecs::World& world, duct::ecs::EntityHandle entity) {
    auto& queue = EnsureTransformDirtyQueue(world);
    if (queue.queued.insert(entity).second) {
        queue.entities.push_back(entity);
    }
}

[[nodiscard]] inline auto AddTransformDirty(duct::ecs::World& world,
                                            duct::ecs::EntityHandle entity) -> bool {
    auto dirtyResult = world.AddComponent<duct::scene::TransformDirty>(entity);
    if (dirtyResult.IsErr()) {
        return false;
    }
    QueueTransformDirty(world, entity);
    return true;
}

} // namespace duct::tests::scene
