#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"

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
    EXPECT_EQ(grid.Unwrap().counts, (std::array<std::uint32_t, 3>{5, 2, 3}));
}

TEST(IrradianceVolumeComponent, LocalAxisSpacingAndMultipleReferencesRoundTripTogether) {
    ecs::World ecs;
    scene::World world(ecs);
    ASSERT_TRUE(world.InitializeSnapshotCodecs().IsOk());
    const auto global = world.CreateEntity().Unwrap(), local = world.CreateEntity().Unwrap();
    scene::IrradianceVolume coarse, fine;
    coarse.spacing = 1;
    coarse.irradiance.assetId = {0x421, 1};
    fine.spacing = .25F;
    fine.spacingScale = {1, .4F, 1};
    fine.irradiance.assetId = {0x421, 2};
    ASSERT_TRUE(ecs.AddComponent<scene::IrradianceVolume>(global, coarse).IsOk());
    ASSERT_TRUE(ecs.AddComponent<scene::IrradianceVolume>(local, fine).IsOk());
    ASSERT_TRUE(world.SetTransform(global, {.scale = {4, 4, 4}}).IsOk());
    ASSERT_TRUE(world.SetTransform(local, {.scale = {2, .2F, 2}}).IsOk());
    const auto id = *world.GetSceneId(local);
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(world);
    ASSERT_TRUE(bytes.IsOk());
    ecs::World restoredEcs, clonedEcs;
    scene::World restored(restoredEcs), cloned(clonedEcs);
    ASSERT_TRUE(serializer.Load(restored, bytes.Unwrap()).IsOk());
    ASSERT_TRUE(world.CloneTo(cloned).IsOk());
    for (auto* target : {&restored, &cloned}) {
        const auto entity = target->FindBySceneId(id);
        ASSERT_TRUE(entity);
        auto& v = *target->GetWorld().TryGetComponent<scene::IrradianceVolume>(*entity);
        EXPECT_FLOAT_EQ(v.spacingScale.y, .4F);
        EXPECT_EQ(v.irradiance.assetId, fine.irradiance.assetId);
        scene::ComputeWorldTransforms(target->GetWorld()).OnUpdate();
        auto grid = scene::ComputeIrradianceGrid(
            v, *target->GetWorld().TryGetComponent<scene::LocalToWorld>(*entity));
        ASSERT_TRUE(grid.IsOk());
        EXPECT_EQ(grid.Unwrap().counts, (std::array<std::uint32_t, 3>{8, 2, 8}));
        EXPECT_FLOAT_EQ(grid.Unwrap().Spacing().y, .1F);
        int count = 0;
        target->GetWorld().ForEachEntityWith<scene::IrradianceVolume>(
            [&](auto, const auto&) { ++count; });
        EXPECT_EQ(count, 2);
    }
}
