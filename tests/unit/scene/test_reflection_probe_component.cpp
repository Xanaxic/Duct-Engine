#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"

#include <gtest/gtest.h>

using namespace duct;

TEST(ReflectionProbeComponent, DefaultsAreWorldMetersAndNotBaked) {
    const scene::ReflectionProbe probe;
    EXPECT_TRUE(probe.reflection.IsNull());
    EXPECT_EQ(probe.priority, 0);
    EXPECT_FLOAT_EQ(probe.capturePosition.x, 0);
    EXPECT_FLOAT_EQ(probe.boxMin.x, -1);
    EXPECT_FLOAT_EQ(probe.boxMax.x, 1);
    EXPECT_FLOAT_EQ(probe.blendDistance, .5F);
}

TEST(ReflectionProbeComponent, SceneRoundTripAndClonePreserveAuthorDataButNotResourceCache) {
    ecs::World ecs;
    scene::World scene(ecs);
    ASSERT_TRUE(scene.InitializeSnapshotCodecs().IsOk());
    auto created = scene.CreateEntity();
    ASSERT_TRUE(created.IsOk());
    scene::ReflectionProbe original;
    original.capturePosition = {1, 2, 3};
    original.boxMin = {-4, -5, -6};
    original.boxMax = {4, 5, 6};
    original.priority = 23;
    original.blendDistance = .125F;
    original.reflection.assetId = {0x71, 5};
    original.reflection.CacheHandle({41, 8});
    ASSERT_TRUE(ecs.AddComponent<scene::ReflectionProbe>(created.Unwrap(), original).IsOk());
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(scene);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    ecs::World loadedEcs;
    scene::World loaded(loadedEcs);
    ASSERT_TRUE(serializer.Load(loaded, bytes.Unwrap()).IsOk());
    int count = 0;
    loadedEcs.ForEachEntityWith<scene::ReflectionProbe>([&](auto, const auto& probe) {
        ++count;
        EXPECT_EQ(probe.priority, 23);
        EXPECT_FLOAT_EQ(probe.capturePosition.z, 3);
        EXPECT_FLOAT_EQ(probe.boxMin.y, -5);
        EXPECT_FLOAT_EQ(probe.boxMax.z, 6);
        EXPECT_FLOAT_EQ(probe.blendDistance, .125F);
        EXPECT_EQ(probe.reflection.assetId, original.reflection.assetId);
        EXPECT_TRUE(probe.reflection.GetCachedHandle().IsNull());
    });
    EXPECT_EQ(count, 1);
    ecs::World clonedEcs;
    scene::World cloned(clonedEcs);
    const auto clone = scene.CloneTo(cloned);
    ASSERT_TRUE(clone.IsOk()) << clone.GetError().Message();
    count = 0;
    clonedEcs.ForEachEntityWith<scene::ReflectionProbe>([&](auto, const auto& probe) {
        ++count;
        EXPECT_EQ(probe.reflection.assetId, original.reflection.assetId);
        EXPECT_TRUE(probe.reflection.GetCachedHandle().IsNull());
        EXPECT_EQ(probe.priority, 23);
    });
    EXPECT_EQ(count, 1);
}
