#include "engine/core/math/epsilon.h"
#include "engine/ecs/world.h"
#include "engine/rendering/scene_renderer/render_lighting.h"
#include "engine/rendering/scene_renderer/render_lighting_system.h"
#include "engine/scene/components/light.h"

#include <cassert>
#include <limits>

using namespace duct;

static auto GetLightingData(ecs::World& world) -> scene_renderer::RenderLightingData {
    auto result = world.GetSingleton<scene_renderer::RenderLightingData>();
    assert(result.IsOk());
    return result.Unwrap().get();
}

static void TestNoLightWritesNoLightData() {
    ecs::World world;
    scene_renderer::RenderLightingSystem system(world);
    system.OnUpdate();

    const auto data = GetLightingData(world);
    assert(!data.hasDirectionalLight);
    assert(data.status == scene_renderer::RenderLightingStatus::NoLight);
    assert(data.directionalLightCount == 0);
    assert(data.intensity == 0.0F);
}

static void TestOneValidLightNormalizesData() {
    ecs::World world;
    auto entity = world.CreateEntity();
    auto addResult = world.AddComponent<scene::DirectionalLight>(entity);
    assert(addResult.IsOk());
    auto& light = addResult.Unwrap().get();
    light.directionTowardLight = math::float3{0.0F, -2.0F, 0.0F};
    light.color = math::float3{0.7F, 0.8F, 1.0F};
    light.intensity = 4.0F;
    light.ambientStrength = 0.1F;

    scene_renderer::RenderLightingSystem system(world);
    system.OnUpdate();

    const auto data = GetLightingData(world);
    assert(data.hasDirectionalLight);
    assert(data.status == scene_renderer::RenderLightingStatus::Valid);
    assert(data.directionalLightCount == 1);
    const math::float3 expectedDirection{0.0F, -1.0F, 0.0F};
    assert(math::NearlyEqual(data.directionTowardLight, expectedDirection));
    assert(math::NearlyEqual(data.color, light.color));
    assert(math::NearlyEqual(data.intensity, 4.0F));
    assert(math::NearlyEqual(data.ambientStrength, 0.1F));
}

static void TestNegativeFiniteFieldsClampAndFlagInvalid() {
    ecs::World world;
    auto entity = world.CreateEntity();
    auto& light = world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    light.directionTowardLight = math::float3{1.0F, 0.0F, 0.0F};
    light.color = math::float3{-1.0F, 0.5F, -0.25F};
    light.intensity = -2.0F;
    light.ambientStrength = -0.5F;

    scene_renderer::RenderLightingSystem system(world);
    system.OnUpdate();

    const auto data = GetLightingData(world);
    assert(data.hasDirectionalLight);
    assert(data.status == scene_renderer::RenderLightingStatus::InvalidLightData);
    const math::float3 expectedColor{0.0F, 0.5F, 0.0F};
    assert(data.color == expectedColor);
    assert(data.intensity == 0.0F);
    assert(data.ambientStrength == 0.0F);
}

static void TestNonFiniteFieldsDisableLighting() {
    ecs::World world;
    auto entity = world.CreateEntity();
    auto& light = world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    light.directionTowardLight = math::float3{0.0F, 1.0F, 0.0F};
    light.intensity = std::numeric_limits<float>::infinity();

    scene_renderer::RenderLightingSystem system(world);
    system.OnUpdate();

    const auto data = GetLightingData(world);
    assert(!data.hasDirectionalLight);
    assert(data.status == scene_renderer::RenderLightingStatus::InvalidLightData);
    assert(data.directionalLightCount == 1);
    assert(data.intensity == 0.0F);
}

static void TestDegenerateDirectionDisablesLighting() {
    ecs::World world;
    auto entity = world.CreateEntity();
    auto& light = world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    light.directionTowardLight = math::float3{0.0F, 0.0F, 0.0F};

    scene_renderer::RenderLightingSystem system(world);
    system.OnUpdate();

    const auto data = GetLightingData(world);
    assert(!data.hasDirectionalLight);
    assert(data.status == scene_renderer::RenderLightingStatus::InvalidLightData);
    assert(data.directionalLightCount == 1);
}

static void TestMultipleLightsDisableLighting() {
    ecs::World world;
    auto entityA = world.CreateEntity();
    auto entityB = world.CreateEntity();
    assert(world.AddComponent<scene::DirectionalLight>(entityA).IsOk());
    assert(world.AddComponent<scene::DirectionalLight>(entityB).IsOk());

    scene_renderer::RenderLightingSystem system(world);
    system.OnUpdate();

    const auto data = GetLightingData(world);
    assert(!data.hasDirectionalLight);
    assert(data.status == scene_renderer::RenderLightingStatus::MultipleDirectionalLights);
    assert(data.directionalLightCount == 2);
    assert(data.intensity == 0.0F);
}

int main() {
    TestNoLightWritesNoLightData();
    TestOneValidLightNormalizesData();
    TestNegativeFiniteFieldsClampAndFlagInvalid();
    TestNonFiniteFieldsDisableLighting();
    TestDegenerateDirectionDisablesLighting();
    TestMultipleLightsDisableLighting();
    return 0;
}
