#include "engine/core/identity/asset_id.h"
#include "engine/ecs/world.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_environment.h"
#include "engine/rendering/scene_renderer/render_environment.h"
#include "engine/rendering/scene_renderer/render_environment_system.h"
#include "engine/scene/components/environment.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

using namespace duct;

TEST(ForwardEnvironment, CachedLocalLayoutChecksActualFragmentArrayCounts) {
    tests::rendering::MockDevice device;
    auto limits = device.GetFeatureProfile().limits;
    limits.maxFragmentSampledImages = limits.maxFragmentSamplers = 27;
    device.SetDeviceLimits(limits);
    auto runtime = gpu_runtime::Runtime::Create({.device = &device});
    ASSERT_TRUE(runtime.IsOk());
    using Binding = rhi::BindingType;
    using Stage = rhi::ShaderStageMask;
    shader::PipelineLayoutDescriptor layout{
        .groups = {{.group = {"Environment"},
                    .resources = {{.group = {"Environment"},
                                   .slot = 0,
                                   .type = Binding::UniformBuffer,
                                   .stages = Stage::Fragment},
                                  {.group = {"Environment"},
                                   .slot = 1,
                                   .type = Binding::CombinedImageSampler,
                                   .stages = Stage::Fragment,
                                   .count = 23}}},
                   {.group = {"Shadow"},
                    .resources = {{.group = {"Shadow"},
                                   .slot = 1,
                                   .type = Binding::CombinedImageSampler,
                                   .stages = Stage::Fragment,
                                   .count = 4},
                                  {.group = {"Shadow"},
                                   .slot = 5,
                                   .type = Binding::CombinedImageSampler,
                                   .stages = Stage::Vertex}}}}};
    auto environment =
        render_pipeline_forward::Environment::Create(device, runtime.Unwrap(), layout);
    ASSERT_TRUE(environment.IsOk());
    ASSERT_TRUE(environment.Unwrap()->EnsureLocalLayout(layout).IsOk());
    for (bool sampler : {false, true}) {
        SCOPED_TRACE(sampler ? "samplers" : "images");
        limits.maxFragmentSampledImages = sampler ? 27 : 26;
        limits.maxFragmentSamplers = sampler ? 26 : 27;
        device.SetDeviceLimits(limits);
        const auto result = environment.Unwrap()->EnsureLocalLayout(layout);
        ASSERT_TRUE(result.IsErr());
        EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
        EXPECT_NE(result.GetError().Message().find("27 fragment"), std::string_view::npos);
    }
}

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
    EXPECT_EQ(data.exposure.exposureMode, scene::ExposureMode::Manual);
    EXPECT_EQ(data.exposure.manualEV, 0.0F);
    EXPECT_EQ(data.exposure.compensationEV, 0.0F);
    EXPECT_EQ(data.exposureIssue, scene::ExposureFieldIssue::None);
    EXPECT_TRUE(data.ambientOcclusion.enabled);
    EXPECT_FLOAT_EQ(data.ambientOcclusion.radius, 0.45F);
    EXPECT_FLOAT_EQ(data.ambientOcclusion.intensity, 1.0F);
    EXPECT_EQ(data.antiAliasing.mode, scene::AntiAliasingMode::Off);
}

TEST(RenderEnvironmentSystem, ExtractsAuthoredAntiAliasingAndReportsAnUnknownMode) {
    ecs::World world;
    auto& environment =
        world.AddComponent<scene::EnvironmentComponent>(world.CreateEntity()).Unwrap().get();
    environment.environment.assetId = {1, 2};
    environment.antiAliasing = scene::AntiAliasingMode::TAA;
    scene_renderer::RenderEnvironmentSystem system(world);
    system.OnUpdate();
    const auto data = GetEnvironmentData(world);
    EXPECT_EQ(data.antiAliasing.mode, scene::AntiAliasingMode::TAA);
    EXPECT_EQ(data.antiAliasingIssue, scene::AntiAliasingFieldIssue::None);
    environment.antiAliasing = static_cast<scene::AntiAliasingMode>(255);
    system.OnUpdate();
    EXPECT_EQ(GetEnvironmentData(world).antiAliasingIssue, scene::AntiAliasingFieldIssue::Mode);
}

TEST(RenderEnvironmentSystem, OneActiveEnvironmentWritesValidData) {
    ecs::World world;
    auto entity = world.CreateEntity();
    auto& environment = world.AddComponent<scene::EnvironmentComponent>(entity).Unwrap().get();
    environment.environment.assetId = core::AssetId{0x1111U, 0x2222U};
    environment.environment.CacheHandle({8, 2});
    environment.exposureMode = scene::ExposureMode::Auto;
    environment.manualEV = 2.5F;
    environment.compensationEV = -1.25F;
    environment.minEV = -12.0F;
    environment.maxEV = 12.0F;
    environment.lowPercent = 15.0F;
    environment.highPercent = 85.0F;
    environment.speedUp = 4.0F;
    environment.speedDown = 2.0F;

    scene_renderer::RenderEnvironmentSystem system(world);
    system.OnUpdate();

    const auto data = GetEnvironmentData(world);
    EXPECT_TRUE(data.hasEnvironment);
    EXPECT_TRUE(data.status == scene_renderer::RenderEnvironmentStatus::Valid);
    EXPECT_TRUE(data.activeEnvironmentCount == 1);
    EXPECT_TRUE((data.environment.assetId == core::AssetId{0x1111U, 0x2222U}));
    EXPECT_TRUE(data.environment.GetCachedHandle().index == 8);
    EXPECT_EQ(data.exposure, environment.Exposure());
    EXPECT_EQ(data.exposureIssue, scene::ExposureFieldIssue::None);

    environment.minEV = 13.0F;
    system.OnUpdate();
    EXPECT_EQ(GetEnvironmentData(world).exposureIssue, scene::ExposureFieldIssue::EVRange);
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

TEST(RenderEnvironmentSystem, ExtractsAmbientOcclusionValuesAndAuthoringIssue) {
    ecs::World world;
    auto& environment =
        world.AddComponent<scene::EnvironmentComponent>(world.CreateEntity()).Unwrap().get();
    environment.environment.assetId = {4, 2};
    environment.aoRadius = 0.65F;
    environment.aoIntensity = 0.35F;
    scene_renderer::RenderEnvironmentSystem system(world);
    system.OnUpdate();
    auto data = GetEnvironmentData(world);
    EXPECT_TRUE(data.ambientOcclusion.enabled);
    EXPECT_FLOAT_EQ(data.ambientOcclusion.radius, 0.65F);
    EXPECT_FLOAT_EQ(data.ambientOcclusion.intensity, 0.35F);
    EXPECT_EQ(data.ambientOcclusionIssue, scene::AmbientOcclusionFieldIssue::None);

    environment.aoIntensity = 1.1F;
    system.OnUpdate();
    EXPECT_EQ(GetEnvironmentData(world).ambientOcclusionIssue,
              scene::AmbientOcclusionFieldIssue::Intensity);
    environment.aoEnabled = false;
    system.OnUpdate();
    data = GetEnvironmentData(world);
    EXPECT_FALSE(data.ambientOcclusion.enabled);
    EXPECT_FLOAT_EQ(data.ambientOcclusion.intensity, 1.1F);
    EXPECT_EQ(data.ambientOcclusionIssue, scene::AmbientOcclusionFieldIssue::None);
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
