#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"

#include <gtest/gtest.h>

using namespace duct;
TEST(IrradianceVolumeComponent, DefaultSpacingAndUnbakedReferenceArePureAuthorData) {
    scene::IrradianceVolume volume;
    EXPECT_FLOAT_EQ(volume.spacing, 2);
    EXPECT_TRUE(volume.irradiance.IsNull());
}
TEST(IrradianceVolumeComponent, SceneRoundTripAndPlayCloneRetainIdentityButInvalidateCache) {
    ecs::World ecs;
    scene::World world(ecs);
    ASSERT_TRUE(world.InitializeSnapshotCodecs().IsOk());
    auto entity = world.CreateEntity();
    ASSERT_TRUE(entity.IsOk());
    scene::IrradianceVolume volume;
    volume.spacing = 3;
    volume.irradiance.assetId = {0x11, 12};
    volume.irradiance.CacheHandle({42, 8});
    ASSERT_TRUE(ecs.AddComponent<scene::IrradianceVolume>(entity.Unwrap(), volume).IsOk());
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(world);
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    ecs::World restoredEcs, clonedEcs;
    scene::World restored(restoredEcs), cloned(clonedEcs);
    ASSERT_TRUE(serializer.Load(restored, bytes.Unwrap()).IsOk());
    ASSERT_TRUE(world.CloneTo(cloned).IsOk());
    for (auto* target : {&restoredEcs, &clonedEcs}) {
        int count = 0;
        target->ForEachEntityWith<scene::IrradianceVolume>([&](auto, const auto& v) {
            ++count;
            EXPECT_FLOAT_EQ(v.spacing, 3);
            EXPECT_EQ(v.irradiance.assetId, volume.irradiance.assetId);
            EXPECT_TRUE(v.irradiance.GetCachedHandle().IsNull());
        });
        EXPECT_EQ(count, 1);
    }
}
TEST(IrradianceVolumeComponent, TranslatedRotatedAndSignedScaleProduceTheWorldAxisBox) {
    // Exact quarter-turn basis isolates the box contract from quaternion round-off at ceil
    // boundaries.
    auto rotated = math::float4x4::Identity();
    rotated.m[0][0] = 0;
    rotated.m[0][2] = -10;
    rotated.m[1][1] = 4;
    rotated.m[2][0] = -6;
    rotated.m[2][2] = 0;
    rotated.m[3][0] = 7;
    rotated.m[3][1] = 8;
    rotated.m[3][2] = 9;
    auto grid = scene::ComputeIrradianceGrid({}, {.matrix = rotated});
    ASSERT_TRUE(grid.IsOk());
    EXPECT_NEAR(grid.Unwrap().bounds.min.x, 2, 1e-5);
    EXPECT_NEAR(grid.Unwrap().bounds.max.x, 12, 1e-5);
    EXPECT_NEAR(grid.Unwrap().bounds.min.y, 6, 1e-5);
    EXPECT_EQ(grid.Unwrap().counts, (std::array<std::uint32_t, 3>{6, 3, 4}));
}
