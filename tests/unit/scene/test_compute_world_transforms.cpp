#include "engine/core/math/epsilon.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/scene/transform_dirty_test_helpers.h"

#include <cstddef>
#include <gtest/gtest.h>
#include <vector>

using namespace duct;
using duct::tests::scene::AddTransformDirty;

namespace {

auto FloatEq(float a, float b) -> bool {
    return duct::math::NearlyEqual(a, b, 0.0001F, 0.0001F);
}

} // namespace

TEST(SceneComputeWorldTransforms, SingleRootTranslation) {
    ecs::World world;
    auto e = world.CreateEntity();
    (void)world.AddComponent<scene::Transform>(e, duct::math::float3{1.0F, 2.0F, 3.0F},
                                               duct::math::Quat::Identity(),
                                               duct::math::float3{1.0F, 1.0F, 1.0F});
    (void)world.AddComponent<scene::LocalToWorld>(e);
    (void)AddTransformDirty(world, e);

    scene::ComputeWorldTransforms sys(world);
    sys.OnUpdate();

    auto& ltw = world.GetComponent<scene::LocalToWorld>(e).Unwrap().get();
    ASSERT_TRUE(FloatEq(ltw.matrix.m[3][0], 1.0F));
    ASSERT_TRUE(FloatEq(ltw.matrix.m[3][1], 2.0F));
    ASSERT_TRUE(FloatEq(ltw.matrix.m[3][2], 3.0F));
}

TEST(SceneComputeWorldTransforms, ParentChildHierarchy) {
    ecs::World world;

    auto parent = world.CreateEntity();
    (void)world.AddComponent<scene::Transform>(parent, duct::math::float3{10.0F, 0.0F, 0.0F},
                                               duct::math::Quat::Identity(),
                                               duct::math::float3{1.0F, 1.0F, 1.0F});
    (void)world.AddComponent<scene::LocalToWorld>(parent);
    (void)AddTransformDirty(world, parent);

    auto child = world.CreateEntity();
    (void)world.AddComponent<scene::Transform>(child, duct::math::float3{5.0F, 0.0F, 0.0F},
                                               duct::math::Quat::Identity(),
                                               duct::math::float3{1.0F, 1.0F, 1.0F});
    (void)world.AddComponent<scene::LocalToWorld>(child);
    (void)AddTransformDirty(world, child);
    (void)world.AddComponent<scene::Parent>(child, parent);

    // Link child in parent's children list
    (void)world.AddComponent<scene::Children>(parent);
    auto& children = world.GetComponent<scene::Children>(parent).Unwrap().get();
    children.entities.push_back(child);

    scene::ComputeWorldTransforms sys(world);
    sys.OnUpdate();

    auto& parentLtw = world.GetComponent<scene::LocalToWorld>(parent).Unwrap().get();
    ASSERT_TRUE(FloatEq(parentLtw.matrix.m[3][0], 10.0F));

    auto& childLtw = world.GetComponent<scene::LocalToWorld>(child).Unwrap().get();
    ASSERT_TRUE(FloatEq(childLtw.matrix.m[3][0], 15.0F));
}

TEST(SceneComputeWorldTransforms, ThreeLevelHierarchy) {
    ecs::World world;

    auto root = world.CreateEntity();
    (void)world.AddComponent<scene::Transform>(root, duct::math::float3{0.0F, 1.0F, 0.0F},
                                               duct::math::Quat::Identity(),
                                               duct::math::float3{1.0F, 1.0F, 1.0F});
    (void)world.AddComponent<scene::LocalToWorld>(root);
    (void)AddTransformDirty(world, root);
    (void)world.AddComponent<scene::Children>(root);

    auto mid = world.CreateEntity();
    (void)world.AddComponent<scene::Transform>(mid, duct::math::float3{0.0F, 1.0F, 0.0F},
                                               duct::math::Quat::Identity(),
                                               duct::math::float3{1.0F, 1.0F, 1.0F});
    (void)world.AddComponent<scene::LocalToWorld>(mid);
    (void)AddTransformDirty(world, mid);
    (void)world.AddComponent<scene::Parent>(mid, root);
    (void)world.AddComponent<scene::Children>(mid);

    auto leaf = world.CreateEntity();
    (void)world.AddComponent<scene::Transform>(leaf, duct::math::float3{0.0F, 1.0F, 0.0F},
                                               duct::math::Quat::Identity(),
                                               duct::math::float3{1.0F, 1.0F, 1.0F});
    (void)world.AddComponent<scene::LocalToWorld>(leaf);
    (void)AddTransformDirty(world, leaf);
    (void)world.AddComponent<scene::Parent>(leaf, mid);

    // Link children
    world.GetComponent<scene::Children>(root).Unwrap().get().entities.push_back(mid);
    world.GetComponent<scene::Children>(mid).Unwrap().get().entities.push_back(leaf);

    scene::ComputeWorldTransforms sys(world);
    sys.OnUpdate();

    auto& leafLtw = world.GetComponent<scene::LocalToWorld>(leaf).Unwrap().get();
    ASSERT_TRUE(FloatEq(leafLtw.matrix.m[3][1], 3.0F)); // 1+1+1
}

TEST(SceneComputeWorldTransforms, DirtyParentUpdatesCleanChild) {
    ecs::World world;

    auto parent = world.CreateEntity();
    (void)world.AddComponent<scene::Transform>(parent, duct::math::float3{2.0F, 0.0F, 0.0F},
                                               duct::math::Quat::Identity(),
                                               duct::math::float3{1.0F, 1.0F, 1.0F});
    (void)world.AddComponent<scene::LocalToWorld>(parent);
    (void)AddTransformDirty(world, parent);
    (void)world.AddComponent<scene::Children>(parent);

    auto child = world.CreateEntity();
    (void)world.AddComponent<scene::Transform>(child, duct::math::float3{3.0F, 0.0F, 0.0F},
                                               duct::math::Quat::Identity(),
                                               duct::math::float3{1.0F, 1.0F, 1.0F});
    (void)world.AddComponent<scene::LocalToWorld>(child);
    // Child is NOT dirty
    (void)world.AddComponent<scene::Parent>(child, parent);

    world.GetComponent<scene::Children>(parent).Unwrap().get().entities.push_back(child);

    scene::ComputeWorldTransforms sys(world);
    sys.OnUpdate();

    auto& childLtw = world.GetComponent<scene::LocalToWorld>(child).Unwrap().get();
    ASSERT_TRUE(FloatEq(childLtw.matrix.m[3][0], 5.0F)); // 2+3
}

TEST(SceneComputeWorldTransforms, DirtyFlagClearedAfterUpdate) {
    ecs::World world;

    auto e = world.CreateEntity();
    (void)world.AddComponent<scene::Transform>(e);
    (void)world.AddComponent<scene::LocalToWorld>(e);
    (void)AddTransformDirty(world, e);

    ASSERT_TRUE(world.HasComponent<scene::TransformDirty>(e));
    ASSERT_TRUE(world.GetComponent<scene::TransformDirty>(e).Unwrap().get().value);

    scene::ComputeWorldTransforms sys(world);
    sys.OnUpdate();

    ASSERT_TRUE(world.HasComponent<scene::TransformDirty>(e));
    ASSERT_FALSE(world.GetComponent<scene::TransformDirty>(e).Unwrap().get().value);
}

TEST(SceneComputeWorldTransforms, MissingDirtyQueueDoesNotScanComponents) {
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    EXPECT_DEATH(
        {
            ecs::World world;
            auto e = world.CreateEntity();
            (void)world.AddComponent<scene::Transform>(e);
            (void)world.AddComponent<scene::LocalToWorld>(e);
            (void)world.AddComponent<scene::TransformDirty>(e);

            scene::ComputeWorldTransforms sys(world);
            sys.OnUpdate();
        },
        "TransformDirtyQueue");
#else
    ecs::World world;
    auto e = world.CreateEntity();
    (void)world.AddComponent<scene::Transform>(e);
    (void)world.AddComponent<scene::LocalToWorld>(e);
    (void)world.AddComponent<scene::TransformDirty>(e);

    scene::ComputeWorldTransforms sys(world);
    sys.OnUpdate();

    ASSERT_TRUE(world.GetComponent<scene::TransformDirty>(e).Unwrap().get().value);
#endif
}

TEST(SceneComputeWorldTransforms, SceneDirtyQueueDrivesAndClearsUpdate) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto e = sceneWorld.CreateEntity().Unwrap();
    auto& queue = world.GetSingleton<scene::TransformDirtyQueue>().Unwrap().get();
    queue.entities.clear();
    queue.queued.clear();
    world.GetComponent<scene::TransformDirty>(e).Unwrap().get().value = false;

    scene::Transform transform;
    transform.position = duct::math::float3{4.0F, 5.0F, 6.0F};
    ASSERT_TRUE(sceneWorld.SetTransform(e, transform).IsOk());
    ASSERT_EQ(queue.entities.size(), 1u);
    ASSERT_TRUE(queue.entities[0] == e);

    scene::ComputeWorldTransforms sys(world);
    sys.OnUpdate();

    ASSERT_TRUE(queue.entities.empty());
    ASSERT_TRUE(queue.queued.empty());
    ASSERT_FALSE(world.GetComponent<scene::TransformDirty>(e).Unwrap().get().value);

    auto& ltw = world.GetComponent<scene::LocalToWorld>(e).Unwrap().get();
    ASSERT_TRUE(FloatEq(ltw.matrix.m[3][0], 4.0F));
    ASSERT_TRUE(FloatEq(ltw.matrix.m[3][1], 5.0F));
    ASSERT_TRUE(FloatEq(ltw.matrix.m[3][2], 6.0F));
}

TEST(SceneComputeWorldTransforms, CycleDoesNotHang) {
    ecs::World world;

    auto e1 = world.CreateEntity();
    (void)world.AddComponent<scene::Transform>(e1);
    (void)world.AddComponent<scene::LocalToWorld>(e1);
    (void)AddTransformDirty(world, e1);
    (void)world.AddComponent<scene::Children>(e1);

    auto e2 = world.CreateEntity();
    (void)world.AddComponent<scene::Transform>(e2);
    (void)world.AddComponent<scene::LocalToWorld>(e2);
    (void)AddTransformDirty(world, e2);
    (void)world.AddComponent<scene::Children>(e2);
    // Create cycle: e1 -> e2 -> e1
    (void)world.AddComponent<scene::Parent>(e2, e1);

    world.GetComponent<scene::Children>(e1).Unwrap().get().entities.push_back(e2);
    world.GetComponent<scene::Children>(e2).Unwrap().get().entities.push_back(e1);

    scene::ComputeWorldTransforms sys(world);
    sys.OnUpdate(); // Must not hang
}

TEST(SceneComputeWorldTransforms, ParentCycleClearsDirty) {
    ecs::World world;

    auto e1 = world.CreateEntity();
    (void)world.AddComponent<scene::Transform>(e1);
    (void)world.AddComponent<scene::LocalToWorld>(e1);
    (void)AddTransformDirty(world, e1);
    (void)world.AddComponent<scene::Parent>(e1, ecs::EntityHandle::Null());

    auto e2 = world.CreateEntity();
    (void)world.AddComponent<scene::Transform>(e2);
    (void)world.AddComponent<scene::LocalToWorld>(e2);
    (void)AddTransformDirty(world, e2);
    (void)world.AddComponent<scene::Parent>(e2, e1);

    world.GetComponent<scene::Parent>(e1).Unwrap().get().entity = e2;

    scene::ComputeWorldTransforms sys(world);
    sys.OnUpdate();

    ASSERT_TRUE(world.HasComponent<scene::TransformDirty>(e1));
    ASSERT_TRUE(world.HasComponent<scene::TransformDirty>(e2));
    ASSERT_FALSE(world.GetComponent<scene::TransformDirty>(e1).Unwrap().get().value);
    ASSERT_FALSE(world.GetComponent<scene::TransformDirty>(e2).Unwrap().get().value);
}

TEST(SceneComputeWorldTransforms, MaxDepthDoesNotHang) {
    ecs::World world;
    std::vector<ecs::EntityHandle> entities;

    auto first = world.CreateEntity();
    (void)world.AddComponent<scene::Transform>(first);
    (void)world.AddComponent<scene::LocalToWorld>(first);
    (void)AddTransformDirty(world, first);
    entities.push_back(first);

    auto prev = first;
    for (int i = 0; i < 300; ++i) {
        auto next = world.CreateEntity();
        (void)world.AddComponent<scene::Transform>(next);
        (void)world.AddComponent<scene::LocalToWorld>(next);
        (void)AddTransformDirty(world, next);
        (void)world.AddComponent<scene::Parent>(next, prev);
        (void)world.AddComponent<scene::Children>(prev);
        world.GetComponent<scene::Children>(prev).Unwrap().get().entities.push_back(next);
        prev = next;
        entities.push_back(next);
    }

    scene::ComputeWorldTransforms sys(world);
    sys.OnUpdate(); // Must not hang

    auto overLimit =
        entities[static_cast<std::size_t>(scene::ComputeWorldTransforms::kMaxHierarchyDepth + 1)];
    ASSERT_TRUE(world.HasComponent<scene::TransformDirty>(overLimit));
    ASSERT_FALSE(world.GetComponent<scene::TransformDirty>(overLimit).Unwrap().get().value);
    auto& overLimitLtw = world.GetComponent<scene::LocalToWorld>(overLimit).Unwrap().get();
    ASSERT_TRUE(overLimitLtw.matrix == duct::math::float4x4::Identity());

    ASSERT_TRUE(world.HasComponent<scene::TransformDirty>(prev));
    ASSERT_FALSE(world.GetComponent<scene::TransformDirty>(prev).Unwrap().get().value);
}
