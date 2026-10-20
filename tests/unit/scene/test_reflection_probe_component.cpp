#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"

#include <gtest/gtest.h>
#include <limits>

using namespace duct;

TEST(ReflectionProbeComponent, DefaultsAreWorldMetersAndNotBaked) {
    const scene::ReflectionProbe probe;
    EXPECT_TRUE(probe.reflection.IsNull());
    EXPECT_EQ(probe.priority, 0);
    EXPECT_FLOAT_EQ(probe.captureOffset.x, 0);
    EXPECT_FLOAT_EQ(probe.blendDistance, .5F);
}

TEST(ReflectionProbeComponent, SceneRoundTripAndClonePreserveAuthorDataButNotResourceCache) {
    ecs::World ecs;
    scene::World scene(ecs);
    ASSERT_TRUE(scene.InitializeSnapshotCodecs().IsOk());
    auto created = scene.CreateEntity();
    ASSERT_TRUE(created.IsOk());
    scene::ReflectionProbe original;
    original.captureOffset = {1, 2, 3};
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
        EXPECT_FLOAT_EQ(probe.captureOffset.z, 3);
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

TEST(ReflectionProbeVolume, ParentAndSignedScaleSetWorldAxisLengthsWithoutRotatingOffset) {
    scene::ReflectionProbe probe;
    probe.captureOffset = {1, 0, 0};
    const auto parent = math::float4x4::TRS({7, 8, 9}, math::Quat::Identity(), {2, 2, 2});
    const auto child =
        math::float4x4::TRS({}, math::TryFromToRotation({1, 0, 0}, {0, 0, 1}).Unwrap(), {-4, 6, 8});
    const auto volume = scene::ComputeReflectionProbeVolume(probe, {.matrix = parent * child});
    EXPECT_EQ(volume.invalid, scene::ReflectionProbeInvalidReason::None);
    EXPECT_FLOAT_EQ(volume.capturePosition.x, 8);
    EXPECT_FLOAT_EQ(volume.capturePosition.y, 8);
    EXPECT_NEAR(volume.bounds.min.x, 3, .0001F);
    EXPECT_NEAR(volume.bounds.max.x, 11, .0001F);
    EXPECT_NEAR(volume.bounds.min.y, 2, .0001F);
    EXPECT_NEAR(volume.bounds.max.z, 17, .0001F);
}

TEST(ReflectionProbeVolume, EditingInvalidityAndInclusiveCaptureBoundaryAreNormalData) {
    scene::ReflectionProbe probe;
    probe.captureOffset = {.5F, 0, 0};
    EXPECT_EQ(scene::ComputeReflectionProbeVolume(probe, {}).invalid,
              scene::ReflectionProbeInvalidReason::None);
    probe.captureOffset.x = .501F;
    EXPECT_EQ(scene::ComputeReflectionProbeVolume(probe, {}).invalid,
              scene::ReflectionProbeInvalidReason::CaptureOutside);
    probe.captureOffset = {};
    EXPECT_EQ(scene::ComputeReflectionProbeVolume(
                  probe, {.matrix = math::float4x4::TRS({}, math::Quat::Identity(), {0, 1, 1})})
                  .invalid,
              scene::ReflectionProbeInvalidReason::BoxSize);
    probe.blendDistance = -1;
    EXPECT_EQ(scene::ComputeReflectionProbeVolume(probe, {}).invalid,
              scene::ReflectionProbeInvalidReason::InvalidValue);
    probe.blendDistance = std::numeric_limits<float>::infinity();
    EXPECT_EQ(scene::ComputeReflectionProbeVolume(probe, {}).invalid,
              scene::ReflectionProbeInvalidReason::InvalidValue);
}
