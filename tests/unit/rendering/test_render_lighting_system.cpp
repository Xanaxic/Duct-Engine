#include "engine/core/math/epsilon.h"
#include "engine/ecs/world.h"
#include "engine/rendering/scene_renderer/render_lighting.h"
#include "engine/rendering/scene_renderer/render_lighting_system.h"
#include "engine/scene/components/light.h"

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

TEST(RenderLightingSystem, OneValidLightNormalizesData) {
    ecs::World world;
    auto entity = world.CreateEntity();
    auto addResult = world.AddComponent<scene::DirectionalLight>(entity);
    ASSERT_TRUE(addResult.IsOk());
    auto& light = addResult.Unwrap().get();
    light.directionTowardLight = duct::math::float3{0.0F, -2.0F, 0.0F};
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
    auto& light = world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    light.directionTowardLight = duct::math::float3{1.0F, 0.0F, 0.0F};
    light.color = duct::math::float3{-1.0F, 0.5F, -0.25F};
    light.intensity = -2.0F;
    light.ambientStrength = -0.5F;

    scene_renderer::RenderLightingSystem system(world);
    system.OnUpdate();

    const auto data = GetLightingData(world);
    EXPECT_TRUE(data.hasDirectionalLight);
    EXPECT_TRUE(data.status == scene_renderer::RenderLightingStatus::InvalidLightData);
    const duct::math::float3 expectedColor{0.0F, 0.5F, 0.0F};
    EXPECT_TRUE(data.color == expectedColor);
    EXPECT_TRUE(data.intensity == 0.0F);
    EXPECT_TRUE(data.ambientStrength == 0.0F);
}

TEST(RenderLightingSystem, NonFiniteFieldsDisableLighting) {
    ecs::World world;
    auto entity = world.CreateEntity();
    auto& light = world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    light.directionTowardLight = duct::math::float3{0.0F, 1.0F, 0.0F};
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
    auto& light = world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    light.directionTowardLight = duct::math::float3{0.0F, 0.0F, 0.0F};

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
