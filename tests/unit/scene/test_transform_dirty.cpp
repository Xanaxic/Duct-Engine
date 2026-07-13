#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/transform_dirty.h"

#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

using duct::ecs::World;
using duct::scene::Transform;
using duct::scene::TransformDirty;
using duct::scene::TransformDirtyQueue;

TEST(MarkTransformDirty, MarksAndQueuesWhenPrerequisitesPresent) {
    World world;
    auto& queue = world.SetSingleton<TransformDirtyQueue>();
    auto e = world.CreateEntity();
    (void)world.AddComponent<Transform>(e);
    (void)world.AddComponent<TransformDirty>(e, TransformDirty{false});

    ASSERT_TRUE(duct::scene::MarkTransformDirty(world, e).IsOk());
    EXPECT_TRUE(world.GetComponent<TransformDirty>(e).Unwrap().get().value);
    ASSERT_EQ(queue.entities.size(), 1U);
    EXPECT_EQ(queue.entities.front(), e);
}

TEST(MarkTransformDirty, MissingTransformDirtyComponentIsComponentRequired) {
    World world;
    world.SetSingleton<TransformDirtyQueue>();
    auto e = world.CreateEntity();
    (void)world.AddComponent<Transform>(e); // no TransformDirty

    auto r = duct::scene::MarkTransformDirty(world, e);
    ASSERT_TRUE(r.IsErr());
    EXPECT_EQ(r.GetError().Code(), duct::ErrorCode::ComponentRequired);
}

TEST(MarkTransformDirty, MissingQueueSingletonIsComponentRequired) {
    World world; // no TransformDirtyQueue singleton
    auto e = world.CreateEntity();
    (void)world.AddComponent<Transform>(e);
    (void)world.AddComponent<TransformDirty>(e, TransformDirty{false});

    auto r = duct::scene::MarkTransformDirty(world, e);
    ASSERT_TRUE(r.IsErr());
    EXPECT_EQ(r.GetError().Code(), duct::ErrorCode::ComponentRequired);
}

TEST(MarkTransformDirty, InvalidEntityIsEntityNotFound) {
    World world;
    world.SetSingleton<TransformDirtyQueue>();
    auto e = world.CreateEntity();
    ASSERT_TRUE(world.DestroyEntity(e).IsOk());

    auto r = duct::scene::MarkTransformDirty(world, e);
    ASSERT_TRUE(r.IsErr());
    EXPECT_EQ(r.GetError().Code(), duct::ErrorCode::EntityNotFound);
}
