#include "engine/core/log/recent_log.h"
#include "engine/core/math/epsilon.h"
#include "engine/ecs/world.h"
#include "engine/rendering/pipelines/forward/forward_light_clusters.h"
#include "engine/rendering/scene_renderer/render_lighting.h"
#include "engine/rendering/scene_renderer/render_lighting_system.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

using namespace duct;

static auto GetLightingData(ecs::World& world) -> scene_renderer::RenderLightingData {
    auto result = world.GetSingleton<scene_renderer::RenderLightingData>();
    if (result.IsErr()) {
        ADD_FAILURE() << result.GetError().Message();
        return {};
    }
    return result.Unwrap().get();
}

TEST(RenderLightingSystem, NoLightWritesNoLightData) {
    ecs::World world;
    scene_renderer::RenderLightingSystem system(world);
    system.OnUpdate();

    const auto data = GetLightingData(world);
    EXPECT_TRUE(!data.hasDirectionalLight);
    EXPECT_TRUE(data.status == scene_renderer::RenderLightingStatus::NoLight);
    EXPECT_TRUE(data.directionalLightCount == 0);
    EXPECT_TRUE(data.intensity == 0.0F);
}

TEST(RenderLightingSystem, ParentRotationDrivesLightWhileScaleAndTranslationDoNot) {
    ecs::World world;
    scene::World scene(world);
    const auto parent = scene.CreateEntity().Unwrap();
    const auto light = scene.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::DirectionalLight>(light).IsOk());
    ASSERT_TRUE(scene.SetParent(light, parent).IsOk());
    scene::ComputeWorldTransforms transforms(world);
    scene_renderer::RenderLightingSystem lighting(world);
    scene::Transform parentPose;
    parentPose.rotation = math::Quat::FromAxisAngle({0, 1, 0}, math::kPi / 2);
    for (const auto scale :
         {math::float3{2, 3, 4}, math::float3{-2, 0, 7}, math::float3{0, 0, 0}}) {
        parentPose.position = {100, -50, 7};
        parentPose.scale = scale;
        ASSERT_TRUE(scene.SetTransform(parent, parentPose).IsOk());
        transforms.OnUpdate();
        lighting.OnUpdate();
        const auto data = GetLightingData(world);
        EXPECT_EQ(data.status, scene_renderer::RenderLightingStatus::Valid);
        EXPECT_NEAR(data.directionTowardLight.x, -1, 1e-5F);
        EXPECT_NEAR(data.directionTowardLight.y, 0, 1e-5F);
        EXPECT_NEAR(data.directionTowardLight.z, 0, 1e-5F);
    }
    // An independently dirty child must compose with its already clean parent rotation.
    scene::Transform local;
    local.rotation = math::Quat::FromAxisAngle({1, 0, 0}, math::kPi / 2);
    ASSERT_TRUE(scene.SetTransform(light, local).IsOk());
    transforms.OnUpdate();
    lighting.OnUpdate();
    EXPECT_NEAR(GetLightingData(world).directionTowardLight.y, 1, 1e-5F);
}

TEST(RenderLightingSystem, LocalRecordsAreIndependentOfSunAndUsePersistentIdentity) {
    ecs::World world;
    scene::World authored(world);
    const auto parent = authored.CreateEntity().Unwrap();
    const auto lamp = authored.CreateEntity().Unwrap();
    const auto id = authored.GetSceneId(lamp).value();
    ASSERT_TRUE(authored.SetParent(lamp, parent).IsOk());
    ASSERT_TRUE(
        authored
            .SetTransform(parent, {.position = {1, 2, 3},
                                   .rotation = math::Quat::FromAxisAngle({0, 1, 0}, math::kPi / 2),
                                   .scale = {-2, 3, 0}})
            .IsOk());
    ASSERT_TRUE(
        world.AddComponent<scene::PointLight>(lamp, scene::PointLight{.intensity = 2}).IsOk());
    ASSERT_TRUE(world
                    .AddComponent<scene::SpotLight>(lamp, scene::SpotLight{.intensity = 3,
                                                                           .innerHalfAngle = 0.2F,
                                                                           .outerHalfAngle = 0.6F})
                    .IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    scene_renderer::RenderLightingSystem system(world);
    const auto access = system.DeclareAccess();
    EXPECT_NE(std::ranges::find(access.reads, ecs::ComponentTypeIdOf<scene::RectangleLight>()),
              access.reads.end());
    system.OnUpdate();
    const auto before = GetLightingData(world);
    ASSERT_NE(before.localLights, nullptr);
    ASSERT_EQ(before.localLights->size(), 2U);
    EXPECT_EQ(before.status, scene_renderer::RenderLightingStatus::NoLight);
    EXPECT_EQ((*before.localLights)[0].id, id);
    EXPECT_EQ((*before.localLights)[0].kind, scene_renderer::LocalLightKind::Point);
    EXPECT_EQ((*before.localLights)[0].position, (math::float3{1, 2, 3}));
    const auto& spot = (*before.localLights)[1];
    EXPECT_EQ(spot.id, id);
    EXPECT_EQ(spot.kind, scene_renderer::LocalLightKind::Spot);
    EXPECT_NEAR(spot.rotation.y, std::sqrt(0.5F), 1e-5F);
    EXPECT_NEAR(spot.rotation.w, std::sqrt(0.5F), 1e-5F);
    EXPECT_NEAR(spot.axis.x, 1, 1e-5F);
    EXPECT_NEAR(spot.axis.z, 0, 1e-5F);
    EXPECT_NEAR(spot.cosInner, std::cos(0.2F), 1e-6F);
    EXPECT_NEAR(spot.cosOuter, std::cos(0.6F), 1e-6F);

    ASSERT_TRUE(world.AddComponent<scene::DirectionalLight>(parent).IsOk());
    ASSERT_TRUE(world.AddComponent<scene::DirectionalLight>(lamp).IsOk());
    world.TryGetComponent<scene::PointLight>(lamp)->range = -2.0F;
    system.OnUpdate();
    const auto after = GetLightingData(world);
    EXPECT_EQ(after.status, scene_renderer::RenderLightingStatus::MultipleDirectionalLights);
    ASSERT_NE(after.localLights, nullptr);
    ASSERT_EQ(after.localLights->size(), 1U);
    EXPECT_EQ(after.localLights->front().kind, scene_renderer::LocalLightKind::Spot);
    EXPECT_EQ(before.localLights->size(), 2U);
}

TEST(RenderLightingSystem, ClusterPackingKeepsBakedBitSeparateFromRectangleDimensions) {
    ecs::World world;
    scene::World scene(world);
    const auto entity = scene.CreateEntityWithId({0x517, 1}).Unwrap();
    ASSERT_TRUE(scene.SetTransform(entity, {.position = {0, 0, -2}}).IsOk());
    ASSERT_TRUE(world
                    .AddComponent<scene::PointLight>(
                        entity, scene::PointLight{.intensity = 3, .baked = true})
                    .IsOk());
    ASSERT_TRUE(
        world.AddComponent<scene::SpotLight>(entity, scene::SpotLight{.intensity = 4}).IsOk());
    ASSERT_TRUE(world
                    .AddComponent<scene::RectangleLight>(
                        entity,
                        scene::RectangleLight{
                            .width = .75F, .height = .375F, .range = 5.25F, .baked = true})
                    .IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    scene_renderer::RenderLightingSystem(world).OnUpdate();
    const auto lighting = GetLightingData(world);
    ASSERT_NE(lighting.localLights, nullptr);
    scene_renderer::RenderViewData view{.hasActiveCamera = true};
    view.projectionMatrix = math::float4x4::TryPerspective(.8F, 1, .1F, 100).Unwrap();
    view.viewProjectionMatrix = view.projectionMatrix;
    auto result =
        render_pipeline_forward::BuildLightClusterInput(*lighting.localLights, view, {64, 64});
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto& records = result.Unwrap().prefix;
    ASSERT_EQ(records.size(), 3U);
    constexpr std::array<std::uint32_t, 16> pointGolden{
        0,           0,           0xC0000000U, 0x40A00000U, 0, 0,           0, 0,
        0x3F800000U, 0x3F800000U, 0x3F800000U, 0x40400000U, 0, 0x80000000U, 0, 0};
    EXPECT_EQ(records[0], pointGolden);
    EXPECT_EQ(records[0][13], 0x80000000U);
    EXPECT_EQ(records[1][13], 1U);
    EXPECT_EQ(records[2][13], 0x80000002U);
    EXPECT_FLOAT_EQ(std::bit_cast<float>(records[2][12]), .75F);
    EXPECT_FLOAT_EQ(std::bit_cast<float>(records[2][14]), .375F);
    EXPECT_FLOAT_EQ(std::bit_cast<float>(records[2][15]), 5.25F);
    for (std::size_t i = 0; i < records.size(); ++i) {
        auto light = (*lighting.localLights)[i];
        light.castsShadow = true;
        light.shadowDepthBias = 3.8F;
        light.shadowNormalOffset = 0.25F;
        EXPECT_EQ(scene_renderer::PackLocalLight(light, light.position), records[i]);
    }
}

TEST(RenderLightingSystem, InvalidLocalShadowBiasKeepsDirectLightingAndWarnsOncePerKind) {
    ecs::World world;
    scene::World scene(world);
    const auto entity = scene.CreateEntityWithId({0x522, 1}).Unwrap();
    ASSERT_TRUE(world
                    .AddComponent<scene::PointLight>(
                        entity, scene::PointLight{.intensity = 6,
                                                  .castsShadow = true,
                                                  .shadowDepthBias =
                                                      std::numeric_limits<float>::quiet_NaN()})
                    .IsOk());
    ASSERT_TRUE(
        world
            .AddComponent<scene::SpotLight>(
                entity,
                scene::SpotLight{.intensity = 7, .castsShadow = true, .shadowNormalOffset = 4.25F})
            .IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    scene_renderer::RenderLightingSystem system(world);
    const auto before = log::SnapshotRecentEntries().nextSequence;
    system.OnUpdate();
    system.OnUpdate();
    auto data = GetLightingData(world);
    ASSERT_NE(data.localLights, nullptr);
    ASSERT_EQ(data.localLights->size(), 2U);
    EXPECT_FALSE(data.hasLocalShadowLights);
    EXPECT_FLOAT_EQ((*data.localLights)[0].intensity, 6.0F);
    EXPECT_FLOAT_EQ((*data.localLights)[1].intensity, 7.0F);
    for (const auto& light : *data.localLights)
        EXPECT_FALSE(light.castsShadow);
    const auto messages = log::ReadRecentDelta(before - 1);
    EXPECT_EQ(std::ranges::count_if(messages.entries,
                                    [](const auto& entry) {
                                        return entry.entry.category == "RenderLightingSystem" &&
                                               entry.entry.level == log::Level::Warn &&
                                               entry.entry.message.find("shadows disabled") !=
                                                   std::string::npos;
                                    }),
              2);
    auto& spot = *world.TryGetComponent<scene::SpotLight>(entity);
    spot.shadowNormalOffset = 4.0F;
    auto& rotation = world.TryGetComponent<scene::LocalToWorld>(entity)->rotation;
    rotation = {0, 0, 0, 2};
    system.OnUpdate();
    data = GetLightingData(world);
    EXPECT_TRUE(data.hasLocalShadowLights);
    const auto& recovered = data.localLights->back();
    EXPECT_TRUE(recovered.castsShadow);
    EXPECT_FLOAT_EQ(recovered.shadowNormalOffset, 4.0F);
    EXPECT_FLOAT_EQ(recovered.rotation.w, 1.0F);
}

TEST(RenderLightingSystem, InvalidShadowLengthsLeaveSunAndLocalShadowProjectionEnabled) {
    ecs::World world;
    scene::World scene(world);
    const auto sunlight = scene.CreateEntity().Unwrap();
    const auto lamp = scene.CreateEntity().Unwrap();
    auto& sun = world.AddComponent<scene::DirectionalLight>(sunlight).Unwrap().get();
    auto& point = world.AddComponent<scene::PointLight>(lamp).Unwrap().get();
    sun.castsShadow = point.castsShadow = true;
    point.intensity = 2.F;
    scene::ComputeWorldTransforms(world).OnUpdate();
    scene_renderer::RenderLightingSystem system(world);
    for (float value : {-0.1F, 3.0F, std::numeric_limits<float>::quiet_NaN(), 0.42F}) {
        sun.contactShadowLength = point.sourceRadius = value;
        system.OnUpdate();
        const auto data = GetLightingData(world);
        EXPECT_TRUE(data.hasDirectionalLight);
        EXPECT_TRUE(data.castsShadow);
        EXPECT_FLOAT_EQ(data.intensity, 1.F);
        ASSERT_NE(data.localLights, nullptr);
        ASSERT_EQ(data.localLights->size(), 1U);
        EXPECT_TRUE(data.localLights->front().castsShadow);
        EXPECT_FLOAT_EQ(data.localLights->front().intensity, 2.F);
        const float expected = value == 0.42F ? value : 0.F;
        EXPECT_FLOAT_EQ(data.contactShadowLength, expected);
        EXPECT_FLOAT_EQ(data.localLights->front().sourceRadius, expected);
    }
}

TEST(RenderLightingSystem, InvalidLightShaftIntensityDoesNotDisableTheSun) {
    ecs::World world;
    scene::World scene(world);
    const auto entity = scene.CreateEntity().Unwrap();
    auto& sun = world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    sun.intensity = 3.F;
    scene::ComputeWorldTransforms(world).OnUpdate();
    scene_renderer::RenderLightingSystem system(world);
    for (const float value : {-1.F, 1.5F, std::numeric_limits<float>::quiet_NaN(), 0.75F}) {
        sun.lightShaftIntensity = value;
        system.OnUpdate();
        const auto result = GetLightingData(world);
        EXPECT_TRUE(result.hasDirectionalLight);
        EXPECT_FLOAT_EQ(result.intensity, 3.F);
        EXPECT_FLOAT_EQ(result.lightShaftIntensity, value == 0.75F ? value : 0.F);
    }
}

TEST(RenderLightingSystem, OneValidLightNormalizesData) {
    ecs::World world;
    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<scene::LocalToWorld>(entity).IsOk());
    auto addResult = world.AddComponent<scene::DirectionalLight>(entity);
    ASSERT_TRUE(addResult.IsOk());
    auto& light = addResult.Unwrap().get();
    world.TryGetComponent<scene::LocalToWorld>(entity)->rotation =
        math::TryFromToRotation({0, 0, -1}, {0.0F, -2.0F, 0.0F}).Unwrap();
    light.color = duct::math::float3{0.7F, 0.8F, 1.0F};
    light.intensity = 4.0F;
    light.ambientStrength = 0.1F;

    scene_renderer::RenderLightingSystem system(world);
    system.OnUpdate();

    const auto data = GetLightingData(world);
    EXPECT_TRUE(data.hasDirectionalLight);
    EXPECT_TRUE(data.status == scene_renderer::RenderLightingStatus::Valid);
    EXPECT_TRUE(data.directionalLightCount == 1);
    const duct::math::float3 expectedDirection{0.0F, -1.0F, 0.0F};
    EXPECT_TRUE(duct::math::NearlyEqual(data.directionTowardLight, expectedDirection));
    EXPECT_TRUE(duct::math::NearlyEqual(data.color, light.color));
    EXPECT_TRUE(duct::math::NearlyEqual(data.intensity, 4.0F));
    EXPECT_TRUE(duct::math::NearlyEqual(data.ambientStrength, 0.1F));
}

TEST(RenderLightingSystem, NegativeFiniteFieldsClampAndFlagInvalid) {
    ecs::World world;
    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<scene::LocalToWorld>(entity).IsOk());
    auto& light = world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    world.TryGetComponent<scene::LocalToWorld>(entity)->rotation =
        math::TryFromToRotation({0, 0, -1}, {1.0F, 0.0F, 0.0F}).Unwrap();
    light.color = duct::math::float3{-1.0F, 0.5F, -0.25F};
    light.intensity = -2.0F;
    light.ambientStrength = -0.5F;
    light.castsShadow = true;
    light.shadowDepthBias = -1;
    light.shadowNormalOffset = -2;

    scene_renderer::RenderLightingSystem system(world);
    system.OnUpdate();

    const auto data = GetLightingData(world);
    EXPECT_TRUE(data.hasDirectionalLight);
    EXPECT_TRUE(data.status == scene_renderer::RenderLightingStatus::InvalidLightData);
    const duct::math::float3 expectedColor{0.0F, 0.5F, 0.0F};
    EXPECT_TRUE(data.color == expectedColor);
    EXPECT_TRUE(data.intensity == 0.0F);
    EXPECT_TRUE(data.ambientStrength == 0.0F);
    EXPECT_TRUE(data.castsShadow);
    EXPECT_FLOAT_EQ(data.shadowDepthBias, 0);
    EXPECT_FLOAT_EQ(data.shadowNormalOffset, 0);
    EXPECT_FLOAT_EQ(light.shadowDepthBias, -1);
    EXPECT_FLOAT_EQ(light.shadowNormalOffset, -2);
}

TEST(RenderLightingSystem, NonFiniteShadowOffsetsDisableLightingAndRecoverWhenCorrected) {
    ecs::World world;
    const auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<scene::LocalToWorld>(entity).IsOk());
    auto& light = world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    light.castsShadow = true;
    scene_renderer::RenderLightingSystem system(world);
    for (auto member :
         {&scene::DirectionalLight::shadowDepthBias, &scene::DirectionalLight::shadowNormalOffset,
          &scene::DirectionalLight::shadowDistance, &scene::DirectionalLight::angularDiameter}) {
        for (const auto invalid :
             {std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
            light.*member = invalid;
            system.OnUpdate();
            const auto data = GetLightingData(world);
            EXPECT_EQ(data.status, scene_renderer::RenderLightingStatus::InvalidLightData);
            EXPECT_FALSE(data.hasDirectionalLight);
            EXPECT_FALSE(data.castsShadow);
            light.*member = member == &scene::DirectionalLight::angularDiameter
                                ? scene::kDirectionalLightDefaultAngularDiameter
                                : 1.0F;
            system.OnUpdate();
            EXPECT_EQ(GetLightingData(world).status, scene_renderer::RenderLightingStatus::Valid);
            EXPECT_TRUE(GetLightingData(world).castsShadow);
        }
    }
}

TEST(RenderLightingSystem, FiniteAngularDiameterClampsWithoutDisablingShadows) {
    ecs::World world;
    const auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<scene::LocalToWorld>(entity).IsOk());
    auto& light = world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    light.castsShadow = true;
    scene_renderer::RenderLightingSystem system(world);
    struct Case {
        float authored;
        float expected;
        scene_renderer::RenderLightingStatus status;
    };
    using Status = scene_renderer::RenderLightingStatus;
    for (const auto& test :
         {Case{0.F, 0.F, Status::Valid}, Case{0.035F, 0.035F, Status::Valid},
          Case{-0.035F, 0.F, Status::InvalidLightData},
          Case{1.F, scene::kDirectionalLightAngularDiameterMax, Status::InvalidLightData}}) {
        SCOPED_TRACE(test.authored);
        light.angularDiameter = test.authored;
        system.OnUpdate();
        const auto data = GetLightingData(world);
        EXPECT_EQ(data.status, test.status);
        EXPECT_TRUE(data.hasDirectionalLight);
        EXPECT_TRUE(data.castsShadow);
        EXPECT_FLOAT_EQ(data.angularDiameter, test.expected);
        EXPECT_FLOAT_EQ(light.angularDiameter, test.authored);
    }
}

TEST(RenderLightingSystem, NonpositiveShadowDistanceDisablesOnlyShadowsAndCanRecover) {
    ecs::World world;
    const auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<scene::LocalToWorld>(entity).IsOk());
    auto& light = world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    light.castsShadow = true;
    scene_renderer::RenderLightingSystem system(world);
    for (const float distance : {0.0F, -1.0F, 75.0F}) {
        light.shadowDistance = distance;
        system.OnUpdate();
        const auto data = GetLightingData(world);
        EXPECT_TRUE(data.hasDirectionalLight);
        EXPECT_EQ(data.castsShadow, distance > 0);
        EXPECT_EQ(data.status, distance > 0
                                   ? scene_renderer::RenderLightingStatus::Valid
                                   : scene_renderer::RenderLightingStatus::InvalidLightData);
        EXPECT_FLOAT_EQ(light.shadowDistance, distance);
        if (distance > 0)
            EXPECT_FLOAT_EQ(data.shadowDistance, distance);
    }
}

TEST(RenderLightingSystem, NonFiniteFieldsDisableLighting) {
    ecs::World world;
    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<scene::LocalToWorld>(entity).IsOk());
    auto& light = world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    world.TryGetComponent<scene::LocalToWorld>(entity)->rotation =
        math::TryFromToRotation({0, 0, -1}, {0.0F, 1.0F, 0.0F}).Unwrap();
    light.intensity = std::numeric_limits<float>::infinity();

    scene_renderer::RenderLightingSystem system(world);
    system.OnUpdate();

    const auto data = GetLightingData(world);
    EXPECT_TRUE(!data.hasDirectionalLight);
    EXPECT_TRUE(data.status == scene_renderer::RenderLightingStatus::InvalidLightData);
    EXPECT_TRUE(data.directionalLightCount == 1);
    EXPECT_TRUE(data.intensity == 0.0F);
}

TEST(RenderLightingSystem, DegenerateDirectionDisablesLighting) {
    ecs::World world;
    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<scene::LocalToWorld>(entity).IsOk());
    ASSERT_TRUE(world.AddComponent<scene::DirectionalLight>(entity).IsOk());
    world.TryGetComponent<scene::LocalToWorld>(entity)->rotation = math::Quat{0, 0, 0, 0};

    scene_renderer::RenderLightingSystem system(world);
    system.OnUpdate();

    const auto data = GetLightingData(world);
    EXPECT_TRUE(!data.hasDirectionalLight);
    EXPECT_TRUE(data.status == scene_renderer::RenderLightingStatus::InvalidLightData);
    EXPECT_TRUE(data.directionalLightCount == 1);
}

TEST(RenderLightingSystem, MultipleLightsDisableLighting) {
    ecs::World world;
    auto entityA = world.CreateEntity();
    auto entityB = world.CreateEntity();
    EXPECT_TRUE(world.AddComponent<scene::DirectionalLight>(entityA).IsOk());
    EXPECT_TRUE(world.AddComponent<scene::DirectionalLight>(entityB).IsOk());

    scene_renderer::RenderLightingSystem system(world);
    system.OnUpdate();

    const auto data = GetLightingData(world);
    EXPECT_TRUE(!data.hasDirectionalLight);
    EXPECT_TRUE(data.status == scene_renderer::RenderLightingStatus::MultipleDirectionalLights);
    EXPECT_TRUE(data.directionalLightCount == 2);
    EXPECT_TRUE(data.intensity == 0.0F);
}

TEST(RenderLightingSystem, PublishesExplicitShadowSettingsAndClearsWhenLightRemoved) {
    ecs::World world;
    const auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<scene::LocalToWorld>(entity).IsOk());
    auto& light = world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    scene_renderer::RenderLightingSystem system(world);
    system.OnUpdate();
    EXPECT_FALSE(GetLightingData(world).castsShadow);
    light.castsShadow = true;
    light.shadowDepthBias = 0.75F;
    light.shadowNormalOffset = 1.75F;
    system.OnUpdate();
    const auto data = GetLightingData(world);
    EXPECT_TRUE(data.castsShadow);
    EXPECT_FLOAT_EQ(data.shadowDepthBias, 0.75F);
    EXPECT_FLOAT_EQ(data.shadowNormalOffset, 1.75F);
    EXPECT_TRUE(world.RemoveComponent<scene::DirectionalLight>(entity).IsOk());
    system.OnUpdate();
    EXPECT_FALSE(GetLightingData(world).castsShadow);
}

TEST(RenderLightingSystem, PackedRectangleScatteringPreservesKindBakedAndDimensions) {
    scene_renderer::RenderLocalLight light;
    light.kind = scene_renderer::LocalLightKind::Rectangle;
    light.baked = true;
    light.width = 2.F;
    light.height = 3.F;
    light.range = 8.F;
    const auto ordinary = scene_renderer::PackLocalLight(light, {});
    EXPECT_EQ(ordinary[13], 0x80000002U);
    EXPECT_EQ(std::bit_cast<float>(ordinary[12]), 2.F);
    EXPECT_EQ(std::bit_cast<float>(ordinary[14]), 3.F);
    EXPECT_EQ(std::bit_cast<float>(ordinary[15]), 8.F);
    for (const auto [scattering, half] :
         {std::pair{0.F, 0x0000U}, std::pair{2.F, 0x4000U}, std::pair{4.F, 0x4400U}}) {
        light.volumetricScattering = scattering;
        const auto packed = scene_renderer::PackLocalLight(light, {});
        EXPECT_EQ(packed[13] & 0x80000003U, ordinary[13]);
        EXPECT_EQ(((packed[13] >> 2U) & 0xffffU) ^ 0x3c00U, half);
        for (unsigned i = 0; i < packed.size(); ++i)
            if (i != 13)
                EXPECT_EQ(packed[i], ordinary[i]);
    }
}
