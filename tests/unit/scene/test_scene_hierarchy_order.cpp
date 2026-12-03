#include "engine/ecs/world.h"
#include "engine/scene/scene_world.h"

#include <gtest/gtest.h>

namespace {

using duct::ecs::EntityHandle;

void ExpectChildren(const duct::scene::World& sceneWorld, EntityHandle parent,
                    std::initializer_list<EntityHandle> expected) {
    const auto children = sceneWorld.GetChildren(parent);
    ASSERT_EQ(children.size(), expected.size());
    std::size_t index = 0;
    for (const auto child : expected) {
        EXPECT_EQ(children[index], child);
        ++index;
    }
}

TEST(SceneHierarchyOrder, SetParentAtInsertsAtRequestedSiblingIndex) {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto first = sceneWorld.CreateEntity().Unwrap();
    const auto second = sceneWorld.CreateEntity().Unwrap();
    const auto inserted = sceneWorld.CreateEntity().Unwrap();

    ASSERT_TRUE(sceneWorld.SetParent(first, parent).IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(second, parent).IsOk());
    ASSERT_TRUE(sceneWorld.SetParentAt(inserted, parent, 1).IsOk());

    ExpectChildren(sceneWorld, parent, {first, inserted, second});
}

TEST(SceneHierarchyOrder, SetParentAtReordersWithinSameParent) {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto first = sceneWorld.CreateEntity().Unwrap();
    const auto second = sceneWorld.CreateEntity().Unwrap();
    const auto third = sceneWorld.CreateEntity().Unwrap();

    ASSERT_TRUE(sceneWorld.SetParent(first, parent).IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(second, parent).IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(third, parent).IsOk());
    ASSERT_TRUE(sceneWorld.SetParentAt(third, parent, 0).IsOk());

    ExpectChildren(sceneWorld, parent, {third, first, second});
}

TEST(SceneHierarchyOrder, OutOfRangeInsertionLeavesHierarchyUnchanged) {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    const auto oldParent = sceneWorld.CreateEntity().Unwrap();
    const auto newParent = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();

    ASSERT_TRUE(sceneWorld.SetParent(child, oldParent).IsOk());
    auto result = sceneWorld.SetParentAt(child, newParent, 1);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(sceneWorld.GetParent(child), oldParent);
    ExpectChildren(sceneWorld, oldParent, {child});
    ExpectChildren(sceneWorld, newParent, {});
}

TEST(SceneHierarchyOrder, RootSlotUsesOrderAfterRemoval) {
    duct::ecs::World world;
    duct::scene::World scene{world};
    const auto a = scene.CreateEntity().Unwrap();
    const auto b = scene.CreateEntity().Unwrap();
    const auto c = scene.CreateEntity().Unwrap();

    ASSERT_TRUE(scene.ClearParentAt(a, 2).IsOk());
    EXPECT_EQ(scene.GetRootEntities(), (std::vector{b, c, a}));
    ASSERT_TRUE(scene.SetParent(c, a).IsOk());
    const auto rejected = scene.ClearParentAt(c, 3);
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(scene.GetParent(c), a);
    ASSERT_TRUE(scene.ClearParentAt(c, 1).IsOk());
    EXPECT_EQ(scene.GetRootEntities(), (std::vector{b, c, a}));
}

} // namespace
