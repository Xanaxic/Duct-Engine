#include "engine/core/identity/asset_id.h"
#include "engine/ecs/world.h"
#include "engine/rendering/scene_renderer/render_environment.h"
#include "engine/rendering/scene_renderer/render_environment_system.h"
#include "engine/scene/components/environment.h"

#include <gtest/gtest.h>

using namespace duct;

static auto GetEnvironmentData(ecs::World& world) -> scene_renderer::RenderEnvironmentData {
    auto result = world.GetSingleton<scene_renderer::RenderEnvironmentData>();
    if (result.IsErr()) {
        ADD_FAILURE() << result.GetError().Message();
        return {};
    }
    return result.Unwrap().get();
}

TEST(RenderEnvironmentSystem, NoEnvironmentWritesNoEnvironmentData) {
    ecs::World world;
    scene_renderer::RenderEnvironmentSystem system(world);
    system.OnUpdate();

    const auto data = GetEnvironmentData(world);
    EXPECT_TRUE(!data.hasEnvironment);
    EXPECT_TRUE(data.status == scene_renderer::RenderEnvironmentStatus::NoEnvironment);
    EXPECT_TRUE(data.activeEnvironmentCount == 0);
    EXPECT_TRUE(data.environment.IsNull());
}

TEST(RenderEnvironmentSystem, OneActiveEnvironmentWritesValidData) {
    ecs::World world;
    auto entity = world.CreateEntity();
    auto& environment = world.AddComponent<scene::EnvironmentComponent>(entity).Unwrap().get();
    environment.environment.assetId = core::AssetId{0x1111U, 0x2222U};
    environment.environment.CacheHandle({8, 2});

    scene_renderer::RenderEnvironmentSystem system(world);
    system.OnUpdate();

    const auto data = GetEnvironmentData(world);
    EXPECT_TRUE(data.hasEnvironment);
    EXPECT_TRUE(data.status == scene_renderer::RenderEnvironmentStatus::Valid);
    EXPECT_TRUE(data.activeEnvironmentCount == 1);
    EXPECT_TRUE((data.environment.assetId == core::AssetId{0x1111U, 0x2222U}));
    EXPECT_TRUE(data.environment.GetCachedHandle().index == 8);
}

TEST(RenderEnvironmentSystem, InactiveEnvironmentIsIgnored) {
    ecs::World world;
    auto entity = world.CreateEntity();
    auto& environment = world.AddComponent<scene::EnvironmentComponent>(entity).Unwrap().get();
    environment.environment.assetId = core::AssetId{0x1111U, 0x2222U};
    environment.isActive = false;

    scene_renderer::RenderEnvironmentSystem system(world);
    system.OnUpdate();

    const auto data = GetEnvironmentData(world);
    EXPECT_TRUE(!data.hasEnvironment);
    EXPECT_TRUE(data.status == scene_renderer::RenderEnvironmentStatus::NoEnvironment);
    EXPECT_TRUE(data.activeEnvironmentCount == 0);
}

TEST(RenderEnvironmentSystem, MultipleActiveEnvironmentsReportInvalidState) {
    ecs::World world;
    auto first = world.CreateEntity();
    auto second = world.CreateEntity();
    auto& envA = world.AddComponent<scene::EnvironmentComponent>(first).Unwrap().get();
    auto& envB = world.AddComponent<scene::EnvironmentComponent>(second).Unwrap().get();
    envA.environment.assetId = core::AssetId{1, 1};
    envB.environment.assetId = core::AssetId{2, 2};

    scene_renderer::RenderEnvironmentSystem system(world);
    system.OnUpdate();

    const auto data = GetEnvironmentData(world);
    EXPECT_TRUE(!data.hasEnvironment);
    EXPECT_TRUE(data.status == scene_renderer::RenderEnvironmentStatus::MultipleActiveEnvironments);
    EXPECT_TRUE(data.activeEnvironmentCount == 2);
    EXPECT_TRUE(data.environment.IsNull());
}

TEST(RenderEnvironmentSystem, ActiveNullEnvironmentRefReportsInvalidState) {
    ecs::World world;
    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<scene::EnvironmentComponent>(entity).IsOk());

    scene_renderer::RenderEnvironmentSystem system(world);
    system.OnUpdate();

    const auto data = GetEnvironmentData(world);
    EXPECT_TRUE(!data.hasEnvironment);
    EXPECT_TRUE(data.status == scene_renderer::RenderEnvironmentStatus::NullEnvironmentRef);
    EXPECT_TRUE(data.activeEnvironmentCount == 1);
    EXPECT_TRUE(data.environment.IsNull());
}
