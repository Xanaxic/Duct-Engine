#include "engine/rendering/pipelines/forward/environment/ocean_pass.h"
#include "engine/rendering/pipelines/forward/environment/ocean_quadtree.h"
#include "engine/rendering/pipelines/forward/forward_geometry_pass.h"
#include "engine/rendering/pipelines/forward/forward_material_support.h"
#include "engine/rendering/pipelines/forward/forward_pipeline_frame_state.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline_internal.h"
#include "engine/rendering/pipelines/forward/forward_runtime_controls.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/pipelines/forward/local_shadow_atlas.h"
#include "engine/rendering/pipelines/forward/reflection_probe_preview_pass.h"
#include "engine/rendering/pipelines/forward/volumetric_fog_pass.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "engine/scene/components/ocean.h"
#include "tests/shared/irradiance_volume_fixture.h"

#include "engine/camera/camera_system.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/io/vfs.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_core/frame_context.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/scene_renderer/physical_sky.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/mock_rhi_device.h"
#include "tests/shared/rendering/presentation_clear_frame.h"
#include "tests/shared/rendering/preview_sample_scene.h"
#include "tests/shared/temp_dir.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <gtest/gtest.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#ifndef DUCT_SHADER_PACKAGE_ROOT
#define DUCT_SHADER_PACKAGE_ROOT "../../../../shaders"
#endif

#ifndef DUCT_ENGINE_RESOURCE_DIR
#define DUCT_ENGINE_RESOURCE_DIR "resources/engine"
#endif

namespace {

constexpr duct::render::FrameSerial kForwardTestSerial{1};

[[nodiscard]] auto MakeForwardDeviceServices(duct::tests::rendering::MockDevice& device,
                                             duct::gpu_runtime::Runtime& gpuRuntime,
                                             duct::resource::AssetRegistry& assets,
                                             duct::resource::Registry& resources)
    -> duct::render_pipeline_forward::DeviceServices {
    device.EnableIndexedMaterials();
    return duct::render_pipeline_forward::DeviceServices{
        .rhiDevice = &device,
        .gpuRuntime = &gpuRuntime,
        .assetRegistry = &assets,
        .resourceRegistry = &resources,
        .primaryPresentationTarget = device.PrimaryPresentationTarget(),
    };
}

[[nodiscard]] auto MakeForwardSceneSource(duct::ecs::World& world, duct::scene::World& sceneWorld,
                                          duct::scene::ComputeWorldTransforms& transforms,
                                          duct::camera::CameraSystem& cameraSystem,
                                          duct::jobs::JobSystem& jobs, duct::io::VFS& vfs,
                                          duct::resource::AssetRegistry& assets,
                                          duct::resource::Registry& resources)
    -> duct::Result<std::unique_ptr<duct::scene_renderer::RenderSceneSource>> {
    return duct::scene_renderer::RenderSceneSource::Create(
        duct::scene_renderer::RenderSceneSourceDesc{
            .mainWorld = {.world = &world,
                          .sceneWorld = &sceneWorld,
                          .computeWorldTransforms = &transforms,
                          .cameraSystem = &cameraSystem},
            .jobSystem = &jobs,
            .vfs = &vfs,
            .assetRegistry = &assets,
            .resourceRegistry = &resources,
        });
}

[[nodiscard]] auto CaptureForwardTestFrame(
    duct::scene_renderer::RenderSceneSource& source,
    std::shared_ptr<const std::vector<duct::scene_renderer::RenderReflectionProbe>> preview = {},
    std::shared_ptr<const duct::scene_renderer::RenderIrradianceVolume> irradiance = {})
    -> duct::Result<void> {
    return source.Capture({duct::scene_renderer::RenderSceneCaptureRequest{
        .serial = kForwardTestSerial,
        .worldId = source.MainWorldId(),
        .outputId = duct::render::OutputId{"test.swapchain"},
        .frameKind = duct::render::FrameKind::Scene,
        .extent = duct::render::Extent2D{.width = 1280, .height = 720},
        .camera = duct::scene_renderer::EcsCameraRequest{},
        .reflectionPreview = std::move(preview),
        .irradiancePreview = std::move(irradiance),
    }});
}

TEST(ForwardRenderPipeline, EditorCaptureAllowsIncompleteEnvironmentWithoutFallback) {
    using namespace duct;
    io::VFS vfs;
    resource::AssetRegistry assets;
    resource::Registry resources(vfs);
    ecs::World world;
    scene::World sceneWorld(world);
    scene::ComputeWorldTransforms transforms(world);
    camera::CameraSystem camera(world);
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
    auto made =
        MakeForwardSceneSource(world, sceneWorld, transforms, camera, jobs, vfs, assets, resources);
    ASSERT_TRUE(made.IsOk()) << FormatError(made.GetError());
    auto source = std::move(made).Unwrap();
    const auto first = sceneWorld.CreateEntity().Unwrap();
    auto& environment = world.AddComponent<scene::EnvironmentComponent>(first).Unwrap().get();
    environment.manualEV = 2.F;
    environment.bloomEnabled = true;
    environment.fogEnabled = true;
    scene_renderer::RenderSceneCaptureRequest request{
        .serial = kForwardTestSerial,
        .worldId = source->MainWorldId(),
        .outputId = render::OutputId{"test.authoring"},
        .frameKind = render::FrameKind::SceneWithUiComposite,
        .extent = {128, 128},
        .camera = scene_renderer::EcsCameraRequest{},
        .environmentFallback = scene_renderer::RenderSceneEnvironmentFallback{
            scene_renderer::kDefaultEnvironmentAssetId, true}};
    auto captured = source->Capture({request});
    ASSERT_TRUE(captured.IsOk()) << FormatError(captured.GetError());
    const auto& state =
        source->ReadFrame(request.serial, request.outputId).Unwrap().get().scene.environment;
    EXPECT_EQ(state.Source(), scene_renderer::RenderEnvironmentSource::None);
    EXPECT_FALSE(state.drawSkybox);
    EXPECT_FALSE(state.usedFallback);
    EXPECT_FLOAT_EQ(state.scene.exposure.manualEV, 2.F);
    EXPECT_TRUE(state.scene.bloom.enabled);
    EXPECT_TRUE(state.scene.physicalSky.fogEnabled);

    environment.isActive = false;
    ASSERT_TRUE(source->Capture({request}).IsOk());
    const auto& disabled =
        source->ReadFrame(request.serial, request.outputId).Unwrap().get().scene.environment;
    EXPECT_EQ(disabled.Source(), scene_renderer::RenderEnvironmentSource::None);
    EXPECT_FALSE(disabled.usedFallback);
    environment.isActive = true;
    environment.skyMode = scene::SkyMode::Physical;
    ASSERT_TRUE(source->Capture({request}).IsOk());
    EXPECT_EQ(source->ReadFrame(request.serial, request.outputId)
                  .Unwrap()
                  .get()
                  .scene.environment.Source(),
              scene_renderer::RenderEnvironmentSource::PhysicalParameters);
    environment.skyMode = scene::SkyMode::Hdri;
    ASSERT_TRUE(source->Capture({request}).IsOk());

    const auto second = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::EnvironmentComponent>(second).IsOk());
    ASSERT_TRUE(source->Capture({request}).IsOk());
    const auto& conflict =
        source->ReadFrame(request.serial, request.outputId).Unwrap().get().scene.environment;
    EXPECT_EQ(conflict.scene.status,
              scene_renderer::RenderEnvironmentStatus::MultipleActiveEnvironments);
    EXPECT_FALSE(conflict.drawSkybox);
    request.frameKind = render::FrameKind::Scene;
    EXPECT_TRUE(source->Capture({request}).IsErr());
    source.reset();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

[[nodiscard]] auto RunPreparedMockFrame(duct::render_pipeline_forward::PipelineInstance& instance,
                                        duct::tests::rendering::MockDevice& device,
                                        const duct::render::FrameSnapshot& snapshot,
                                        duct::render::FrameContext& frameContext,
                                        duct::frame_graph::Graph* observed = nullptr,
                                        bool submit = true) -> duct::Result<void> {
    using namespace duct;
    DUCT_TRY_ASSIGN(const auto rollback,
                    device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                         "forward fixture rollback"));
    DUCT_TRY_ASSIGN(auto active, tests::rendering::BeginPresentationFrame(
                                     device, device.PrimaryPresentationTarget()));
    instance.SetFrameResourceContext(active.frame);
    frame_graph::Graph local;
    auto& graph = observed ? *observed : local;
    bool needsSettlement = false;
    const auto record = [&]() -> Result<rhi::CommandList*> {
        DUCT_TRY(instance.BuildGraph({.snapshot = snapshot,
                                      .frameGraph = graph,
                                      .frameContext = frameContext,
                                      .acquiredPresentationTargets = active.acquired}));
        DUCT_TRY(graph.Compile());
        DUCT_TRY_ASSIGN(const auto physicalized,
                        instance.PhysicalizeFrameGraph(graph, active.frame, rollback));
        needsSettlement = true;
        DUCT_TRY_ASSIGN(auto* commands, device.BeginCommandList());
        DUCT_TRY(commands->Begin());
        DUCT_TRY(graph.Execute(device, *commands, physicalized));
        DUCT_TRY(commands->End());
        return Result<rhi::CommandList*>::Ok(commands);
    };
    auto commands = record();
    if (commands.IsErr() || !submit) {
        auto aborted = device.AbortPresentationBatch(std::move(active.batch));
        auto settled = needsSettlement ? instance.AbortPhysicalizedFrame(active.frame, rollback)
                                       : Result<void>::Ok();
        if (commands.IsOk()) {
            DUCT_TRY(aborted);
            return settled;
        }
        EXPECT_TRUE(aborted.IsOk()) << FormatError(aborted.GetError());
        EXPECT_TRUE(settled.IsOk()) << FormatError(settled.GetError());
        return Result<void>::Err(std::move(commands).TakeError());
    }
    DUCT_TRY_ASSIGN(auto submission,
                    device.SubmitAndPresent(std::move(active.batch), *commands.Unwrap()));
    const auto* submitted = std::get_if<rhi::SubmittedPresentationBatch>(&submission);
    if (submitted == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState, "Fixture submission was not tracked",
                                 ErrorSubsystem::Rendering);
    }
    const auto progress = submitted->Progress();
    DUCT_TRY(instance.SubmitPhysicalizedFrame(
        active.frame, device.GraphicsRetirementToken(progress, active.frame.frameSerial)));
    device.MarkCompletedGpuProgressForTest(progress);
    return Result<void>::Ok();
}

[[nodiscard]] auto ExtractPublishedFrame(
    duct::render_pipeline_forward::PipelineInstance& instance,
    duct::render::ObjectMaskRequest objectMask = {},
    duct::render::IndirectLightingView indirectView = duct::render::IndirectLightingView::Normal,
    std::shared_ptr<const duct::scene_renderer::RenderIrradianceVolume> irradiance = {},
    duct::tests::rendering::MockDevice* submitDevice = nullptr) -> duct::Result<void> {
    duct::render::FrameToken token;
    duct::render::FrameSnapshot snapshot{.serial = kForwardTestSerial};
    auto begin = instance.BeginFrame(duct::render::FrameBeginContext{
        .snapshot = snapshot,
        .frameToken = token,
    });
    if (begin.IsErr()) {
        return begin;
    }
    auto settings = instance.SetFrameSettings(duct::render_pipeline_forward::PipelineFrameSettings{
        .serial = kForwardTestSerial,
        .views = {{
            .outputId = duct::render::OutputId{"test.swapchain"},
            .clearColor = duct::rhi::ClearColor{0.0F, 0.0F, 0.0F, 1.0F},
            .indirectLightingView = indirectView,
            .objectMask = std::move(objectMask),
            .irradianceVolume = std::move(irradiance),
        }},
    });
    if (settings.IsErr()) {
        (void)instance.EndFrame(duct::render::FrameEndContext{
            .serial = kForwardTestSerial,
            .submitted = false,
        });
        return settings;
    }
    duct::render::FrameContext frameContext;
    auto extract = instance.Extract(duct::render::ExtractContext{
        .snapshot = snapshot,
        .frameContext = frameContext,
    });
    auto submit = duct::Result<void>::Ok();
    if (extract.IsOk() && submitDevice != nullptr) {
        submit = RunPreparedMockFrame(instance, *submitDevice, snapshot, frameContext);
    }
    auto end = instance.EndFrame(duct::render::FrameEndContext{
        .serial = kForwardTestSerial,
        .submitted = submitDevice != nullptr && extract.IsOk() && submit.IsOk(),
    });
    if (extract.IsErr()) {
        return extract;
    }
    return submit.IsOk() ? std::move(end) : std::move(submit);
}

[[nodiscard]] auto
CreateAllowNoEnvironmentPipeline(duct::render_pipeline_forward::DeviceServices device,
                                 const duct::shader::Library& library,
                                 const duct::scene_renderer::RenderSceneSource& sceneSource)
    -> duct::Result<std::unique_ptr<duct::render_pipeline_forward::PipelineInstance>> {
    return duct::render_pipeline_forward::PipelineInstance::Create(
        duct::render_pipeline_forward::PipelineCreateDesc{
            .device = device,
            .shaderLibrary = library,
            .options =
                duct::render_pipeline_forward::PipelineCreateOptions{
                    .environmentPolicy =
                        duct::render_pipeline_forward::EnvironmentPolicy::AllowNoEnvironment,
                },
            .sceneSource = &sceneSource,
        });
}

void MountForwardPreviewResources(duct::io::VFS& vfs,
                                  duct::resource::AssetRegistry& assetRegistry) {
    auto mount = vfs.Mount(duct::io::MountDesc{
        .virtualRoot = "/engine",
        .physicalRoot = DUCT_ENGINE_RESOURCE_DIR,
        .priority = 200,
    });
    ASSERT_TRUE(mount.IsOk()) << mount.GetError().Message();

    const auto registerAsset = [&assetRegistry](duct::core::AssetId id, const char* path,
                                                std::uint64_t typeHash) {
        auto registered = assetRegistry.RegisterAsset(id, path, typeHash);
        ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
    };
    registerAsset(duct::scene_renderer::kBrdfLutAssetId, duct::scene_renderer::kBrdfLutVfsPath,
                  duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash());
    registerAsset(duct::scene_renderer::kPreviewMeshAssetId,
                  duct::scene_renderer::kPreviewMeshVfsPath,
                  duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash());
    registerAsset(duct::scene_renderer::kPreviewTextureAssetId,
                  duct::scene_renderer::kPreviewTextureVfsPath,
                  duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash());
    registerAsset(duct::scene_renderer::kPreviewMaterialAssetId,
                  duct::scene_renderer::kPreviewMaterialVfsPath,
                  duct::resource::Traits<duct::resource::MaterialResource>::GetTypeHash());
}

TEST(ForwardRenderPipeline, ExposesStablePipelineId) {
    duct::render_pipeline_forward::Pipeline pipeline;
    EXPECT_EQ(pipeline.PipelineId().value, "duct.forward");
}

TEST(ForwardRenderPipeline, DrawQueuePipelineStateMatchesTransparencyContract) {
    const auto opaque = duct::render_pipeline_forward::MakeDrawQueuePipelineState(
        duct::scene_renderer::RenderQueue::Opaque, duct::rhi::Format::D32_SFloat);
    ASSERT_TRUE(opaque.IsOk()) << opaque.GetError().Message();
    EXPECT_TRUE(opaque.Unwrap().depthStencil.depthTestEnable);
    EXPECT_TRUE(opaque.Unwrap().depthStencil.depthWriteEnable);
    EXPECT_FALSE(opaque.Unwrap().colorBlend.blendEnable);

    const auto alphaTest = duct::render_pipeline_forward::MakeDrawQueuePipelineState(
        duct::scene_renderer::RenderQueue::AlphaTest, duct::rhi::Format::D32_SFloat);
    ASSERT_TRUE(alphaTest.IsOk()) << alphaTest.GetError().Message();
    EXPECT_TRUE(alphaTest.Unwrap().depthStencil.depthTestEnable);
    EXPECT_TRUE(alphaTest.Unwrap().depthStencil.depthWriteEnable);
    EXPECT_FALSE(alphaTest.Unwrap().colorBlend.blendEnable);

    const auto transparent = duct::render_pipeline_forward::MakeDrawQueuePipelineState(
        duct::scene_renderer::RenderQueue::Transparent, duct::rhi::Format::D32_SFloat);
    ASSERT_TRUE(transparent.IsOk()) << transparent.GetError().Message();
    EXPECT_TRUE(transparent.Unwrap().depthStencil.depthTestEnable);
    EXPECT_FALSE(transparent.Unwrap().depthStencil.depthWriteEnable);
    EXPECT_TRUE(transparent.Unwrap().colorBlend.blendEnable);
    EXPECT_EQ(transparent.Unwrap().colorBlend.srcColorBlendFactor,
              duct::rhi::BlendFactor::SrcAlpha);
    EXPECT_EQ(transparent.Unwrap().colorBlend.dstColorBlendFactor,
              duct::rhi::BlendFactor::OneMinusSrcAlpha);
}

TEST(ForwardRenderPipeline, TransparentSortIsDepthAwareAndDeterministic) {
    auto makeItem = [](float z, duct::core::SceneEntityId sceneId,
                       duct::ecs::EntityHandle runtimeEntity) {
        duct::scene_renderer::RenderItem item;
        item.queue = duct::scene_renderer::RenderQueue::Transparent;
        item.sourceSceneEntity = sceneId;
        item.sourceRuntimeEntity = runtimeEntity;
        item.meshAssetId = duct::core::AssetId{10, 0};
        item.materialAssetId = duct::core::AssetId{20, 0};
        item.worldFromLocal = duct::math::float4x4::TRS(duct::math::float3{0.0F, 0.0F, z},
                                                        duct::math::Quat::Identity(),
                                                        duct::math::float3{1.0F, 1.0F, 1.0F});
        return item;
    };

    std::vector<duct::scene_renderer::RenderItem> items;
    items.push_back(
        makeItem(-2.0F, duct::core::SceneEntityId{3, 0}, duct::ecs::EntityHandle{3, 1}));
    items.push_back(
        makeItem(-8.0F, duct::core::SceneEntityId{1, 0}, duct::ecs::EntityHandle{1, 1}));
    items.push_back(
        makeItem(-8.0F, duct::core::SceneEntityId{2, 0}, duct::ecs::EntityHandle{2, 1}));

    const auto order = duct::render_pipeline_forward::SortTransparentRenderItems(
        items, duct::math::float4x4::Identity());

    ASSERT_TRUE(order.IsOk()) << order.GetError().Message();
    ASSERT_EQ(order.Unwrap().size(), 3U);
    EXPECT_EQ(order.Unwrap()[0], 1U);
    EXPECT_EQ(order.Unwrap()[1], 2U);
    EXPECT_EQ(order.Unwrap()[2], 0U);
}

TEST(ForwardRenderPipeline, TransparentSubmeshesUseTransformedLocalBoundsCenters) {
    std::vector<duct::scene_renderer::RenderItem> items(2);
    for (auto& item : items) {
        item.queue = duct::scene_renderer::RenderQueue::Transparent;
        item.worldFromLocal = duct::math::float4x4::Identity();
    }
    items[0].localBoundsCenter = {0, 0, -2};
    items[1].localBoundsCenter = {0, 0, -8};
    auto order = duct::render_pipeline_forward::SortTransparentRenderItems(
        items, duct::math::float4x4::Identity());
    ASSERT_TRUE(order.IsOk());
    EXPECT_EQ(order.Unwrap(), (std::vector<std::size_t>{1, 0}));
    for (auto& item : items)
        item.worldFromLocal =
            duct::math::float4x4::TRS({}, duct::math::Quat::Identity(), {1, 1, -1});
    order = duct::render_pipeline_forward::SortTransparentRenderItems(
        items, duct::math::float4x4::Identity());
    ASSERT_TRUE(order.IsOk());
    EXPECT_EQ(order.Unwrap(), (std::vector<std::size_t>{0, 1}));
}

TEST(ForwardRenderPipeline, RejectsCreateWithoutForwardAssemblyServices) {
    duct::render_pipeline_forward::Pipeline pipeline;
    duct::render::PipelineCreateContext context{
        .pipelineId = duct::render_pipeline_forward::kRenderPipelineId,
        .capabilities = {},
    };

    auto instance = pipeline.CreateInstance(context);

    EXPECT_TRUE(instance.IsErr());
    EXPECT_EQ(instance.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ForwardRenderPipeline, CreateInstanceBuildsConcreteInstanceThroughPipelineContract) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();

    auto sourceResult = MakeForwardSceneSource(world, sceneWorld, transforms, cameraSystem, jobs,
                                               vfs, assets, resources);
    ASSERT_TRUE(sourceResult.IsOk()) << std::string(sourceResult.GetError().Message());
    auto sceneSource = std::move(sourceResult).Unwrap();
    duct::render_pipeline_forward::PipelineAssemblyServices services{
        duct::render_pipeline_forward::PipelineCreateDesc{
            .device = MakeForwardDeviceServices(device, gpuRuntime, assets, resources),
            .shaderLibrary = library,
            .options = {},
            .sceneSource = sceneSource.get(),
        }};
    duct::render_pipeline_forward::Pipeline pipeline;

    auto instance = pipeline.CreateInstance(duct::render::PipelineCreateContext{
        .pipelineId = duct::render_pipeline_forward::kRenderPipelineId,
        .capabilities = {},
        .assemblyServices = &services,
    });

    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetError().Message());
    auto pipelineInstance = std::move(instance).Unwrap();
    EXPECT_NE(dynamic_cast<duct::render_pipeline_forward::RuntimeControls*>(pipelineInstance.get()),
              nullptr);
    dynamic_cast<duct::render_pipeline_forward::RuntimeControls&>(*pipelineInstance).Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(ForwardRenderPipeline, PreparedGeometryPublishedOnlyAfterSuccessfulExtract) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();

    auto bootstrap =
        duct::tests::rendering::BootstrapPreviewSampleScene(world, sceneWorld, assets, resources);
    ASSERT_TRUE(bootstrap.IsOk()) << bootstrap.GetError().Message();
    auto sourceResult = MakeForwardSceneSource(world, sceneWorld, transforms, cameraSystem, jobs,
                                               vfs, assets, resources);
    ASSERT_TRUE(sourceResult.IsOk()) << std::string(sourceResult.GetError().Message());
    auto sceneSource = std::move(sourceResult).Unwrap();
    auto instance = CreateAllowNoEnvironmentPipeline(
        MakeForwardDeviceServices(device, gpuRuntime, assets, resources), library, *sceneSource);
    ASSERT_TRUE(instance.IsOk()) << instance.GetError().Message();

    auto capture = CaptureForwardTestFrame(*sceneSource);
    ASSERT_TRUE(capture.IsOk()) << capture.GetError().Message();
    auto firstExtract = ExtractPublishedFrame(*instance.Unwrap());
    ASSERT_TRUE(firstExtract.IsOk()) << firstExtract.GetError().Message();
    EXPECT_GT(instance.Unwrap()->GetFrameDiagnostics().preparedGeometryCount, 0U);

    sceneSource->InvalidateFrame();
    auto failedExtract = ExtractPublishedFrame(*instance.Unwrap());
    ASSERT_TRUE(failedExtract.IsErr());
    EXPECT_EQ(instance.Unwrap()->GetFrameDiagnostics().preparedGeometryCount, 0U);

    instance.Unwrap()->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(ForwardPipelineFrameStateMachine, AcceptsExactFrameSequence) {
    duct::render_pipeline_forward::PipelineFrameStateMachine state;

    EXPECT_TRUE(state.BeginFrame().IsOk());
    EXPECT_TRUE(state.BeginExtract().IsOk());
    EXPECT_TRUE(state.CompleteExtract().IsOk());
    EXPECT_TRUE(state.BeginBuildGraph().IsOk());
    EXPECT_TRUE(state.CompleteBuildGraph().IsOk());
    EXPECT_TRUE(state.EndFrame(true).IsOk());
    EXPECT_EQ(state.State(), duct::render_pipeline_forward::PipelineFrameState::Ready);
}

TEST(ForwardPipelineFrameStateMachine, RejectsIllegalOrderAndShutdownUse) {
    duct::render_pipeline_forward::PipelineFrameStateMachine state;

    EXPECT_TRUE(state.BeginExtract().IsErr());
    EXPECT_TRUE(state.BeginBuildGraph().IsErr());
    EXPECT_TRUE(state.EndFrame(true).IsErr());
    EXPECT_TRUE(state.BeginFrame().IsOk());
    EXPECT_TRUE(state.EndFrame(true).IsErr());
    EXPECT_TRUE(state.EndFrame(false).IsOk());
    EXPECT_TRUE(state.BeginFrame().IsOk());
    EXPECT_TRUE(state.BeginExtract().IsOk());
    EXPECT_TRUE(state.CompleteExtract().IsOk());
    EXPECT_TRUE(state.EndFrame(false).IsOk());
    state.Shutdown();
    EXPECT_TRUE(state.BeginFrame().IsErr());
    EXPECT_TRUE(state.BeginExtract().IsErr());
}

TEST(ForwardRenderPipeline, SuccessfulPrepareRecordsCombinedGpuDiagnostics) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();

    auto bootstrap =
        duct::tests::rendering::BootstrapPreviewSampleScene(world, sceneWorld, assets, resources);
    ASSERT_TRUE(bootstrap.IsOk()) << bootstrap.GetError().Message();
    auto sourceResult = MakeForwardSceneSource(world, sceneWorld, transforms, cameraSystem, jobs,
                                               vfs, assets, resources);
    ASSERT_TRUE(sourceResult.IsOk()) << std::string(sourceResult.GetError().Message());
    auto sceneSource = std::move(sourceResult).Unwrap();
    auto instance = CreateAllowNoEnvironmentPipeline(
        MakeForwardDeviceServices(device, gpuRuntime, assets, resources), library, *sceneSource);
    ASSERT_TRUE(instance.IsOk()) << instance.GetError().Message();

    auto capture = CaptureForwardTestFrame(*sceneSource);
    ASSERT_TRUE(capture.IsOk()) << capture.GetError().Message();
    auto tick = ExtractPublishedFrame(*instance.Unwrap(), {},
                                      duct::render::IndirectLightingView::Normal, {}, &device);
    ASSERT_TRUE(tick.IsOk()) << tick.GetError().Message();
    EXPECT_GT(instance.Unwrap()->GetFrameDiagnostics().preparedGeometryCount, 0U);

    auto namedBuffer = gpuRuntime
                           .CreateBuffer({.size = 256,
                                          .usage = duct::rhi::BufferUsage::Uniform,
                                          .debugName = "render_residency_material_ubo"})
                           .Unwrap();
    const auto layout = duct::tests::rendering::CreateMockMaterialBindGroupLayout(device);
    auto namedGroup = gpuRuntime
                          .AllocateBindGroup({.layout = layout,
                                              .debugName = "render_residency_material_bind_group"})
                          .Unwrap();
    const auto streaming = instance.Unwrap()->GetMaterialStreamingMetrics();
    const auto& diagnostics = instance.Unwrap()->GetFrameDiagnostics();
    EXPECT_EQ(streaming.budgetRevision, diagnostics.residency.materialStreaming.budgetRevision);
    EXPECT_GT(streaming.candidateCapBytes, 0U);
    EXPECT_EQ(streaming.candidateCapBytes,
              diagnostics.residency.materialStreaming.candidateCapBytes);
    EXPECT_EQ(diagnostics.materialBindings.livePerMaterialUbos, 1U);
    EXPECT_EQ(diagnostics.materialBindings.livePerMaterialBindGroups, 1U);
    ASSERT_TRUE(
        duct::gpu_runtime::RetireAfterCompletedWork(gpuRuntime, namedGroup, "test group").IsOk());
    ASSERT_TRUE(
        duct::gpu_runtime::RetireAfterCompletedWork(gpuRuntime, namedBuffer, "test buffer").IsOk());
    device.DestroyBindGroupLayout(layout);
    EXPECT_GE(diagnostics.extraction.generatedRenderItemCount, 1U);
    EXPECT_EQ(diagnostics.extraction.hardResourceErrorCount, 0U);
    EXPECT_EQ(diagnostics.hardGpuErrorCount, 0U);
    EXPECT_GE(diagnostics.materialBindings.activeMaterialRows, 1U);
    EXPECT_GT(diagnostics.materialResidentBytes, 0U);
    EXPECT_GE(diagnostics.residency.current.meshCount, 1U);
    EXPECT_GT(diagnostics.residency.current.residentBytes, 0U);
    EXPECT_EQ(diagnostics.residency.current.residentBytes,
              diagnostics.residency.current.meshBytes + diagnostics.residency.current.textureBytes +
                  diagnostics.residency.current.materialBytes +
                  diagnostics.residency.current.environmentBytes);

    instance.Unwrap()->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(ForwardRenderPipeline, BeginFrameAdvancesResidencyFrameClock) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();

    auto bootstrap =
        duct::tests::rendering::BootstrapPreviewSampleScene(world, sceneWorld, assets, resources);
    ASSERT_TRUE(bootstrap.IsOk()) << bootstrap.GetError().Message();
    auto sourceResult = MakeForwardSceneSource(world, sceneWorld, transforms, cameraSystem, jobs,
                                               vfs, assets, resources);
    ASSERT_TRUE(sourceResult.IsOk()) << std::string(sourceResult.GetError().Message());
    auto sceneSource = std::move(sourceResult).Unwrap();
    auto instance = CreateAllowNoEnvironmentPipeline(
        MakeForwardDeviceServices(device, gpuRuntime, assets, resources), library, *sceneSource);
    ASSERT_TRUE(instance.IsOk()) << instance.GetError().Message();

    auto capture = CaptureForwardTestFrame(*sceneSource);
    ASSERT_TRUE(capture.IsOk()) << capture.GetError().Message();
    auto firstTick = ExtractPublishedFrame(*instance.Unwrap(), {},
                                           duct::render::IndirectLightingView::Normal, {}, &device);
    ASSERT_TRUE(firstTick.IsOk()) << firstTick.GetError().Message();
    const auto afterFirstBegin = instance.Unwrap()->GetFrameDiagnostics().residency;
    ASSERT_GE(afterFirstBegin.current.meshCount, 1U);

    duct::render::FrameToken frameToken;
    duct::render::FrameSnapshot snapshot{.serial = kForwardTestSerial};
    auto secondBegin = instance.Unwrap()->BeginFrame(duct::render::FrameBeginContext{
        .snapshot = snapshot,
        .frameToken = frameToken,
    });
    ASSERT_TRUE(secondBegin.IsOk()) << secondBegin.GetError().Message();
    auto secondEnd = instance.Unwrap()->EndFrame(duct::render::FrameEndContext{
        .serial = kForwardTestSerial,
        .submitted = false,
    });
    ASSERT_TRUE(secondEnd.IsOk()) << secondEnd.GetError().Message();

    const auto afterSecondBegin = instance.Unwrap()->GetFrameDiagnostics().residency;
    EXPECT_GT(afterSecondBegin.appliedFrameIndex, afterFirstBegin.appliedFrameIndex);
    EXPECT_EQ(afterSecondBegin.current.meshCount, afterFirstBegin.current.meshCount);
    EXPECT_EQ(afterSecondBegin.current.residentBytes, afterFirstBegin.current.residentBytes);
    EXPECT_EQ(afterSecondBegin.cumulative.evictionsPerformed, 0U);

    instance.Unwrap()->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(ForwardRenderPipeline, BeginFrameReleasesResidencyOfUnloadedMesh) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();

    auto bootstrap =
        duct::tests::rendering::BootstrapPreviewSampleScene(world, sceneWorld, assets, resources);
    ASSERT_TRUE(bootstrap.IsOk()) << bootstrap.GetError().Message();
    auto sourceResult = MakeForwardSceneSource(world, sceneWorld, transforms, cameraSystem, jobs,
                                               vfs, assets, resources);
    ASSERT_TRUE(sourceResult.IsOk()) << std::string(sourceResult.GetError().Message());
    auto sceneSource = std::move(sourceResult).Unwrap();
    auto instance = CreateAllowNoEnvironmentPipeline(
        MakeForwardDeviceServices(device, gpuRuntime, assets, resources), library, *sceneSource);
    ASSERT_TRUE(instance.IsOk()) << instance.GetError().Message();

    auto capture = CaptureForwardTestFrame(*sceneSource);
    ASSERT_TRUE(capture.IsOk()) << capture.GetError().Message();
    auto firstTick = ExtractPublishedFrame(*instance.Unwrap(), {},
                                           duct::render::IndirectLightingView::Normal, {}, &device);
    ASSERT_TRUE(firstTick.IsOk()) << firstTick.GetError().Message();
    const auto afterFirstBegin = instance.Unwrap()->GetFrameDiagnostics().residency;
    ASSERT_GE(afterFirstBegin.current.meshCount, 1U);

    auto loaded = resources.FindLoaded<duct::resource::MeshResource>(
        duct::scene_renderer::kPreviewMeshVfsPath);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    const auto meshHandle = loaded.Unwrap();
    while (resources.IsValid(meshHandle)) {
        ASSERT_TRUE(resources.Unload(meshHandle).IsOk());
    }

    duct::render::FrameToken frameToken;
    duct::render::FrameSnapshot snapshot{.serial = kForwardTestSerial};
    auto secondBegin = instance.Unwrap()->BeginFrame(duct::render::FrameBeginContext{
        .snapshot = snapshot,
        .frameToken = frameToken,
    });
    ASSERT_TRUE(secondBegin.IsOk()) << secondBegin.GetError().Message();
    const auto afterSecondBegin = instance.Unwrap()->GetFrameDiagnostics().residency;
    EXPECT_EQ(afterSecondBegin.current.meshCount, afterFirstBegin.current.meshCount - 1U);
    EXPECT_GE(afterSecondBegin.cumulative.unloadedResourceReleases, 1U);

    instance.Unwrap()->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

class ForwardProductTest : public ::testing::Test {
  protected:
    void SetUp() override {
        device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
        MountForwardPreviewResources(vfs, assets);
        ASSERT_TRUE(jobs.Initialize({}).IsOk());
        auto createdGpu = duct::gpu_runtime::Runtime::Create({
            .device = &device,
            .budgetProvider = [this] { return device.CaptureMemoryBudget(); },
            .uploadStagingReservationProbe =
                [this](std::string_view) {
                    if (!std::exchange(failNextStagingReservation, false))
                        return duct::Result<void>::Ok();
                    return duct::Result<void>::Err(duct::ErrorCode::OutOfMemory,
                                                   "Mock staging reservation refused",
                                                   duct::ErrorSubsystem::Rendering);
                },
        });
        ASSERT_TRUE(createdGpu.IsOk());
        gpu.emplace(std::move(createdGpu).Unwrap());
        auto loaded = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
        ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
        library.emplace(std::move(loaded).Unwrap());
        ASSERT_TRUE(
            duct::tests::rendering::BootstrapPreviewSampleScene(world, scene, assets, resources)
                .IsOk());
        world.ForEachEntityWith<duct::scene::DirectionalLight>(
            [](auto, auto& light) { light.castsShadow = true; });
        auto createdSource =
            MakeForwardSceneSource(world, scene, transforms, camera, jobs, vfs, assets, resources);
        ASSERT_TRUE(createdSource.IsOk());
        source = std::move(createdSource).Unwrap();
        auto createdPipeline = CreateAllowNoEnvironmentPipeline(
            MakeForwardDeviceServices(device, *gpu, assets, resources), *library, *source);
        ASSERT_TRUE(createdPipeline.IsOk()) << createdPipeline.GetError().Message();
        pipeline = std::move(createdPipeline).Unwrap();
    }

    void TearDown() override {
        if (pipeline) {
            pipeline->Shutdown();
        }
        EXPECT_TRUE(jobs.Shutdown().IsOk());
    }

    void Prepare(duct::render::IndirectLightingView indirectView =
                     duct::render::IndirectLightingView::Normal) {
        ASSERT_TRUE(CaptureForwardTestFrame(*source).IsOk());
        ASSERT_TRUE(pipeline->BeginFrame({.snapshot = snapshot, .frameToken = token}).IsOk());
        ASSERT_TRUE(pipeline
                        ->SetFrameSettings({.serial = kForwardTestSerial,
                                            .views = {{.outputId = {"test.swapchain"},
                                                       .indirectLightingView = indirectView}}})
                        .IsOk());
        const auto extracted =
            pipeline->Extract({.snapshot = snapshot, .frameContext = frameContext});
        ASSERT_TRUE(extracted.IsOk()) << duct::FormatError(extracted.GetError());
    }

    void End() {
        ASSERT_TRUE(pipeline->EndFrame({.serial = kForwardTestSerial, .submitted = false}).IsOk());
    }

    void Submit() {
        const auto submitted = RunPreparedMockFrame(*pipeline, device, snapshot, frameContext);
        ASSERT_TRUE(submitted.IsOk()) << duct::FormatError(submitted.GetError());
        ASSERT_TRUE(pipeline->EndFrame({.serial = kForwardTestSerial, .submitted = true}).IsOk());
    }

    bool failNextStagingReservation = false;
    duct::tests::rendering::MockDevice device;
    duct::io::VFS vfs;
    duct::resource::Registry resources{vfs};
    duct::resource::AssetRegistry assets;
    duct::ecs::World world;
    duct::scene::World scene{world};
    duct::scene::ComputeWorldTransforms transforms{world};
    duct::camera::CameraSystem camera{world};
    duct::jobs::JobSystem jobs;
    std::optional<duct::gpu_runtime::Runtime> gpu;
    std::optional<duct::shader::Library> library;
    std::unique_ptr<duct::scene_renderer::RenderSceneSource> source;
    std::unique_ptr<duct::render_pipeline_forward::PipelineInstance> pipeline;
    duct::render::FrameSnapshot snapshot{.serial = kForwardTestSerial};
    duct::render::FrameToken token;
    duct::render::FrameContext frameContext;
};

class OceanPassTest : public ::testing::Test {
  protected:
    void SetUp() override {
        using namespace duct;
        const auto mount =
            vfs.Mount({.virtualRoot = "/engine", .physicalRoot = DUCT_ENGINE_RESOURCE_DIR});
        ASSERT_TRUE(mount.IsOk()) << FormatError(mount.GetError());
        auto runtime = gpu_runtime::Runtime::Create({.device = &device});
        ASSERT_TRUE(runtime.IsOk()) << FormatError(runtime.GetError());
        gpu.emplace(std::move(runtime).Unwrap());
        auto shaders = shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
        ASSERT_TRUE(shaders.IsOk()) << FormatError(shaders.GetError());
        library.emplace(std::move(shaders).Unwrap());
        const rhi::BindGroupLayoutEntry binding{.binding = 0,
                                                .type = rhi::BindingType::UniformBuffer,
                                                .stages = rhi::ShaderStageMask::Fragment};
        for (auto& layout : layouts) {
            const auto created = device.CreateBindGroupLayout({.bindings = std::span{&binding, 1}});
            ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
            layout = created.Unwrap();
        }
    }

    void TearDown() override {
        const auto destroyed = pass.Destroy({});
        EXPECT_TRUE(destroyed.IsOk()) << duct::FormatError(destroyed.GetError());
        for (const auto layout : layouts) {
            if (layout.IsValid())
                device.DestroyBindGroupLayout(layout);
        }
    }

    auto Ensure(duct::rhi::BindGroupLayoutHandle shadow = {}) -> duct::Result<void> {
        using duct::rhi::Format;
        return pass.Ensure(*gpu, *library, resources, layouts[0], layouts[1], shadow,
                           Format::R16G16B16A16_SFloat, Format::D32_SFloat);
    }

    duct::tests::rendering::MockDevice device;
    duct::io::VFS vfs;
    duct::resource::Registry resources{vfs};
    std::optional<duct::gpu_runtime::Runtime> gpu;
    std::optional<duct::shader::Library> library;
    std::array<duct::rhi::BindGroupLayoutHandle, 3> layouts{};
    duct::render_pipeline_forward::OceanPass pass;
};

TEST_F(OceanPassTest, RejectsBlockCompressedFoamBeforeTextureOrBufferAllocation) {
    using namespace duct;
    auto temporary = tests::TempDir::Create("compressed_ocean_foam");
    ASSERT_TRUE(temporary.IsOk()) << FormatError(temporary.GetError());
    const auto& root = temporary.Unwrap().Path();
    const auto directory = root / "textures" / "ocean";
    ASSERT_TRUE(std::filesystem::create_directories(directory));
    // One BC7 block is larger than the mistaken RGBA row for this mip, so the
    // broken implementation rejects the assertion rather than reading out of bounds.
    const resource::TextureResource compressed(1, 1, resource::TextureFormat::BC7_UNorm,
                                               std::vector<std::byte>(16));
    const auto encoded = resource::WriteTextureToBytes(compressed);
    ASSERT_TRUE(encoded.IsOk()) << FormatError(encoded.GetError());
    {
        const auto& bytes = encoded.Unwrap();
        std::ofstream output(directory / "foam_detail.ducttex", std::ios::binary);
        ASSERT_TRUE(output.write(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    }
    const auto mount = vfs.Mount({.virtualRoot = "/engine", .physicalRoot = root, .priority = 1});
    ASSERT_TRUE(mount.IsOk()) << FormatError(mount.GetError());

    const auto textures = device.GetTextureCreateCount();
    const auto buffers = device.GetMockBufferCount();
    const auto result = Ensure();
    ASSERT_TRUE(result.IsErr()) << "Ocean accepted a BC7 foam asset as RGBA8";
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("/engine/textures/ocean/foam_detail.ducttex"),
              std::string::npos);
    EXPECT_EQ(device.GetTextureCreateCount(), textures);
    EXPECT_EQ(device.GetMockBufferCount(), buffers);
}

TEST_F(OceanPassTest, ShadowedPipelineRetryKeepsEveryCreatedHandleOwned) {
    using namespace duct;
    const auto base = Ensure();
    ASSERT_TRUE(base.IsOk()) << FormatError(base.GetError());
    const auto pipelineCount = device.GetPipelineCount();
    const auto graphicsCount = device.GetGraphicsPipelineFormats().size();
    const auto shaderCount = device.GetShaderCount();
    device.SetFailGraphicsPipelineCreateOnCall(graphicsCount + 2);

    const auto failed = Ensure(layouts[2]);
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(failed.GetError().Code(), ErrorCode::BackendFailure);
    EXPECT_EQ(device.GetPipelineCount(), pipelineCount + 2); // Layout and first graphics PSO.
    EXPECT_EQ(device.GetShaderCount(), shaderCount + 2);
    const auto retried = Ensure(layouts[2]);
    ASSERT_TRUE(retried.IsOk()) << FormatError(retried.GetError());
    EXPECT_EQ(device.GetPipelineCount(), pipelineCount + 3); // Only the missing PSO was added.
    EXPECT_EQ(device.GetGraphicsPipelineFormats().size(), graphicsCount + 2);
    EXPECT_EQ(device.GetShaderCount(), shaderCount + 2);

    const auto destroyed = pass.Destroy({});
    ASSERT_TRUE(destroyed.IsOk()) << FormatError(destroyed.GetError());
    for (auto i = pipelineCount + 1; i <= device.GetPipelineCount(); ++i)
        EXPECT_EQ(device.GetPipelineDestroyCount(static_cast<std::uint32_t>(i)), 1U) << i;
    for (auto i = shaderCount + 1; i <= device.GetShaderCount(); ++i)
        EXPECT_EQ(device.GetShaderDestroyCount(static_cast<std::uint32_t>(i)), 1U) << i;
}

TEST_F(ForwardProductTest, AbortedOceanSpectrumRestoresCpuConstantsWithoutResettingGpuHistory) {
    using namespace duct;
    const auto created = scene.CreateEntity();
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    const auto entity = created.Unwrap();
    ASSERT_TRUE(scene.SetTransform(entity, {}).IsOk());
    const scene::OceanComponent seaA{.quality = scene::OceanQuality::Low};
    ASSERT_TRUE(world.AddComponent<scene::OceanComponent>(entity, seaA).IsOk());
    auto* ocean = world.TryGetComponent<scene::OceanComponent>(entity);
    ASSERT_NE(ocean, nullptr);

    struct Observation {
        std::array<float, 4> capillary{}, foamTransport{};
        std::array<float, 2> foamDrift{};
        bool spectrumInit = false, capillaryInit = false, foamInit = false;
    };
    const auto frame = [&](bool submit, Observation& observed) {
        const auto& commands = device.RecordedCommands();
        const auto firstBinding = commands.recordedBindGroups.size();
        const auto firstPush = commands.recordedPushConstants.size();
        ASSERT_NO_FATAL_FAILURE(Prepare());
        const auto run =
            RunPreparedMockFrame(*pipeline, device, snapshot, frameContext, nullptr, submit);
        ASSERT_TRUE(run.IsOk()) << FormatError(run.GetError());
        const auto ended = pipeline->EndFrame({.serial = kForwardTestSerial, .submitted = submit});
        ASSERT_TRUE(ended.IsOk()) << FormatError(ended.GetError());

        bool sawSurface = false;
        for (std::size_t i = firstBinding; i < commands.recordedBindGroups.size(); ++i) {
            const auto& layout = device.RecordedPipeline(commands.recordedBindGroupLayouts[i]);
            if (!layout.name.starts_with("ocean_surface") ||
                commands.recordedBindGroupSlots[i] != 1)
                continue;
            const auto& writes = device.GetBindGroupWrites(commands.recordedBindGroups[i]);
            const auto ubo = std::ranges::find(writes, 5U, &rhi::BindGroupWrite::binding);
            ASSERT_NE(ubo, writes.end());
            const auto& bytes = device.GetMockBuffer(ubo->buffer.buffer).storage;
            constexpr std::size_t kCapillaryOffset = 256;
            constexpr std::size_t kFoamTransportOffset = 320;
            ASSERT_GE(bytes.size(), kFoamTransportOffset + sizeof(observed.foamTransport));
            std::memcpy(observed.capillary.data(), bytes.data() + kCapillaryOffset,
                        sizeof(observed.capillary));
            std::memcpy(observed.foamTransport.data(), bytes.data() + kFoamTransportOffset,
                        sizeof(observed.foamTransport));
            sawSurface = true;
        }
        ASSERT_TRUE(sawSurface);

        bool sawFoamSource = false;
        for (std::size_t i = firstPush; i < commands.recordedPushConstants.size(); ++i) {
            const auto& layout = device.RecordedPipeline(commands.recordedPushConstantLayouts[i]);
            observed.spectrumInit |= layout.name == "scene_renderer.ocean_spectrum_init";
            observed.capillaryInit |= layout.name == "scene_renderer.ocean_capillary_init";
            observed.foamInit |= layout.name == "scene_renderer.ocean_foam_initialize";
            if (layout.name != "scene_renderer.ocean_foam_source")
                continue;
            const auto& bytes = commands.recordedPushConstants[i];
            constexpr std::size_t kFoamDriftOffset = 80;
            ASSERT_GE(bytes.size(), kFoamDriftOffset + sizeof(observed.foamDrift));
            std::memcpy(observed.foamDrift.data(), bytes.data() + kFoamDriftOffset,
                        sizeof(observed.foamDrift));
            sawFoamSource = true;
        }
        ASSERT_TRUE(sawFoamSource);
    };

    Observation first, steady, aborted, recovered;
    ASSERT_NO_FATAL_FAILURE(frame(true, first));
    EXPECT_TRUE(first.spectrumInit);
    EXPECT_TRUE(first.capillaryInit);
    EXPECT_TRUE(first.foamInit);
    ASSERT_NO_FATAL_FAILURE(frame(true, steady));
    ocean->seaState = 5.0F;
    ocean->windDirectionDeg = 90.0F;
    ASSERT_NO_FATAL_FAILURE(frame(false, aborted));
    EXPECT_TRUE(aborted.spectrumInit);
    EXPECT_TRUE(aborted.capillaryInit);
    EXPECT_NE(aborted.capillary, steady.capillary);
    EXPECT_NE(aborted.foamDrift, steady.foamDrift);
    *ocean = seaA;
    ASSERT_NO_FATAL_FAILURE(frame(true, recovered));
    EXPECT_EQ(recovered.capillary, steady.capillary);
    EXPECT_EQ(recovered.foamTransport, steady.foamTransport);
    EXPECT_EQ(recovered.foamDrift, steady.foamDrift);
    EXPECT_FALSE(recovered.spectrumInit);
    EXPECT_FALSE(recovered.capillaryInit);
    EXPECT_FALSE(recovered.foamInit);
}

TEST_F(ForwardProductTest, OceanGraphAndResourcesFollowTheActiveScene) {
    using namespace duct;
    const auto renderFrame = [&](frame_graph::Graph& observed) {
        ASSERT_NO_FATAL_FAILURE(Prepare());
        const auto submitted =
            RunPreparedMockFrame(*pipeline, device, snapshot, frameContext, &observed);
        ASSERT_TRUE(submitted.IsOk()) << FormatError(submitted.GetError());
        ASSERT_TRUE(pipeline->EndFrame({.serial = kForwardTestSerial, .submitted = true}).IsOk());
    };
    frame_graph::Graph dry;
    ASSERT_NO_FATAL_FAILURE(renderFrame(dry));
    const auto oceanDeclarations = [](const frame_graph::Graph& graph) {
        const auto& passes = graph.GetBuilder().GetDeclarations();
        return std::ranges::count_if(passes,
                                     [](const auto& p) { return p.name.starts_with("ocean_"); });
    };
    EXPECT_EQ(oceanDeclarations(dry), 0);
    const auto beforePipelines = device.GetPipelineCount();
    const auto beforeTextures = device.GetTextureCreateCount();

    const auto created = scene.CreateEntity();
    ASSERT_TRUE(created.IsOk());
    const auto entity = created.Unwrap();
    ASSERT_TRUE(scene.SetTransform(entity, {}).IsOk());
    ASSERT_TRUE(world
                    .AddComponent<scene::OceanComponent>(
                        entity, scene::OceanComponent{.quality = scene::OceanQuality::Low})
                    .IsOk());

    frame_graph::Graph wet;
    ASSERT_NO_FATAL_FAILURE(renderFrame(wet));
    const auto& passes = wet.GetBuilder().GetDeclarations();
    const auto find = [&](std::string_view name) {
        return std::ranges::find_if(passes,
                                    [&](const auto& p) { return p.name.starts_with(name); });
    };
    auto previous = find("ocean_spectrum_init/");
    ASSERT_NE(previous, passes.end());
    for (const auto* name : {"ocean_spectrum_evolve/", "ocean_pack_displacement/", "ocean_fft_h/",
                             "ocean_fft_v/", "ocean_assemble/", "ocean_displacement_mips/"}) {
        const auto current = find(name);
        ASSERT_NE(current, passes.end());
        EXPECT_LT(std::distance(passes.begin(), previous), std::distance(passes.begin(), current));
        const auto transfer = std::ranges::find_if(previous->uses, [&](const auto& writer) {
            return writer.state == rhi::ResourceState::ShaderWrite &&
                   std::ranges::any_of(current->uses, [&](const auto& reader) {
                       return reader.resource == writer.resource &&
                              (reader.state == rhi::ResourceState::ShaderRead ||
                               reader.state == rhi::ResourceState::ShaderWrite);
                   });
        });
        EXPECT_NE(transfer, previous->uses.end()) << name;
        previous = current;
    }
    const auto afterPipelines = device.GetPipelineCount();
    ASSERT_GT(afterPipelines, beforePipelines);
    std::vector<std::uint32_t> oceanImages;
    for (auto i = beforeTextures + 1; i <= device.GetTextureCreateCount(); ++i) {
        const rhi::TextureHandle handle{static_cast<std::uint32_t>(i), 1};
        if (device.GetTextureDebugName(handle) == "ocean_fft_image")
            oceanImages.push_back(handle.index);
    }
    ASSERT_EQ(oceanImages.size(), 11);
    frame_graph::Graph stable;
    ASSERT_NO_FATAL_FAILURE(renderFrame(stable));
    EXPECT_EQ(oceanDeclarations(stable), oceanDeclarations(wet) - 3);
    ASSERT_NE(find("ocean_foam_source/"), passes.end());
    const auto& steady = stable.GetBuilder().GetDeclarations();
    const auto steadySource = std::ranges::find_if(
        steady, [](const auto& p) { return p.name.starts_with("ocean_foam_source/"); });
    const auto steadyFoam = std::ranges::find_if(
        steady, [](const auto& p) { return p.name.starts_with("ocean_foam_step_0/"); });
    ASSERT_NE(steadySource, steady.end());
    ASSERT_NE(steadyFoam, steady.end());
    unsigned sharedFoamInputs = 0;
    for (const auto& use : steadySource->uses) {
        if (use.state == rhi::ResourceState::ShaderWrite &&
            std::ranges::any_of(steadyFoam->uses, [&](const auto& read) {
                return use.resource == read.resource &&
                       read.state == rhi::ResourceState::ShaderRead;
            }))
            ++sharedFoamInputs;
    }
    EXPECT_EQ(sharedFoamInputs, 2U); // Birth and the co-produced transport velocity.
    ASSERT_NE(find("ocean_foam_step_0/"), passes.end());
    ASSERT_NE(find("ocean_foam_mips/"), passes.end());
    ASSERT_NE(find("ocean_surface/"), passes.end());
    for (const auto* pass : {"ocean_capillary_assemble/", "ocean_capillary_slope_mips/",
                             "ocean_capillary_moment_mips/", "ocean_macro_vertices/",
                             "ocean_macro_max_mips/", "ocean_macro_sun/", "ocean_macro_sky/"}) {
        const auto output = find(pass);
        ASSERT_NE(output, passes.end()) << pass;
        EXPECT_LT(std::distance(passes.begin(), output),
                  std::distance(passes.begin(), find("ocean_surface/")));
    }
    const auto surface = find("ocean_surface/");
    for (const auto* name : {"ocean_macro_sun/", "ocean_macro_sky/"}) {
        const auto visibility = find(name);
        ASSERT_LT(visibility, surface);
        ASSERT_LT(find("ocean_macro_max_mips/"), visibility);
        EXPECT_TRUE(std::ranges::any_of(visibility->uses, [&](const auto& written) {
            return written.state == rhi::ResourceState::ShaderWrite &&
                   std::ranges::any_of(surface->uses, [&](const auto& read) {
                       return written.resource == read.resource &&
                              read.state == rhi::ResourceState::ShaderRead;
                   });
        })) << name;
    }
    EXPECT_LT(std::distance(passes.begin(), find("ocean_foam_mips/")),
              std::distance(passes.begin(), find("ocean_surface/")));

    world.TryGetComponent<scene::OceanComponent>(entity)->isActive = false;
    frame_graph::Graph inactive;
    ASSERT_NO_FATAL_FAILURE(renderFrame(inactive));
    EXPECT_EQ(oceanDeclarations(inactive), 0);
    frame_graph::Graph afterRetirement;
    ASSERT_NO_FATAL_FAILURE(renderFrame(afterRetirement));
    gpu->CollectRetired();
    EXPECT_EQ(oceanDeclarations(afterRetirement), 0);
    for (auto image : oceanImages)
        EXPECT_TRUE(device.GetTextureDestroyed(image));
    for (auto i = beforePipelines + 1; i <= afterPipelines; ++i)
        EXPECT_TRUE(device.GetPipelineDestroyed(static_cast<std::uint32_t>(i)));
}

TEST_F(ForwardProductTest, OceanReflectionBindingsSurviveToggleAbortResizeAndPrepareRetry) {
    using namespace duct;
    const auto entity = scene.CreateEntity().Unwrap();
    auto added = world.AddComponent<scene::OceanComponent>(
        entity, scene::OceanComponent{.ssrStrength = 0, .quality = scene::OceanQuality::Low});
    ASSERT_TRUE(added.IsOk()) << FormatError(added.GetError());
    auto& sea = added.Unwrap().get();
    unsigned w = 1437, h = 813;
    const auto frame = [&](bool submit, bool fail = false) {
        device.SetPrimaryPresentationTarget(w, h, rhi::Format::B8G8R8A8_UNorm);
        auto captured = source->Capture(
            {scene_renderer::RenderSceneCaptureRequest{.serial = kForwardTestSerial,
                                                       .worldId = source->MainWorldId(),
                                                       .outputId = {"test.swapchain"},
                                                       .extent = {w, h}}});
        ASSERT_TRUE(captured.IsOk()) << FormatError(captured.GetError());
        auto begun = pipeline->BeginFrame({.snapshot = snapshot, .frameToken = token});
        ASSERT_TRUE(begun.IsOk()) << FormatError(begun.GetError());
        auto settings = pipeline->SetFrameSettings(
            {.serial = kForwardTestSerial, .views = {{.outputId = {"test.swapchain"}}}});
        ASSERT_TRUE(settings.IsOk()) << FormatError(settings.GetError());
        auto extracted = pipeline->Extract({.snapshot = snapshot, .frameContext = frameContext});
        ASSERT_TRUE(extracted.IsOk()) << FormatError(extracted.GetError());
        frame_graph::Graph graph;
        const auto first = device.RecordedCommands().recordedBindGroups.size();
        auto run = RunPreparedMockFrame(*pipeline, device, snapshot, frameContext, &graph, submit);
        auto ended =
            pipeline->EndFrame({.serial = kForwardTestSerial, .submitted = submit && run.IsOk()});
        ASSERT_TRUE(ended.IsOk()) << FormatError(ended.GetError());
        if (fail) {
            ASSERT_TRUE(run.IsErr());
            EXPECT_EQ(run.GetError().Code(), ErrorCode::BackendFailure);
            return;
        }
        ASSERT_TRUE(run.IsOk()) << FormatError(run.GetError());
        const bool active = sea.isActive && sea.ssrStrength > 0;
        const auto& passes = graph.GetBuilder().GetDeclarations();
        // This camera intersects the wave envelope. Refraction keeps its depth pyramid
        // across an SSR toggle, but its colour pyramid, trace and resolve must disappear.
        EXPECT_EQ(std::ranges::count_if(
                      passes, [](const auto& p) { return p.name.starts_with("forward_hiz/"); }),
                  sea.isActive ? 1 : 0);
        for (const auto* prefix : {"ocean_ssr_color_pyramid/", "ocean_ssr_prepare/",
                                   "ocean_ssr_trace/", "ocean_ssr_resolve/"})
            EXPECT_EQ(std::ranges::count_if(
                          passes, [&](const auto& p) { return p.name.starts_with(prefix); }),
                      active ? 1 : 0)
                << prefix;
        const auto& resources = graph.GetBuilder().GetResourceDeclarations();
        for (const auto name : {"ocean_ssr_geom", "ocean_ssr_depth", "ocean_ssr_hit",
                                "ocean_ssr_resolved", "OceanSSRColorPyramid"}) {
            const auto target = std::ranges::find(resources, name,
                                                  &frame_graph::Builder::ResourceDeclaration::name);
            ASSERT_EQ(target != resources.end(), active) << name;
            if (!active)
                continue;
            const bool pyramid = std::string_view{name} == "OceanSSRColorPyramid";
            EXPECT_EQ(target->desc.width, pyramid ? (w + 1) / 2 : w) << name;
            EXPECT_EQ(target->desc.height, pyramid ? (h + 1) / 2 : h) << name;
            EXPECT_EQ(target->desc.mipLevels, pyramid ? 5U : 1U) << name;
        }
        const auto& cmd = device.RecordedCommands();
        bool sawSurface = false;
        for (auto i = first; i < cmd.recordedBindGroups.size(); ++i) {
            if (cmd.recordedBindGroupSlots[i] != 1 ||
                !device.RecordedPipeline(cmd.recordedBindGroupLayouts[i])
                     .name.starts_with("ocean_surface"))
                continue;
            sawSurface = true;
            const auto& writes = device.GetBindGroupWrites(cmd.recordedBindGroups[i]);
            const auto reflection =
                std::find_if(writes.rbegin(), writes.rend(),
                             [](const auto& entry) { return entry.binding == 15; });
            ASSERT_NE(reflection, writes.rend());
            ASSERT_TRUE(reflection->image.texture.IsValid());
            EXPECT_EQ(device.GetTextureDesc(reflection->image.texture).width, active ? w : 1U);
            EXPECT_EQ(std::ranges::count(writes, 16U, &rhi::BindGroupWrite::binding), 0U);
        }
        EXPECT_EQ(sawSurface, sea.isActive);
    };
    ASSERT_NO_FATAL_FAILURE(frame(true));
    sea.ssrStrength = 1;
    const auto firstPipeline = device.GetPipelineCount(), firstShader = device.GetShaderCount();
    device.SetFailGraphicsPipelineCreateOnCall(device.GetGraphicsPipelineFormats().size() + 1);
    ASSERT_NO_FATAL_FAILURE(frame(false, true));
    ASSERT_NO_FATAL_FAILURE(frame(false));
    w = 1439;
    h = 811;
    ASSERT_NO_FATAL_FAILURE(frame(true));
    sea.ssrStrength = 0;
    ASSERT_NO_FATAL_FAILURE(frame(true));
    sea.isActive = false;
    ASSERT_NO_FATAL_FAILURE(frame(true));
    pipeline->Shutdown();
    pipeline.reset();
    for (auto i = firstPipeline + 1; i <= device.GetPipelineCount(); ++i)
        EXPECT_EQ(device.GetPipelineDestroyCount(static_cast<unsigned>(i)), 1U) << i;
    for (auto i = firstShader + 1; i <= device.GetShaderCount(); ++i)
        EXPECT_EQ(device.GetShaderDestroyCount(static_cast<unsigned>(i)), 1U) << i;
}

class OceanMacroOcclusionTest : public ForwardProductTest,
                                public ::testing::WithParamInterface<bool> {};

TEST_P(OceanMacroOcclusionTest, DrawUsesCurrentMapsAndDisabledFramesSkipMacroWork) {
    using namespace duct;
    namespace fg = frame_graph;
    const auto entity = scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.SetTransform(entity, {}).IsOk());
    ASSERT_TRUE(world
                    .AddComponent<scene::OceanComponent>(
                        entity, scene::OceanComponent{.waveOcclusionStrength = 0.0F,
                                                      .quality = scene::OceanQuality::Low})
                    .IsOk());
    auto& settings = *world.TryGetComponent<scene::OceanComponent>(entity);
    std::size_t withoutMacro = 0;
    const auto render = [&](float strength, bool submit, bool initialized, bool baseline = false) {
        SCOPED_TRACE(::testing::Message() << "strength=" << strength << ", submit=" << submit
                                          << ", committed maps=" << initialized);
        settings.waveOcclusionStrength = strength;
        const bool enabled = strength > 0.0F;
        const auto& commands = device.RecordedCommands();
        const auto firstBinding = commands.recordedBindGroups.size();
        const auto firstDispatch = commands.recordedDispatches.size();
        fg::Graph graph;
        ASSERT_NO_FATAL_FAILURE(Prepare());
        const auto ran =
            RunPreparedMockFrame(*pipeline, device, snapshot, frameContext, &graph, submit);
        ASSERT_TRUE(ran.IsOk()) << FormatError(ran.GetError());
        const auto ended = pipeline->EndFrame({.serial = kForwardTestSerial, .submitted = submit});
        ASSERT_TRUE(ended.IsOk()) << FormatError(ended.GetError());
        const auto dispatches = commands.recordedDispatches.size() - firstDispatch;
        if (baseline)
            withoutMacro = dispatches;
        if (withoutMacro != 0)
            EXPECT_EQ(dispatches, withoutMacro + (enabled ? 13U : 0U));
        EXPECT_EQ(graph.GetLastDebugDump().text.find("ocean_macro_") != std::string::npos, enabled);

        const auto& builder = graph.GetBuilder();
        const auto isVisibilityMap = [](const fg::Builder::ResourceDeclaration& resource) {
            return resource.name == "ocean_fft_image" &&
                   resource.desc.format == rhi::Format::R16_SFloat;
        };
        const auto& imports = builder.GetResourceDeclarations();
        EXPECT_EQ(std::ranges::count_if(imports, isVisibilityMap), enabled ? 2 : 0);
        for (const auto& resource : imports) {
            if (isVisibilityMap(resource))
                EXPECT_EQ(resource.desc.initialState, initialized ? rhi::ResourceState::ShaderRead
                                                                  : rhi::ResourceState::Undefined);
        }
        const auto& passes = builder.GetDeclarations();
        const auto draw = std::ranges::find_if(
            passes, [](const auto& pass) { return pass.name.starts_with("ocean_surface/"); });
        ASSERT_NE(draw, passes.end());
        const auto reads = std::ranges::count_if(draw->uses, [&](const auto& use) {
            const auto* resource = builder.FindResourceDeclarationFor(use.resource);
            return resource && isVisibilityMap(*resource) &&
                   use.state == rhi::ResourceState::ShaderRead;
        });
        EXPECT_EQ(reads, enabled ? 2 : 0);

        bool sawSurface = false;
        for (auto i = firstBinding; i < commands.recordedBindGroups.size(); ++i) {
            const auto& layout = device.RecordedPipeline(commands.recordedBindGroupLayouts[i]);
            if (!layout.name.starts_with("ocean_surface") ||
                commands.recordedBindGroupSlots[i] != 1)
                continue;
            sawSurface = true;
            const auto& writes = device.GetBindGroupWrites(commands.recordedBindGroups[i]);
            const auto detail = std::ranges::find(writes, 4U, &rhi::BindGroupWrite::binding);
            const auto ubo = std::ranges::find(writes, 5U, &rhi::BindGroupWrite::binding);
            ASSERT_NE(detail, writes.end());
            ASSERT_NE(ubo, writes.end());
            for (const auto binding : {10U, 11U}) {
                const auto sampled =
                    std::ranges::find(writes, binding, &rhi::BindGroupWrite::binding);
                ASSERT_NE(sampled, writes.end());
                if (enabled) {
                    const auto map = std::ranges::find_if(imports, [&](const auto& resource) {
                        return isVisibilityMap(resource) &&
                               resource.desc.width == (binding == 10 ? 256U : 128U);
                    });
                    ASSERT_NE(map, imports.end());
                    EXPECT_EQ(sampled->image.texture, map->texture) << binding;
                } else {
                    EXPECT_EQ(sampled->image.texture, detail->image.texture) << binding;
                }
            }
            constexpr std::size_t kMacroStrengthOffset = 308; // ocean_draw.hlsli: macroSettings.y
            const auto& bytes = device.GetMockBuffer(ubo->buffer.buffer).storage;
            float actual = -1.0F;
            ASSERT_GE(bytes.size(), kMacroStrengthOffset + sizeof(actual));
            std::memcpy(&actual, bytes.data() + kMacroStrengthOffset, sizeof(actual));
            EXPECT_FLOAT_EQ(actual, strength);
        }
        EXPECT_TRUE(sawSurface);
    };
    ASSERT_NO_FATAL_FAILURE(render(0.0F, true, false));
    ASSERT_NO_FATAL_FAILURE(render(0.0F, true, false, true));
    if (GetParam()) {
        ASSERT_NO_FATAL_FAILURE(render(1.0F, false, false));
        ASSERT_NO_FATAL_FAILURE(render(0.0F, true, false));
    }
    ASSERT_NO_FATAL_FAILURE(render(1.0F, true, false));
    ASSERT_NO_FATAL_FAILURE(render(1.0F, true, true));
    ASSERT_NO_FATAL_FAILURE(render(0.0F, true, true));
    ASSERT_NO_FATAL_FAILURE(render(1.0F, true, true));
}

INSTANTIATE_TEST_SUITE_P(Enablement, OceanMacroOcclusionTest, ::testing::Bool(),
                         [](const ::testing::TestParamInfo<bool>& info) {
                             return info.param ? "FirstEnablementAborted"
                                               : "FirstEnablementSubmitted";
                         });

TEST_F(ForwardProductTest, OceanContactFieldFeedsFoamOnlyFromMeshesCrossingStillWater) {
    using namespace duct;
    ecs::EntityHandle mesh;
    world.ForEachEntityWith<scene::MeshRenderer>([&](auto entity, auto&) { mesh = entity; });
    const auto ocean = scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.SetTransform(ocean, {}).IsOk());
    ASSERT_TRUE(world
                    .AddComponent<scene::OceanComponent>(
                        ocean, scene::OceanComponent{.quality = scene::OceanQuality::Low})
                    .IsOk());
    const auto renderAt = [&](float height, frame_graph::Graph& observed) {
        ASSERT_TRUE(scene.SetTransform(mesh, {.position = {0, height, 0}}).IsOk());
        ASSERT_NO_FATAL_FAILURE(Prepare());
        const auto submitted =
            RunPreparedMockFrame(*pipeline, device, snapshot, frameContext, &observed);
        ASSERT_TRUE(submitted.IsOk()) << FormatError(submitted.GetError());
        ASSERT_TRUE(pipeline->EndFrame({.serial = kForwardTestSerial, .submitted = true}).IsOk());
    };

    frame_graph::Graph crossing;
    ASSERT_NO_FATAL_FAILURE(renderAt(0.0F, crossing));
    const auto& passes = crossing.GetBuilder().GetDeclarations();
    const auto index = [&](std::string_view name) {
        return std::distance(passes.begin(), std::ranges::find_if(passes, [&](const auto& p) {
                                 return p.name.starts_with(name);
                             }));
    };
    const auto end = std::ssize(passes);
    auto previous = index("ocean_contact_sections/");
    ASSERT_LT(previous, end);
    for (const auto* name : {"ocean_contact_seed/", "ocean_contact_jfa_32/", "ocean_contact_jfa_1/",
                             "ocean_contact_distance/", "ocean_foam_source/"}) {
        const auto current = index(name);
        ASSERT_LT(current, end) << name;
        EXPECT_LT(previous, current) << name;
        previous = current;
    }
    const auto& distance = passes[index("ocean_contact_distance/")];
    const auto& foamSource = passes[index("ocean_foam_source/")];
    EXPECT_TRUE(std::ranges::any_of(distance.uses, [&](const auto& written) {
        return written.state == rhi::ResourceState::ShaderWrite &&
               std::ranges::any_of(foamSource.uses, [&](const auto& read) {
                   return read.resource == written.resource &&
                          read.state == rhi::ResourceState::ShaderRead;
               });
    }));

    // Wholly above or below the still water, a mesh does not touch the sea.
    for (const float height : {10.0F, -10.0F}) {
        frame_graph::Graph apart;
        ASSERT_NO_FATAL_FAILURE(renderAt(height, apart));
        const auto& declarations = apart.GetBuilder().GetDeclarations();
        EXPECT_NE(std::ranges::find_if(
                      declarations,
                      [](const auto& p) { return p.name.starts_with("ocean_foam_source/"); }),
                  declarations.end());
        EXPECT_EQ(
            std::ranges::count_if(
                declarations, [](const auto& p) { return p.name.starts_with("ocean_contact_"); }),
            0)
            << height;
    }
}

TEST_F(ForwardProductTest, OceanCausticsMapSunlightRefractedBelowStillWater) {
    using namespace duct;
    // The sample sun sets below the horizon; raise it so light enters the water.
    ecs::EntityHandle sun;
    world.ForEachEntityWith<scene::DirectionalLight>([&](auto id, auto&) { sun = id; });
    ASSERT_TRUE(
        scene
            .SetTransform(
                sun,
                {.rotation = math::TryFromToRotation({0, 0, -1}, {0.35F, 0.8F, -0.45F}).Unwrap()})
            .IsOk());
    const auto ocean = scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.SetTransform(ocean, {}).IsOk());
    ASSERT_TRUE(world
                    .AddComponent<scene::OceanComponent>(
                        ocean, scene::OceanComponent{.quality = scene::OceanQuality::Low})
                    .IsOk());
    const auto render = [&](frame_graph::Graph& observed) {
        ASSERT_NO_FATAL_FAILURE(Prepare());
        const auto submitted =
            RunPreparedMockFrame(*pipeline, device, snapshot, frameContext, &observed);
        ASSERT_TRUE(submitted.IsOk()) << FormatError(submitted.GetError());
        ASSERT_TRUE(pipeline->EndFrame({.serial = kForwardTestSerial, .submitted = true}).IsOk());
    };
    const auto find = [](const frame_graph::Graph& graph, std::string_view name) {
        const auto& passes = graph.GetBuilder().GetDeclarations();
        return std::ranges::find_if(passes,
                                    [&](const auto& p) { return p.name.starts_with(name); });
    };

    frame_graph::Graph caustic;
    ASSERT_NO_FATAL_FAILURE(render(caustic));
    const auto end = caustic.GetBuilder().GetDeclarations().end();
    const auto refracted = find(caustic, "shadow_depth_refracted/");
    ASSERT_NE(refracted, end);
    // Opaque receivers take their underwater sun from it; water reads that sun back.
    for (const auto* reader : {"scene_color/", "ocean_surface/"}) {
        const auto pass = find(caustic, reader);
        ASSERT_NE(pass, end) << reader;
        EXPECT_LT(refracted, pass) << reader;
        EXPECT_TRUE(std::ranges::any_of(refracted->uses, [&](const auto& written) {
            return written.state == rhi::ResourceState::DepthWrite &&
                   std::ranges::any_of(pass->uses, [&](const auto& read) {
                       return read.resource == written.resource &&
                              read.state == rhi::ResourceState::ShaderRead;
                   });
        })) << reader;
    }

    world.TryGetComponent<scene::OceanComponent>(ocean)->causticsStrength = 0.0F;
    frame_graph::Graph plain;
    ASSERT_NO_FATAL_FAILURE(render(plain));
    EXPECT_NE(find(plain, "ocean_surface/"), plain.GetBuilder().GetDeclarations().end());
    EXPECT_EQ(find(plain, "shadow_depth_refracted/"), plain.GetBuilder().GetDeclarations().end());
}

TEST_F(ForwardProductTest, OceanReadsTheSameObserverSkyViewAsTheSkyDraw) {
    using namespace duct;
    auto created = scene.CreateEntity();
    ASSERT_TRUE(created.IsOk());
    ASSERT_TRUE(
        world
            .AddComponent<scene::EnvironmentComponent>(
                created.Unwrap(), scene::EnvironmentComponent{.skyMode = scene::SkyMode::Physical})
            .IsOk());
    created = scene.CreateEntity();
    ASSERT_TRUE(created.IsOk());
    ASSERT_TRUE(
        world
            .AddComponent<scene::OceanComponent>(
                created.Unwrap(), scene::OceanComponent{.quality = scene::OceanQuality::Low})
            .IsOk());
    world.ForEachEntityWith<camera::CameraComponent>([&](auto entity, auto&) {
        auto pose = *world.TryGetComponent<scene::Transform>(entity);
        pose.position.y = 17.0F;
        EXPECT_TRUE(scene.SetTransform(entity, pose).IsOk());
    });
    ASSERT_NO_FATAL_FAILURE(Prepare());
    frame_graph::Graph graph;
    const auto submitted = RunPreparedMockFrame(*pipeline, device, snapshot, frameContext, &graph);
    ASSERT_TRUE(submitted.IsOk()) << FormatError(submitted.GetError());
    ASSERT_TRUE(pipeline->EndFrame({.serial = kForwardTestSerial, .submitted = true}).IsOk());

    const auto& builder = graph.GetBuilder();
    const auto& declarations = builder.GetResourceDeclarations();
    const auto lut = std::ranges::find(declarations, "ViewportSkyView",
                                       &frame_graph::Builder::ResourceDeclaration::name);
    ASSERT_NE(lut, declarations.end()) << "Elevated observer should not use the reference LUT";
    const auto& passes = builder.GetDeclarations();
    for (const auto prefix : {"scene_color/", "ocean_surface/"}) {
        const auto pass = std::ranges::find_if(
            passes, [&](const auto& declaration) { return declaration.name.starts_with(prefix); });
        ASSERT_NE(pass, passes.end()) << prefix;
        EXPECT_TRUE(std::ranges::any_of(pass->uses,
                                        [&](const auto& use) {
                                            return use.resource == lut->handle &&
                                                   use.state == rhi::ResourceState::ShaderRead;
                                        }))
            << prefix << " must sample the observer's Physical Sky View";
    }
}

TEST_F(ForwardProductTest, OceanEnvironmentAndSunEyesOnlyMaskTheSelectedView) {
    using namespace duct;
    const auto ocean = scene.CreateEntity().Unwrap();
    const auto inactiveOcean = scene.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::OceanComponent>(ocean).IsOk());
    ASSERT_TRUE(world
                    .AddComponent<scene::OceanComponent>(inactiveOcean,
                                                         scene::OceanComponent{.isActive = false})
                    .IsOk());
    const auto env = scene.CreateEntity().Unwrap();
    const auto inactiveEnv = scene.CreateEntity().Unwrap();
    ASSERT_TRUE(world
                    .AddComponent<scene::EnvironmentComponent>(
                        env, scene::EnvironmentComponent{.skyMode = scene::SkyMode::Physical})
                    .IsOk());
    ASSERT_TRUE(world
                    .AddComponent<scene::EnvironmentComponent>(
                        inactiveEnv, scene::EnvironmentComponent{.isActive = false})
                    .IsOk());

    core::SceneEntityId sun{};
    world.ForEachEntityWith<const scene::DirectionalLight, const scene::SceneId>(
        [&](auto, const auto&, const auto& identity) { sun = identity.value; });
    ASSERT_FALSE(sun.IsNull());
    const std::array hidden{*scene.GetSceneId(ocean), *scene.GetSceneId(env), sun};
    scene_renderer::RenderSceneCaptureRequest open{.serial = kForwardTestSerial,
                                                   .worldId = source->MainWorldId(),
                                                   .outputId = {"open"},
                                                   .frameKind =
                                                       render::FrameKind::SceneWithUiComposite,
                                                   .extent = {1280, 720}};
    auto masked = open;
    masked.outputId = {"masked"};
    masked.hiddenSceneEntityIds = hidden;
    // Even a view with a preview fallback must not resolve it after an authored eye is closed.
    masked.environmentFallback = scene_renderer::RenderSceneEnvironmentFallback{};
    ASSERT_TRUE(source->Capture({masked, open}).IsOk());
    const auto& visible = source->ReadFrame(kForwardTestSerial, open.outputId).Unwrap().get().scene;
    const auto& invisible =
        source->ReadFrame(kForwardTestSerial, masked.outputId).Unwrap().get().scene;
    EXPECT_TRUE(visible.ocean.hasOcean);
    EXPECT_TRUE(visible.environment.drawSkybox);
    EXPECT_TRUE(visible.lighting.hasDirectionalLight);
    EXPECT_FALSE(invisible.lighting.hasDirectionalLight);
    EXPECT_FALSE(invisible.lighting.castsShadow);
    const auto authorsSun =
        scene_renderer::ResolvePhysicalSun(visible.environment.scene.physicalSky, visible.lighting);
    const auto maskedSun = scene_renderer::ResolvePhysicalSun(visible.environment.scene.physicalSky,
                                                              invisible.lighting);
    EXPECT_EQ(maskedSun.direction, authorsSun.direction);
    EXPECT_EQ(maskedSun.irradiance, authorsSun.irradiance);
    EXPECT_EQ(maskedSun.diameter, 0.0F);
    EXPECT_FALSE(invisible.ocean.hasOcean);
    EXPECT_EQ(invisible.environment.resolvedStatus,
              scene_renderer::RenderEnvironmentStatus::NoEnvironment);
    EXPECT_FALSE(invisible.environment.usedFallback);
    EXPECT_TRUE(world.TryGetComponent<scene::OceanComponent>(ocean)->isActive);
    EXPECT_TRUE(world.TryGetComponent<scene::EnvironmentComponent>(env)->isActive);
    EXPECT_FALSE(world.TryGetComponent<scene::OceanComponent>(inactiveOcean)->isActive);
    EXPECT_FALSE(world.TryGetComponent<scene::EnvironmentComponent>(inactiveEnv)->isActive);
}

TEST_F(ForwardProductTest, OceanUsesBaseFrameInMixedViewportsAndReceivesClearColor) {
    using namespace duct;
    using namespace duct::render_pipeline_forward;
    pipeline->Shutdown();
    device.SetWireframeFillForTest(true);
    device.SetMaxSamplerAnisotropyForTest(8.0F);
    auto created = PipelineInstance::Create(
        {.device = MakeForwardDeviceServices(device, *gpu, assets, resources),
         .shaderLibrary = *library,
         .options = {.output = ViewportOutput::ViewportTexture,
                     .environmentPolicy = EnvironmentPolicy::AllowNoEnvironment},
         .sceneSource = source.get()});
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    pipeline = std::move(created).Unwrap();
    const auto ocean = scene.CreateEntity().Unwrap();
    ASSERT_TRUE(world
                    .AddComponent<scene::OceanComponent>(
                        ocean, scene::OceanComponent{.quality = scene::OceanQuality::Ultra})
                    .IsOk());
    const auto light = scene.CreateEntity().Unwrap();
    ASSERT_TRUE(
        world.AddComponent<scene::PointLight>(light, scene::PointLight{.intensity = 2}).IsOk());
    constexpr rhi::ClearColor clear{0.18F, 0.07F, 0.31F, 1.0F};
    std::vector<scene_renderer::RenderSceneCaptureRequest> requests;
    std::vector<PipelineViewSettings> views;
    for (const auto* name : {"lit.front", "wire", "lit.back", "ao"}) {
        requests.push_back({.serial = kForwardTestSerial,
                            .worldId = source->MainWorldId(),
                            .outputId = {name},
                            .extent = std::string_view{name} == "lit.back"
                                          ? render::Extent2D{513, 257}
                                          : render::Extent2D{321, 241}});
        views.push_back({.outputId = {name}, .clearColor = clear});
    }
    views[1].shading = ViewWireframeShading{};
    views[3].indirectLightingView = render::IndirectLightingView::AOOnly;
    ASSERT_TRUE(source->Capture(requests).IsOk());
    ASSERT_TRUE(pipeline->BeginFrame({.snapshot = snapshot, .frameToken = token}).IsOk());
    ASSERT_TRUE(pipeline->SetFrameSettings({.serial = kForwardTestSerial, .views = views}).IsOk());
    const auto extracted = pipeline->Extract({.snapshot = snapshot, .frameContext = frameContext});
    ASSERT_TRUE(extracted.IsOk()) << FormatError(extracted.GetError());
    frame_graph::Graph graph;
    const auto submitted = RunPreparedMockFrame(*pipeline, device, snapshot, frameContext, &graph);
    ASSERT_TRUE(submitted.IsOk()) << FormatError(submitted.GetError());

    const auto& passes = graph.GetBuilder().GetDeclarations();
    EXPECT_EQ(std::ranges::count_if(
                  passes, [](const auto& pass) { return pass.name.starts_with("ocean_surface/"); }),
              2);
    for (const auto* name : {"ocean_macro_sun/", "ocean_macro_sky/"}) {
        EXPECT_EQ(std::ranges::count_if(
                      passes, [&](const auto& pass) { return pass.name.starts_with(name); }),
                  1)
            << name;
    }
    EXPECT_TRUE(std::ranges::any_of(
        passes, [](const auto& pass) { return pass.name.starts_with("local_light_clusters/"); }));
    const auto& commands = device.RecordedCommands();
    unsigned checkedFrames = 0;
    unsigned checkedColors = 0;
    std::vector<unsigned> reflectionWidths;
    for (std::size_t i = 0; i < commands.recordedBindGroups.size(); ++i) {
        const auto& layout = device.RecordedPipeline(commands.recordedBindGroupLayouts[i]);
        if (layout.name != "ocean_surface")
            continue;
        const auto group = commands.recordedBindGroups[i];
        const auto slot = commands.recordedBindGroupSlots[i];
        if (slot == 0) {
            EXPECT_EQ(device.RecordedGroupLayout(group), layout.groupLayouts.at(0));
            ++checkedFrames;
        }
        if (slot == 1) {
            const auto& writes = device.GetBindGroupWrites(group);
            const auto reflection =
                std::find_if(writes.rbegin(), writes.rend(),
                             [](const auto& write) { return write.binding == 15; });
            ASSERT_NE(reflection, writes.rend());
            reflectionWidths.push_back(device.GetTextureDesc(reflection->image.texture).width);
            const auto mean = std::ranges::find(writes, 8U, &rhi::BindGroupWrite::binding);
            const auto moments = std::ranges::find(writes, 9U, &rhi::BindGroupWrite::binding);
            ASSERT_NE(mean, writes.end());
            ASSERT_NE(moments, writes.end());
            EXPECT_EQ(mean->image.sampler, moments->image.sampler);
            const auto& capillarySampler = device.GetSamplerDesc(mean->image.sampler);
            EXPECT_FLOAT_EQ(capillarySampler.maxAnisotropy, 1.0F);
            EXPECT_EQ(capillarySampler.mipFilter, rhi::FilterMode::Linear);
            const auto displacement = std::ranges::find(writes, 1U, &rhi::BindGroupWrite::binding);
            ASSERT_NE(displacement, writes.end());
            EXPECT_FLOAT_EQ(device.GetSamplerDesc(displacement->image.sampler).maxAnisotropy, 8.0F);
            EXPECT_EQ(device.GetTextureDesc(displacement->image.texture).width, 1024U);
            const auto foam = std::ranges::find(writes, 3U, &rhi::BindGroupWrite::binding);
            ASSERT_NE(foam, writes.end());
            const auto foamDesc = device.GetTextureDesc(foam->image.texture);
            EXPECT_EQ(foamDesc.width, 512U);
            EXPECT_EQ(foamDesc.height, 512U);
            for (const auto& [slotIndex, size] : {std::pair{10U, 256U}, std::pair{11U, 128U}}) {
                const auto field =
                    std::ranges::find(writes, slotIndex, &rhi::BindGroupWrite::binding);
                ASSERT_NE(field, writes.end());
                const auto desc = device.GetTextureDesc(field->image.texture);
                EXPECT_EQ(desc.width, size) << slotIndex;
                EXPECT_EQ(desc.height, size) << slotIndex;
                EXPECT_EQ(desc.format, rhi::Format::R16_SFloat) << slotIndex;
            }
            const auto ubo = std::ranges::find(writes, 5U, &rhi::BindGroupWrite::binding);
            ASSERT_NE(ubo, writes.end());
            const auto& storage = device.GetMockBuffer(ubo->buffer.buffer).storage;
            constexpr std::size_t backgroundOffset = 240;
            std::array<float, 4> background{};
            ASSERT_GE(storage.size(), backgroundOffset + sizeof(background));
            std::memcpy(background.data(), storage.data() + backgroundOffset, sizeof(background));
            EXPECT_EQ(background, (std::array{clear.r, clear.g, clear.b, 0.0F}));
            ++checkedColors;
        }
    }
    EXPECT_GE(checkedFrames, 2U);
    EXPECT_GE(checkedColors, 2U);
    std::ranges::sort(reflectionWidths);
    const auto distinct = std::ranges::unique(reflectionWidths);
    reflectionWidths.erase(distinct.begin(), distinct.end());
    EXPECT_EQ(reflectionWidths, (std::vector<unsigned>{321, 513}));
    ASSERT_TRUE(pipeline->EndFrame({.serial = kForwardTestSerial, .submitted = true}).IsOk());
}

TEST_F(ForwardProductTest, LocalShadowLightsRequestOffscreenOpaqueAndMaskCasters) {
    using namespace duct;
    world.ForEachEntityWith<scene::MeshRenderer>(
        [](auto, auto& renderer) { renderer.visible = false; });
    const auto sun = [&] {
        ecs::EntityHandle entity;
        world.ForEachEntityWith<scene::DirectionalLight>([&](auto id, auto&) { entity = id; });
        return entity;
    }();
    ASSERT_TRUE(world.RemoveComponent<scene::DirectionalLight>(sun).IsOk());
    std::array<ecs::EntityHandle, 3> geometry;
    const auto type = resource::Traits<resource::MaterialResource>::GetTypeHash();
    for (std::size_t i = 0; i < geometry.size(); ++i) {
        const core::AssetId material{0x9201, i + 1};
        const auto path = "/lease/caster-" + std::to_string(i) + ".material";
        const auto mode =
            std::array{resource::MaterialAlphaMode::Opaque, resource::MaterialAlphaMode::Mask,
                       resource::MaterialAlphaMode::Blend}[i];
        ASSERT_TRUE(assets.RegisterAsset(material, path, type).IsOk());
        ASSERT_TRUE(resources
                        .RegisterLoaded(
                            path, resource::MaterialResource{{1, 1, 1, 1}, 0, 1, 1, {}, {}, mode})
                        .IsOk());
        geometry[i] = scene.CreateEntity().Unwrap();
        ASSERT_TRUE(scene.SetTransform(geometry[i], {.position = {0, 0, 10}}).IsOk());
        auto& mesh = world.AddComponent<scene::MeshRenderer>(geometry[i]).Unwrap().get();
        mesh.meshRef.assetId = scene_renderer::kPreviewMeshAssetId;
        mesh.materials = {{material}};
    }
    auto cameraView = scene::CameraView{};
    cameraView.hasActiveCamera = true;
    const scene_renderer::RenderSceneCaptureRequest request{
        .serial = kForwardTestSerial,
        .worldId = source->MainWorldId(),
        .outputId = {"shadow.casters"},
        .extent = {64, 64},
        .camera = scene_renderer::ExternalCameraRequest{cameraView}};
    const auto check = [&](bool wantCasters) {
        const auto captured = source->Capture({request});
        ASSERT_TRUE(captured.IsOk()) << FormatError(captured.GetError());
        const auto frame = source->ReadFrame(request.serial, request.outputId);
        ASSERT_TRUE(frame.IsOk());
        const auto& scene = frame.Unwrap().get();
        EXPECT_FALSE(scene.scene.lighting.castsShadow);
        EXPECT_EQ(scene.scene.lighting.hasLocalShadowLights, wantCasters);
        const auto items = scene.visibility.items.GetShadowCasterItems();
        ASSERT_EQ(items.size(), wantCasters ? 2U : 0U);
        if (wantCasters) {
            for (const auto entity : {geometry[0], geometry[1]})
                EXPECT_NE(std::ranges::find(items, entity,
                                            &scene_renderer::RenderItem::sourceRuntimeEntity),
                          items.end());
            for (const auto& item : items)
                EXPECT_EQ(item.visibility, scene_renderer::VisibilityClassification::Culled);
        }
    };
    const auto lamp = scene.CreateEntity().Unwrap();
    const auto exercise = [&]<typename Light>(Light light) {
        auto added = world.AddComponent<Light>(lamp, light);
        ASSERT_TRUE(added.IsOk());
        auto& component = added.Unwrap().get();
        check(true);
        component.castsShadow = false;
        check(false);
        component.castsShadow = true;
        component.enabled = false;
        check(false);
        ASSERT_TRUE(world.RemoveComponent<Light>(lamp).IsOk());
    };
    exercise(scene::PointLight{.intensity = 5, .castsShadow = true});
    ASSERT_TRUE(world.AddComponent<scene::DirectionalLight>(lamp).IsOk());
    exercise(scene::SpotLight{.intensity = 5, .castsShadow = true});
    exercise(scene::RectangleLight{.castsShadow = true});
}

TEST(ForwardShaderLayout, GeometryVariantsMatchPackagedShaderFamilies) {
    using duct::render_pipeline_forward::SelectForwardShaderVariants;
    constexpr auto base = SelectForwardShaderVariants(false, false, false, false);
    EXPECT_STREQ(base.vertex, "standard_pbr");
    EXPECT_STREQ(base.fragment, "standard_pbr");
    constexpr auto clustered = SelectForwardShaderVariants(true, true, false, true);
    EXPECT_STREQ(clustered.vertex, "shadowed");
    EXPECT_STREQ(clustered.fragment, "shadowed_local_reflections_clustered");
    for (const bool lights : {false, true}) {
        const auto lightmapped = SelectForwardShaderVariants(true, lights, true, true);
        EXPECT_STREQ(lightmapped.vertex, "shadowed_lightmapped") << lights;
        EXPECT_STREQ(lightmapped.fragment, "shadowed_local_reflections_lightmapped") << lights;
    }
}

TEST_F(ForwardProductTest, ClusteredIndirectViewChangeReusesTheSameGeometryPipeline) {
    using namespace duct;
    auto lamp = scene.CreateEntity();
    ASSERT_TRUE(lamp.IsOk());
    ASSERT_TRUE(
        world.AddComponent<scene::PointLight>(lamp.Unwrap(), scene::PointLight{.intensity = 2})
            .IsOk());

    ASSERT_NO_FATAL_FAILURE(Prepare());
    ASSERT_NO_FATAL_FAILURE(End());
    const auto created = device.GetPipelineCount();

    // Both views keep clustered direct lighting and select the same fragment package.
    ASSERT_NO_FATAL_FAILURE(Prepare(render::IndirectLightingView::IndirectOff));
    EXPECT_EQ(device.GetPipelineCount(), created);
    ASSERT_NO_FATAL_FAILURE(End());
}

TEST_F(ForwardProductTest, UnavailablePrimaryOnlyBlocksDirectPresentationNotViewportTextures) {
    using namespace duct;
    for (const auto output : {render_pipeline_forward::ViewportOutput::Swapchain,
                              render_pipeline_forward::ViewportOutput::ViewportTexture}) {
        SCOPED_TRACE(static_cast<int>(output));
        pipeline->Shutdown();
        auto created = render_pipeline_forward::PipelineInstance::Create({
            .device = MakeForwardDeviceServices(device, *gpu, assets, resources),
            .shaderLibrary = *library,
            .options = {.output = output,
                        .environmentPolicy =
                            render_pipeline_forward::EnvironmentPolicy::AllowNoEnvironment},
            .sceneSource = source.get(),
        });
        ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
        pipeline = std::move(created).Unwrap();
        ASSERT_NO_FATAL_FAILURE(Prepare());

        // A resize can make the primary unavailable after scene preparation while a floating
        // window still acquires an image. Its different extent is not the scene output extent.
        const auto follower =
            device.AddSupplementalPresentationTargetForTest(platform::WindowId{2, 1}, 320, 240);
        device.SetPrimaryPresentationTarget(0, 0, rhi::Format::B8G8R8A8_UNorm);
        const std::array requests{
            rhi::PresentationTargetRequest{.target = device.PrimaryPresentationTarget()},
            rhi::PresentationTargetRequest{.target = follower}};
        auto begun = device.BeginPresentationBatch(requests);
        ASSERT_TRUE(begun.IsOk()) << FormatError(begun.GetError());
        auto outcome = std::move(begun).Unwrap();
        auto* active = std::get_if<rhi::PresentationBatchActive>(&outcome);
        ASSERT_NE(active, nullptr);
        ASSERT_EQ(active->acquired.size(), 1U);
        EXPECT_EQ(active->acquired.front().target, follower);
        ASSERT_EQ(active->unavailable.size(), 1U);
        pipeline->SetFrameResourceContext(active->frame);
        frame_graph::Graph graph;
        const auto built = pipeline->BuildGraph({
            .snapshot = snapshot,
            .frameGraph = graph,
            .frameContext = frameContext,
            .acquiredPresentationTargets = active->acquired,
            .unavailablePresentationTargets = active->unavailable,
        });
        if (output == render_pipeline_forward::ViewportOutput::Swapchain) {
            EXPECT_TRUE(built.IsErr()) << "Direct presentation still requires its acquired image";
            if (built.IsErr())
                EXPECT_EQ(built.GetError().Code(), ErrorCode::InvalidState);
        } else {
            EXPECT_TRUE(built.IsOk()) << FormatError(built.GetError());
            if (built.IsOk()) {
                const auto display = pipeline->GetPublishedDisplayColor({"test.swapchain"});
                ASSERT_TRUE(display.has_value());
                EXPECT_EQ(display->texture.extent.width, 1280U);
                EXPECT_EQ(display->texture.extent.height, 720U);
                EXPECT_EQ(display->colorDomain, render::ColorDomain::DisplayAcesUnorm);
                EXPECT_TRUE(graph.Compile().IsOk());
            }
        }
        ASSERT_TRUE(device.AbortPresentationBatch(std::move(active->batch)).IsOk());
        ASSERT_NO_FATAL_FAILURE(End());

        // The same pipeline must also continue once the primary can present again.
        device.SetPrimaryPresentationTarget(1280, 720, rhi::Format::B8G8R8A8_UNorm);
        ASSERT_NO_FATAL_FAILURE(Prepare());
        auto recovered =
            tests::rendering::BeginPresentationFrame(device, device.PrimaryPresentationTarget());
        ASSERT_TRUE(recovered.IsOk()) << FormatError(recovered.GetError());
        auto frame = std::move(recovered).Unwrap();
        pipeline->SetFrameResourceContext(frame.frame);
        frame_graph::Graph recoveredGraph;
        const auto rebuilt = pipeline->BuildGraph({.snapshot = snapshot,
                                                   .frameGraph = recoveredGraph,
                                                   .frameContext = frameContext,
                                                   .acquiredPresentationTargets = frame.acquired});
        EXPECT_TRUE(rebuilt.IsOk()) << FormatError(rebuilt.GetError());
        if (rebuilt.IsOk())
            EXPECT_TRUE(recoveredGraph.Compile().IsOk());
        ASSERT_TRUE(device.AbortPresentationBatch(std::move(frame.batch)).IsOk());
        ASSERT_NO_FATAL_FAILURE(End());
    }
}

TEST_F(ForwardProductTest, ActualPreviewUploadFailuresRollbackWithoutDiscardingResidentSnapshot) {
    using namespace duct;
    auto limits = device.GetFeatureProfile().limits;
    // The shadowed local-reflection profile now has the shared atlas sampler in Set 3.
    limits.maxFragmentSamplers = limits.maxFragmentSampledImages = 27;
    device.SetDeviceLimits(limits);
    ASSERT_NO_FATAL_FAILURE(Prepare());
    ASSERT_NO_FATAL_FAILURE(End());
    const auto author = scene.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(author).IsOk());
    const auto authorId = *scene.GetSceneId(author);
    const auto makePreview = [&](const char* path) {
        resource::ReflectionProbeResourceDesc desc{.probeId = authorId, .size = 1, .mipLevels = 1};
        desc.pixels.resize(6 * 8);
        auto handle = resources.RegisterLoaded(path, resource::ReflectionProbeResource{desc});
        EXPECT_TRUE(handle.IsOk());
        auto preview = std::make_shared<std::vector<scene_renderer::RenderReflectionProbe>>();
        if (handle.IsOk())
            preview->push_back({.sceneEntity = desc.probeId,
                                .worldBounds = {{-1, -1, -1}, {1, 1, 1}},
                                .status = scene_renderer::ReflectionProbeStatus::Ready,
                                .resource = handle.Unwrap()});
        return preview;
    };
    const auto retained = makePreview("/upload/complete");
    ASSERT_TRUE(CaptureForwardTestFrame(*source, retained).IsOk());
    const auto initial =
        ExtractPublishedFrame(*pipeline, {}, render::IndirectLightingView::Normal, {}, &device);
    ASSERT_TRUE(initial.IsOk()) << FormatError(initial.GetError());
    gpu->CollectRetired();
    const auto baseline = gpu->CaptureLedgerSnapshot().committedRhiResourceMirrorCount;
    for (int failure = 0; failure < 3; ++failure) {
        SCOPED_TRACE(failure);
        const auto replacement = makePreview(("/upload/stage" + std::to_string(failure)).c_str());
        ASSERT_TRUE(CaptureForwardTestFrame(*source, replacement).IsOk());
        device.SetFailNextCreateTexture(failure == 0);
        failNextStagingReservation = failure == 1;
        device.SetFailNextWriteBuffer(failure == 2);
        const auto failed = ExtractPublishedFrame(*pipeline);
        ASSERT_TRUE(failed.IsErr());
        EXPECT_TRUE(pipeline->GetFrameDiagnostics().lightingPreviewUploadFailed);
        EXPECT_FALSE(device.IsDeviceLost());
        ASSERT_TRUE(pipeline->BeginFrame({.snapshot = snapshot, .frameToken = token}).IsOk());
        EXPECT_FALSE(pipeline->GetFrameDiagnostics().lightingPreviewUploadFailed);
        ASSERT_NO_FATAL_FAILURE(End());
        device.SetFailNextCreateTexture(false);
        device.SetFailNextWriteBuffer(false);
        gpu->CollectRetired();
        EXPECT_EQ(gpu->CaptureLedgerSnapshot().committedRhiResourceMirrorCount, baseline);
        ASSERT_TRUE(CaptureForwardTestFrame(*source, retained).IsOk());
        ASSERT_TRUE(ExtractPublishedFrame(*pipeline).IsOk());
        EXPECT_FALSE(pipeline->GetFrameDiagnostics().lightingPreviewUploadFailed);
    }
}

TEST_F(ForwardProductTest, IrradianceAtlasUploadFailuresRollbackTheWholeSnapshot) {
    using namespace duct;
    ASSERT_NO_FATAL_FAILURE(Prepare());
    ASSERT_NO_FATAL_FAILURE(End());
    const auto author = scene.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(author).IsOk());
    const auto authorId = *scene.GetSceneId(author);
    const auto makeVolume = [&](int identity) {
        auto data = tests::MakeUniformIrradianceVolume(
            authorId, resource::MakeIrradianceGrid({{-1, -1, -1}, {1, 1, 1}}, 2).Unwrap());
        const auto handle =
            resources.RegisterLoaded("/gi-upload/" + std::to_string(identity),
                                     resource::IrradianceVolumeResource{std::move(data)});
        EXPECT_TRUE(handle.IsOk());
        return std::make_shared<const scene_renderer::RenderIrradianceVolume>(
            scene_renderer::RenderIrradianceVolume{handle.Unwrap()});
    };
    const auto retained = makeVolume(1);
    const auto extract = [&](const auto& volume) {
        return ExtractPublishedFrame(*pipeline, {}, render::IndirectLightingView::Normal, volume);
    };
    ASSERT_TRUE(CaptureForwardTestFrame(*source, {}, retained).IsOk());
    ASSERT_TRUE(ExtractPublishedFrame(*pipeline, {}, render::IndirectLightingView::Normal, retained,
                                      &device)
                    .IsOk());
    gpu->CollectRetired();
    const auto baseline = gpu->CaptureLedgerSnapshot().committedRhiResourceMirrorCount;
    for (int failure = 0; failure < 3; ++failure) {
        SCOPED_TRACE(failure);
        const auto replacement = makeVolume(failure + 2);
        ASSERT_TRUE(CaptureForwardTestFrame(*source, {}, replacement).IsOk());
        device.SetFailNextCreateTexture(failure == 0);
        failNextStagingReservation = failure == 1;
        device.SetFailNextWriteBuffer(failure == 2);
        const auto failed = extract(replacement);
        ASSERT_TRUE(failed.IsErr());
        EXPECT_TRUE(pipeline->GetFrameDiagnostics().lightingPreviewUploadFailed);
        EXPECT_FALSE(device.IsDeviceLost());
        ASSERT_TRUE(pipeline->BeginFrame({.snapshot = snapshot, .frameToken = token}).IsOk());
        ASSERT_NO_FATAL_FAILURE(End());
        device.SetFailNextCreateTexture(false);
        device.SetFailNextWriteBuffer(false);
        gpu->CollectRetired();
        EXPECT_EQ(gpu->CaptureLedgerSnapshot().committedRhiResourceMirrorCount, baseline);
        ASSERT_TRUE(CaptureForwardTestFrame(*source, {}, retained).IsOk());
        ASSERT_TRUE(extract(retained).IsOk());
    }
}

TEST_F(ForwardProductTest, PhysicalizationReportsKnownZeroGrowthBudgetBeforeAllocating) {
    using namespace duct;
    ASSERT_NO_FATAL_FAILURE(Prepare());
    rhi::GpuMemoryBudgetSnapshot sample;
    sample.heaps.push_back({.domain = rhi::GpuMemoryDomain::DeviceLocal,
                            .usageBytes = 1024,
                            .budgetBytes = 1024,
                            .budgetSupported = true});
    device.SetMemoryBudgetSnapshot(std::move(sample));
    gpu->RefreshMemoryBudgetIfDue(std::chrono::steady_clock::now() + std::chrono::seconds(2));

    auto completed =
        device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics, "budget_test");
    ASSERT_TRUE(completed.IsOk());
    auto presentation =
        tests::rendering::BeginPresentationFrame(device, device.PrimaryPresentationTarget());
    ASSERT_TRUE(presentation.IsOk());
    auto active = std::move(presentation).Unwrap();
    pipeline->SetFrameResourceContext(active.frame);
    frame_graph::Graph graph;
    ASSERT_TRUE(pipeline
                    ->BuildGraph({.snapshot = snapshot,
                                  .frameGraph = graph,
                                  .frameContext = frameContext,
                                  .acquiredPresentationTargets = active.acquired})
                    .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    const auto allocations = device.GetAllocateBackingBlockCount();
    auto physicalized = pipeline->PhysicalizeFrameGraph(graph, active.frame, completed.Unwrap());
    ASSERT_TRUE(device.AbortPresentationBatch(std::move(active.batch)).IsOk());
    ASSERT_TRUE(physicalized.IsErr());
    EXPECT_EQ(physicalized.GetError().Code(), ErrorCode::OutOfGPUMemory);
    EXPECT_EQ(device.GetAllocateBackingBlockCount(), allocations);
    const auto stats = pipeline->GetFrameDiagnostics().transientMemory;
    ASSERT_TRUE(stats.has_value());
    EXPECT_EQ(stats->sampleRevision, gpu->GetLocalVramBudget().revision);
    EXPECT_EQ(stats->growthBudgetBytes, 0U);
    EXPECT_GT(stats->requiredBackingBytes, 0U);
    EXPECT_EQ(stats->newBackingBytes, 0U);
    ASSERT_NO_FATAL_FAILURE(End());
}

TEST_F(ForwardProductTest, CompletedViewBindingsRetireBeforePreparingReplacementViews) {
    using namespace duct;
    ASSERT_NO_FATAL_FAILURE(Prepare());
    auto completed =
        device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics, "view_replacement");
    ASSERT_TRUE(completed.IsOk());
    auto presentation =
        tests::rendering::BeginPresentationFrame(device, device.PrimaryPresentationTarget());
    ASSERT_TRUE(presentation.IsOk());
    auto active = std::move(presentation).Unwrap();
    const auto frame = active.frame;
    pipeline->SetFrameResourceContext(frame);
    frame_graph::Graph graph;
    ASSERT_TRUE(pipeline
                    ->BuildGraph({.snapshot = snapshot,
                                  .frameGraph = graph,
                                  .frameContext = frameContext,
                                  .acquiredPresentationTargets = active.acquired})
                    .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    auto physicalized = pipeline->PhysicalizeFrameGraph(graph, frame, completed.Unwrap());
    ASSERT_TRUE(physicalized.IsOk()) << FormatError(physicalized.GetError());
    const auto binding = device.GetLastAllocatedBindGroup();
    ASSERT_TRUE(binding.IsValid());
    auto commands = device.BeginCommandList();
    ASSERT_TRUE(commands.IsOk());
    ASSERT_TRUE(commands.Unwrap()->Begin().IsOk());
    ASSERT_TRUE(graph.Execute(device, *commands.Unwrap(), physicalized.Unwrap()).IsOk());
    ASSERT_TRUE(commands.Unwrap()->End().IsOk());
    auto submitted = device.SubmitAndPresent(std::move(active.batch), *commands.Unwrap());
    ASSERT_TRUE(submitted.IsOk()) << FormatError(submitted.GetError());
    const auto* tracked = std::get_if<rhi::SubmittedPresentationBatch>(&submitted.Unwrap());
    ASSERT_NE(tracked, nullptr);
    ASSERT_TRUE(pipeline
                    ->SubmitPhysicalizedFrame(frame, device.GraphicsRetirementToken(
                                                         tracked->Progress(), frame.frameSerial))
                    .IsOk());
    device.MarkCompletedGpuProgressForTest(tracked->Progress());
    ASSERT_NO_FATAL_FAILURE(End());
    EXPECT_FALSE(device.GetBindGroupFreed(binding.index));
    const auto waits = device.GetWaitIdleCount();

    ASSERT_TRUE(source
                    ->Capture({scene_renderer::RenderSceneCaptureRequest{
                        .serial = kForwardTestSerial,
                        .worldId = source->MainWorldId(),
                        .outputId = {"test.replacement"},
                        .frameKind = render::FrameKind::Scene,
                        .extent = {.width = 1280, .height = 720},
                        .camera = scene_renderer::EcsCameraRequest{},
                    }})
                    .IsOk());
    ASSERT_TRUE(pipeline->BeginFrame({.snapshot = snapshot, .frameToken = token}).IsOk());
    ASSERT_TRUE(pipeline
                    ->SetFrameSettings({.serial = kForwardTestSerial,
                                        .views = {{.outputId = {"test.replacement"}}}})
                    .IsOk());
    const auto extracted = pipeline->Extract({.snapshot = snapshot, .frameContext = frameContext});
    ASSERT_TRUE(extracted.IsOk()) << FormatError(extracted.GetError());
    EXPECT_TRUE(device.GetBindGroupFreed(binding.index))
        << "completed capture views must release bindings before the next batch allocates";
    EXPECT_EQ(device.GetWaitIdleCount(), waits);
    ASSERT_NO_FATAL_FAILURE(End());
}

TEST_F(ForwardProductTest, FourCascadeCullingPrecedesUploadAndAllowsUnusedResourcesToAge) {
    ASSERT_NO_FATAL_FAILURE(Prepare());
    ASSERT_NO_FATAL_FAILURE(Submit());
    const auto baseline = pipeline->GetFrameDiagnostics().residency.current;
    const duct::core::AssetId meshId{0x6101, 0}, materialId{0x6102, 0}, textureId{0x6103, 0};
    std::vector<duct::resource::StaticMeshVertex> vertices{
        {{0, 0, 0}, {0, 0, 1}, {0, 0}, {1, 0, 0, 1}},
        {{1, 0, 0}, {0, 0, 1}, {1, 0}, {1, 0, 0, 1}},
        {{0, 1, 0}, {0, 0, 1}, {0, 1}, {1, 0, 0, 1}}};
    ASSERT_TRUE(
        resources
            .RegisterLoaded<duct::resource::MeshResource>(
                "/shadow/mesh", duct::resource::MeshResource(
                                    std::move(vertices), std::vector<std::uint32_t>{0, 1, 2},
                                    std::vector<duct::resource::MeshResource::SubMesh>{{0, 3, 0}}))
            .IsOk());
    ASSERT_TRUE(
        assets
            .RegisterAsset(meshId, "/shadow/mesh",
                           duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash())
            .IsOk());
    ASSERT_TRUE(resources
                    .RegisterLoaded<duct::resource::TextureResource>(
                        "/shadow/texture", duct::resource::TextureResource(
                                               1, 1, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                                               std::vector<std::byte>(4, std::byte{255})))
                    .IsOk());
    ASSERT_TRUE(
        assets
            .RegisterAsset(textureId, "/shadow/texture",
                           duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash())
            .IsOk());
    duct::resource::MaterialTextureSlots slots;
    slots.baseColorMap.texture.assetId = textureId;
    ASSERT_TRUE(resources
                    .RegisterLoaded<duct::resource::MaterialResource>(
                        "/shadow/material",
                        duct::resource::MaterialResource({1, 1, 1, 1}, 0, 0.5F, 1, {}, slots))
                    .IsOk());
    ASSERT_TRUE(
        assets
            .RegisterAsset(materialId, "/shadow/material",
                           duct::resource::Traits<duct::resource::MaterialResource>::GetTypeHash())
            .IsOk());
    const auto entity = scene.CreateEntity().Unwrap();
    auto& renderer = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
    renderer.meshRef.assetId = meshId;
    renderer.materials.resize(1);
    renderer.materials[0].assetId = materialId;
    duct::scene::Transform pose;
    pose.position = {10000, 0, 0};
    ASSERT_TRUE(scene.SetTransform(entity, pose).IsOk());
    ASSERT_NO_FATAL_FAILURE(Prepare());
    const auto cold = pipeline->GetFrameDiagnostics().residency.current;
    EXPECT_EQ(cold.meshCount, baseline.meshCount);
    EXPECT_EQ(cold.materialCount, baseline.materialCount);
    EXPECT_EQ(cold.textureCount, baseline.textureCount);
    ASSERT_NO_FATAL_FAILURE(End());
    pose.position = {0.5F, 0, 0};
    ASSERT_TRUE(scene.SetTransform(entity, pose).IsOk());
    ASSERT_NO_FATAL_FAILURE(Prepare());
    ASSERT_NO_FATAL_FAILURE(Submit());
    const auto populated = pipeline->GetFrameDiagnostics().residency.current;
    EXPECT_EQ(populated.meshCount, baseline.meshCount + 1);
    EXPECT_EQ(populated.materialCount, baseline.materialCount + 1);
    EXPECT_EQ(populated.textureCount, baseline.textureCount + 1);
    pose.position = {10000, 0, 0};
    ASSERT_TRUE(scene.SetTransform(entity, pose).IsOk());
    duct::rhi::GpuMemoryBudgetSnapshot budget;
    budget.heaps.push_back({.domain = duct::rhi::GpuMemoryDomain::DeviceLocal,
                            .budgetClass = duct::rhi::GpuMemoryBudgetClass::Default,
                            .usageBytes = 850,
                            .budgetBytes = 1000,
                            .budgetSupported = true});
    device.SetMemoryBudgetSnapshot(budget);
    gpu->RefreshMemoryBudgetIfDue(std::chrono::steady_clock::now() + std::chrono::seconds(1));
    EXPECT_EQ(gpu->CaptureMemoryBudgetSnapshot().pressureLevel,
              duct::rhi::GpuMemoryPressureLevel::Warning);
    for (std::uint64_t frame = 0; frame < duct::render_residency::kMinimumEvictionAgeFrames + 10;
         ++frame) {
        ASSERT_NO_FATAL_FAILURE(Prepare());
        ASSERT_NO_FATAL_FAILURE(End());
    }
    const auto aged = pipeline->GetFrameDiagnostics().residency;
    EXPECT_EQ(aged.current.meshCount, baseline.meshCount);
    EXPECT_EQ(aged.current.materialCount, baseline.materialCount);
    EXPECT_EQ(aged.current.textureCount, baseline.textureCount);
    EXPECT_GE(aged.cumulative.evictionsPerformed, 3U);
}

TEST_F(ForwardProductTest, PassRecordingKeepsDrawingAndEndRenderingErrors) {
    const duct::core::AssetId blendId{0x6201, 0};
    ASSERT_TRUE(resources
                    .RegisterLoaded<duct::resource::MaterialResource>(
                        "/shadow/blend",
                        duct::resource::MaterialResource({1, 1, 1, 0.5F}, 0, 0.5F, 1, {}, {},
                                                         duct::resource::MaterialAlphaMode::Blend))
                    .IsOk());
    ASSERT_TRUE(
        assets
            .RegisterAsset(blendId, "/shadow/blend",
                           duct::resource::Traits<duct::resource::MaterialResource>::GetTypeHash())
            .IsOk());
    const auto entity = scene.CreateEntity().Unwrap();
    auto& mesh = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
    mesh.meshRef.assetId = duct::scene_renderer::kPreviewMeshAssetId;
    mesh.materials.resize(1);
    mesh.materials[0].assetId = blendId;
    ASSERT_NO_FATAL_FAILURE(Prepare());
    auto retirement =
        device.IssueCompletedRetirementToken(duct::rhi::GpuQueueClass::Graphics, "pass_error_test");
    ASSERT_TRUE(retirement.IsOk()) << retirement.GetError().Message();
    auto presentation =
        duct::tests::rendering::BeginPresentationFrame(device, device.PrimaryPresentationTarget());
    ASSERT_TRUE(presentation.IsOk());
    auto active = std::move(presentation).Unwrap();
    struct AbortBatch {
        duct::tests::rendering::MockDevice& device;
        duct::rhi::PresentationBatch& batch;
        ~AbortBatch() {
            if (batch.IsValid()) {
                EXPECT_TRUE(device.AbortPresentationBatch(std::move(batch)).IsOk());
            }
        }
    } abortBatch{device, active.batch};
    const auto frame = active.frame;
    pipeline->SetFrameResourceContext(frame);
    duct::frame_graph::Graph graph;
    ASSERT_TRUE(pipeline
                    ->BuildGraph({.snapshot = snapshot,
                                  .frameGraph = graph,
                                  .frameContext = frameContext,
                                  .acquiredPresentationTargets = active.acquired})
                    .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    auto physical = pipeline->PhysicalizeFrameGraph(graph, frame, retirement.Unwrap());
    ASSERT_TRUE(physical.IsOk()) << duct::FormatError(physical.GetError());
    // The shared fallback clear precedes four CSM passes, then scene color and transparency.
    for (const auto& [pass, name] :
         {std::pair{2U, "shadow_depth_0/"}, {6U, "scene_color/"}, {7U, "scene_transparent/"}}) {
        for (int failure = 0; failure < 4; ++failure) {
            duct::tests::rendering::MockCommandList commands;
            commands.failRenderingPass = pass;
            commands.failBeginRendering = failure == 0;
            commands.failSetViewport = failure == 1;
            commands.failDrawIndexed = failure == 2;
            commands.failEndRendering = failure != 0;
            auto result = graph.Execute(device, commands, physical.Unwrap());
            ASSERT_TRUE(result.IsErr());
            EXPECT_EQ(commands.beginRenderingCount, pass);
            EXPECT_EQ(commands.endRenderingCount, failure == 0 ? pass - 1 : pass);
            const auto text = duct::FormatError(result.GetError());
            EXPECT_NE(text.find(name), std::string::npos) << text;
            EXPECT_NE(text.find(failure == 0   ? "mock BeginRendering failed"
                                : failure == 1 ? "mock SetViewport failed"
                                : failure == 2 ? "mock DrawIndexed failed"
                                               : "mock EndRendering failed"),
                      std::string::npos)
                << text;
            if (failure == 1 || failure == 2) {
                EXPECT_NE(text.find("mock EndRendering failed"), std::string::npos) << text;
            }
        }
    }
    ASSERT_TRUE(device.AbortPresentationBatch(std::move(active.batch)).IsOk());
    ASSERT_TRUE(pipeline->AbortPhysicalizedFrame(frame, retirement.Unwrap()).IsOk());
    ASSERT_NO_FATAL_FAILURE(End());
}

TEST(ForwardRenderPipeline, UploadFailureDoesNotPublishPreparedGeometry) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();

    auto bootstrap =
        duct::tests::rendering::BootstrapPreviewSampleScene(world, sceneWorld, assets, resources);
    ASSERT_TRUE(bootstrap.IsOk()) << bootstrap.GetError().Message();
    auto sourceResult = MakeForwardSceneSource(world, sceneWorld, transforms, cameraSystem, jobs,
                                               vfs, assets, resources);
    ASSERT_TRUE(sourceResult.IsOk()) << std::string(sourceResult.GetError().Message());
    auto sceneSource = std::move(sourceResult).Unwrap();
    auto instance = CreateAllowNoEnvironmentPipeline(
        MakeForwardDeviceServices(device, gpuRuntime, assets, resources), library, *sceneSource);
    ASSERT_TRUE(instance.IsOk()) << instance.GetError().Message();

    auto capture = CaptureForwardTestFrame(*sceneSource);
    ASSERT_TRUE(capture.IsOk()) << capture.GetError().Message();
    auto firstTick = ExtractPublishedFrame(*instance.Unwrap(), {},
                                           duct::render::IndirectLightingView::Normal, {}, &device);
    ASSERT_TRUE(firstTick.IsOk()) << firstTick.GetError().Message();
    EXPECT_GT(instance.Unwrap()->GetFrameDiagnostics().preparedGeometryCount, 0U);

    const auto textureAssetId = duct::core::AssetId{0x1111111111111111ULL, 0x2222222222222222ULL};
    const auto materialAssetId = duct::core::AssetId{0x3333333333333333ULL, 0x4444444444444444ULL};
    std::vector<std::byte> pixels(4, std::byte{255});
    duct::resource::TextureResource texture(1, 1, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                                            std::move(pixels));
    ASSERT_TRUE(resources
                    .RegisterLoaded<duct::resource::TextureResource>("/textures/upload_fail_albedo",
                                                                     std::move(texture))
                    .IsOk());
    ASSERT_TRUE(
        assets
            .RegisterAsset(textureAssetId, "/textures/upload_fail_albedo",
                           duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash())
            .IsOk());
    duct::resource::MaterialTextureSlots slots;
    slots.baseColorMap.texture.assetId = textureAssetId;
    duct::resource::MaterialResource material(duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f,
                                              0.5f, 1.0f, duct::math::float3{0.0f, 0.0f, 0.0f},
                                              slots);
    ASSERT_TRUE(resources
                    .RegisterLoaded<duct::resource::MaterialResource>("/materials/upload_fail",
                                                                      std::move(material))
                    .IsOk());
    ASSERT_TRUE(
        assets
            .RegisterAsset(materialAssetId, "/materials/upload_fail",
                           duct::resource::Traits<duct::resource::MaterialResource>::GetTypeHash())
            .IsOk());

    auto entity = sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    auto& meshRenderer =
        world.AddComponent<duct::scene::MeshRenderer>(entity.Unwrap()).Unwrap().get();
    meshRenderer.visible = true;
    meshRenderer.meshRef.assetId = duct::scene_renderer::kPreviewMeshAssetId;
    meshRenderer.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    meshRenderer.materials.back().assetId = materialAssetId;

    device.SetFailNextCreateTexture(true);
    auto recapture = CaptureForwardTestFrame(*sceneSource);
    ASSERT_TRUE(recapture.IsOk()) << recapture.GetError().Message();
    auto failedTick = ExtractPublishedFrame(
        *instance.Unwrap(), {}, duct::render::IndirectLightingView::Normal, {}, &device);
    ASSERT_TRUE(failedTick.IsErr());
    EXPECT_EQ(instance.Unwrap()->GetFrameDiagnostics().preparedGeometryCount, 0U);
    EXPECT_GE(instance.Unwrap()->GetFrameDiagnostics().hardGpuErrorCount, 1U);

    instance.Unwrap()->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(ForwardRenderPipeline, AcceptsDoubleSidedAfterResidentMaterialsExist) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();

    auto bootstrap =
        duct::tests::rendering::BootstrapPreviewSampleScene(world, sceneWorld, assets, resources);
    ASSERT_TRUE(bootstrap.IsOk()) << bootstrap.GetError().Message();
    auto sourceResult = MakeForwardSceneSource(world, sceneWorld, transforms, cameraSystem, jobs,
                                               vfs, assets, resources);
    ASSERT_TRUE(sourceResult.IsOk()) << std::string(sourceResult.GetError().Message());
    auto sceneSource = std::move(sourceResult).Unwrap();
    auto instance = CreateAllowNoEnvironmentPipeline(
        MakeForwardDeviceServices(device, gpuRuntime, assets, resources), library, *sceneSource);
    ASSERT_TRUE(instance.IsOk()) << instance.GetError().Message();

    auto capture = CaptureForwardTestFrame(*sceneSource);
    ASSERT_TRUE(capture.IsOk()) << capture.GetError().Message();
    auto firstTick = ExtractPublishedFrame(*instance.Unwrap(), {},
                                           duct::render::IndirectLightingView::Normal, {}, &device);
    ASSERT_TRUE(firstTick.IsOk()) << firstTick.GetError().Message();
    EXPECT_GE(instance.Unwrap()->GetFrameDiagnostics().materialBindings.activeMaterialRows, 1U);

    const auto materialAssetId = duct::core::AssetId{0x5555555555555555ULL, 0x6666666666666666ULL};
    duct::resource::MaterialResource doubleSided(duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f,
                                                 0.5f, 1.0f, duct::math::float3{0.0f, 0.0f, 0.0f},
                                                 {}, duct::resource::MaterialAlphaMode::Opaque,
                                                 0.5f, true);
    ASSERT_TRUE(duct::resource::ValidateMaterial(doubleSided).IsOk());
    ASSERT_TRUE(duct::render_pipeline_forward::ValidateStandardPBRMaterial(doubleSided).IsOk());
    ASSERT_TRUE(resources
                    .RegisterLoaded<duct::resource::MaterialResource>("/materials/double_sided",
                                                                      std::move(doubleSided))
                    .IsOk());
    ASSERT_TRUE(
        assets
            .RegisterAsset(materialAssetId, "/materials/double_sided",
                           duct::resource::Traits<duct::resource::MaterialResource>::GetTypeHash())
            .IsOk());

    auto entity = sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    auto& meshRenderer =
        world.AddComponent<duct::scene::MeshRenderer>(entity.Unwrap()).Unwrap().get();
    meshRenderer.visible = true;
    meshRenderer.meshRef.assetId = duct::scene_renderer::kPreviewMeshAssetId;
    meshRenderer.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    meshRenderer.materials.back().assetId = materialAssetId;

    auto recapture = CaptureForwardTestFrame(*sceneSource);
    ASSERT_TRUE(recapture.IsOk()) << recapture.GetError().Message();
    auto secondTick = ExtractPublishedFrame(
        *instance.Unwrap(), {}, duct::render::IndirectLightingView::Normal, {}, &device);
    ASSERT_TRUE(secondTick.IsOk()) << secondTick.GetError().Message();
    EXPECT_GE(instance.Unwrap()->GetFrameDiagnostics().preparedGeometryCount, 2U);
    EXPECT_EQ(instance.Unwrap()->GetFrameDiagnostics().hardGpuErrorCount, 0U);

    instance.Unwrap()->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(ForwardRenderPipeline, MissingDiagnosticPackagesLeaveNormalAvailableAndFailWhenSelected) {
    auto temporary = duct::tests::TempDir::Create("indirect_shader_admission");
    ASSERT_TRUE(temporary.IsOk());
    std::error_code error;
    std::filesystem::copy(DUCT_SHADER_PACKAGE_ROOT, temporary.Unwrap().Path(),
                          std::filesystem::copy_options::recursive, error);
    ASSERT_FALSE(error) << error.message();
    const auto manifest = temporary.Unwrap().Subpath(duct::shader::kPackageManifestName);
    std::ifstream input(manifest);
    ASSERT_TRUE(input.is_open());
    std::string filtered, row;
    while (std::getline(input, row)) {
        if (row.find("|indirect_debug|") == std::string::npos &&
            row.find("|shadowed_indirect_debug|") == std::string::npos)
            filtered += row + '\n';
    }
    input.close();
    std::ofstream output(manifest, std::ios::trunc);
    output << filtered;
    output.close();
    ASSERT_TRUE(output.good());
    auto library = duct::shader::Library::LoadFromPackageRoot(temporary.Unwrap().Path());
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();

    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    ASSERT_TRUE(
        duct::tests::rendering::BootstrapPreviewSampleScene(world, sceneWorld, assets, resources)
            .IsOk());
    auto source = MakeForwardSceneSource(world, sceneWorld, transforms, cameraSystem, jobs, vfs,
                                         assets, resources);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto instance = CreateAllowNoEnvironmentPipeline(
        MakeForwardDeviceServices(device, gpuRuntime, assets, resources), library.Unwrap(),
        *source.Unwrap());
    ASSERT_TRUE(instance.IsOk()) << instance.GetError().Message();
    ASSERT_TRUE(CaptureForwardTestFrame(*source.Unwrap()).IsOk());
    for (auto mode :
         {duct::render::IndirectLightingView::Normal,
          duct::render::IndirectLightingView::IndirectOff,
          duct::render::IndirectLightingView::Normal, duct::render::IndirectLightingView::AOOnly}) {
        auto extracted = ExtractPublishedFrame(*instance.Unwrap(), {}, mode);
        if (mode == duct::render::IndirectLightingView::Normal) {
            ASSERT_TRUE(extracted.IsOk()) << extracted.GetError().Message();
            EXPECT_GT(instance.Unwrap()->GetFrameDiagnostics().preparedGeometryCount, 0U);
        } else {
            ASSERT_TRUE(extracted.IsErr());
            EXPECT_EQ(extracted.GetError().Code(), duct::ErrorCode::InvalidData);
            EXPECT_NE(std::string(extracted.GetError().Message())
                          .find("scene_renderer.forward/indirect_debug"),
                      std::string::npos);
            EXPECT_EQ(instance.Unwrap()->GetFrameDiagnostics().preparedGeometryCount, 0U);
        }
    }
    instance.Unwrap()->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(ForwardRenderPipeline, DomainOwnerCreateFailureAllowsSubsequentCreate) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();

    auto sourceResult = MakeForwardSceneSource(world, sceneWorld, transforms, cameraSystem, jobs,
                                               vfs, assets, resources);
    ASSERT_TRUE(sourceResult.IsOk()) << std::string(sourceResult.GetError().Message());
    auto sceneSource = std::move(sourceResult).Unwrap();
    const auto deviceServices = MakeForwardDeviceServices(device, gpuRuntime, assets, resources);

    const auto admitted = device.GetFeatureProfile().limits;
    auto tooSmall = admitted;
    --tooSmall.maxIndexedFragmentSampledTextures;
    device.SetDeviceLimits(tooSmall);
    const auto idleCalls = device.GetWaitIdleCount();
    const auto insufficient =
        CreateAllowNoEnvironmentPipeline(deviceServices, library, *sceneSource);
    ASSERT_TRUE(insufficient.IsErr());
    EXPECT_EQ(insufficient.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(insufficient.GetError().Message().find(
                  "backend=Vulkan, requirement=maxIndexedFragmentSampledTextures, required=4096, "
                  "available=4095"),
              std::string_view::npos);
    EXPECT_EQ(device.GetWaitIdleCount(), idleCalls);
    EXPECT_EQ(gpuRuntime.CaptureLedgerSnapshot().indexedSelectorUploads, 0U);
    device.SetDeviceLimits(admitted);

    device.SetFailNextCreateSampler(true);
    auto failed = CreateAllowNoEnvironmentPipeline(deviceServices, library, *sceneSource);
    ASSERT_TRUE(failed.IsErr());

    device.SetFailNextCreateSampler(false);
    auto created = CreateAllowNoEnvironmentPipeline(deviceServices, library, *sceneSource);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    created.Unwrap()->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(ForwardRenderPipeline, ObjectMaskRequestIsCopiedBeforeExtract) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();

    auto bootstrap =
        duct::tests::rendering::BootstrapPreviewSampleScene(world, sceneWorld, assets, resources);
    ASSERT_TRUE(bootstrap.IsOk()) << bootstrap.GetError().Message();
    auto sourceResult = MakeForwardSceneSource(world, sceneWorld, transforms, cameraSystem, jobs,
                                               vfs, assets, resources);
    ASSERT_TRUE(sourceResult.IsOk()) << std::string(sourceResult.GetError().Message());
    auto sceneSource = std::move(sourceResult).Unwrap();
    auto instance = CreateAllowNoEnvironmentPipeline(
        MakeForwardDeviceServices(device, gpuRuntime, assets, resources), library, *sceneSource);
    ASSERT_TRUE(instance.IsOk()) << instance.GetError().Message();

    auto capture = CaptureForwardTestFrame(*sceneSource);
    ASSERT_TRUE(capture.IsOk()) << capture.GetError().Message();
    duct::render::ObjectMaskRequest request;
    request.selectedSceneEntityIds = {duct::core::SceneEntityId{10, 20}};
    auto extract = ExtractPublishedFrame(*instance.Unwrap(), request);
    request.selectedSceneEntityIds.clear();
    ASSERT_TRUE(extract.IsOk()) << extract.GetError().Message();
    EXPECT_EQ(instance.Unwrap()->GetFrameDiagnostics().objectMask.requestedEntityCount, 1U);

    instance.Unwrap()->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(ForwardRenderPipeline, FailedExtractClearsObjectMaskRequest) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();

    auto bootstrap =
        duct::tests::rendering::BootstrapPreviewSampleScene(world, sceneWorld, assets, resources);
    ASSERT_TRUE(bootstrap.IsOk()) << bootstrap.GetError().Message();
    auto sourceResult = MakeForwardSceneSource(world, sceneWorld, transforms, cameraSystem, jobs,
                                               vfs, assets, resources);
    ASSERT_TRUE(sourceResult.IsOk()) << std::string(sourceResult.GetError().Message());
    auto sceneSource = std::move(sourceResult).Unwrap();
    auto instance = CreateAllowNoEnvironmentPipeline(
        MakeForwardDeviceServices(device, gpuRuntime, assets, resources), library, *sceneSource);
    ASSERT_TRUE(instance.IsOk()) << instance.GetError().Message();

    auto capture = CaptureForwardTestFrame(*sceneSource);
    ASSERT_TRUE(capture.IsOk()) << capture.GetError().Message();
    duct::render::ObjectMaskRequest request;
    request.selectedSceneEntityIds = {duct::core::SceneEntityId{10, 20}};
    auto firstExtract = ExtractPublishedFrame(*instance.Unwrap(), request);
    ASSERT_TRUE(firstExtract.IsOk()) << firstExtract.GetError().Message();
    EXPECT_EQ(instance.Unwrap()->GetFrameDiagnostics().objectMask.requestedEntityCount, 1U);

    sceneSource->InvalidateFrame();
    auto failedExtract = ExtractPublishedFrame(*instance.Unwrap(), request);
    ASSERT_TRUE(failedExtract.IsErr());
    EXPECT_EQ(instance.Unwrap()->GetFrameDiagnostics().objectMask.requestedEntityCount, 0U);

    auto recapture = CaptureForwardTestFrame(*sceneSource);
    ASSERT_TRUE(recapture.IsOk()) << recapture.GetError().Message();
    auto emptyExtract = ExtractPublishedFrame(*instance.Unwrap());
    ASSERT_TRUE(emptyExtract.IsOk()) << emptyExtract.GetError().Message();
    EXPECT_EQ(instance.Unwrap()->GetFrameDiagnostics().objectMask.requestedEntityCount, 0U);

    instance.Unwrap()->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

} // namespace

TEST(ForwardRenderPipeline, RejectsSubmitLeadBeyondSharedResourceLifetime) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();

    auto bootstrap =
        duct::tests::rendering::BootstrapPreviewSampleScene(world, sceneWorld, assets, resources);
    ASSERT_TRUE(bootstrap.IsOk()) << bootstrap.GetError().Message();
    auto sourceResult = MakeForwardSceneSource(world, sceneWorld, transforms, cameraSystem, jobs,
                                               vfs, assets, resources);
    ASSERT_TRUE(sourceResult.IsOk()) << std::string(sourceResult.GetError().Message());
    auto sceneSource = std::move(sourceResult).Unwrap();
    auto instance = CreateAllowNoEnvironmentPipeline(
        MakeForwardDeviceServices(device, gpuRuntime, assets, resources), library, *sceneSource);
    ASSERT_TRUE(instance.IsOk()) << instance.GetError().Message();

    auto unsafe = duct::render::FrameLifecycle::Create(duct::render::FrameLifecycleDesc{
        .framesInFlight = {.maxFramesInFlight = 2, .cpuSubmitLead = 2},
    });
    ASSERT_TRUE(unsafe.IsOk());
    auto rejected = instance.Unwrap()->BindFrameLifecycle(unsafe.Unwrap());
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), duct::ErrorCode::InvalidData);
    auto safe = duct::render::FrameLifecycle::Create(duct::render::FrameLifecycleDesc{
        .framesInFlight = {.maxFramesInFlight = 2, .cpuSubmitLead = 1},
    });
    ASSERT_TRUE(safe.IsOk());
    EXPECT_TRUE(instance.Unwrap()->BindFrameLifecycle(safe.Unwrap()).IsOk());
    instance.Unwrap()->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(ForwardRenderPipeline, HealthyShutdownReleasesPhysicalizedTransientPool) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();

    auto bootstrap =
        duct::tests::rendering::BootstrapPreviewSampleScene(world, sceneWorld, assets, resources);
    ASSERT_TRUE(bootstrap.IsOk()) << bootstrap.GetError().Message();
    auto sourceResult = MakeForwardSceneSource(world, sceneWorld, transforms, cameraSystem, jobs,
                                               vfs, assets, resources);
    ASSERT_TRUE(sourceResult.IsOk()) << std::string(sourceResult.GetError().Message());
    auto sceneSource = std::move(sourceResult).Unwrap();
    auto instance = CreateAllowNoEnvironmentPipeline(
        MakeForwardDeviceServices(device, gpuRuntime, assets, resources), library, *sceneSource);
    ASSERT_TRUE(instance.IsOk()) << instance.GetError().Message();

    auto capture = CaptureForwardTestFrame(*sceneSource);
    ASSERT_TRUE(capture.IsOk()) << capture.GetError().Message();
    const duct::render::FrameSnapshot snapshot{.serial = kForwardTestSerial};
    duct::render::FrameToken frameToken;
    auto begin = instance.Unwrap()->BeginFrame(duct::render::FrameBeginContext{
        .snapshot = snapshot,
        .frameToken = frameToken,
    });
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    auto settings =
        instance.Unwrap()->SetFrameSettings(duct::render_pipeline_forward::PipelineFrameSettings{
            .serial = kForwardTestSerial,
            .views = {{
                .outputId = duct::render::OutputId{"test.swapchain"},
                .clearColor = duct::rhi::ClearColor{0.0F, 0.0F, 0.0F, 1.0F},
            }},
        });
    ASSERT_TRUE(settings.IsOk()) << settings.GetError().Message();
    duct::render::FrameContext frameContext;
    auto extract = instance.Unwrap()->Extract(duct::render::ExtractContext{
        .snapshot = snapshot,
        .frameContext = frameContext,
    });
    ASSERT_TRUE(extract.IsOk()) << extract.GetError().Message();

    auto rollbackToken = device.IssueCompletedRetirementToken(duct::rhi::GpuQueueClass::Graphics,
                                                              "healthy_pipeline_test");
    ASSERT_TRUE(rollbackToken.IsOk()) << rollbackToken.GetError().Message();
    auto presentation =
        duct::tests::rendering::BeginPresentationFrame(device, device.PrimaryPresentationTarget());
    ASSERT_TRUE(presentation.IsOk()) << presentation.GetError().Message();
    auto active = std::move(presentation).Unwrap();
    const duct::rhi::FrameResourceContext frame = active.frame;
    instance.Unwrap()->SetFrameResourceContext(frame);

    duct::frame_graph::Graph graph;
    auto built = instance.Unwrap()->BuildGraph(duct::render::GraphBuildContext{
        .snapshot = snapshot,
        .frameGraph = graph,
        .frameContext = frameContext,
        .acquiredPresentationTargets = active.acquired,
    });
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    const auto publishedSceneColor =
        instance.Unwrap()->GetPublishedSceneColor(duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(publishedSceneColor.has_value())
        << "the pipeline's own graph build must publish SceneColor";
    ASSERT_TRUE(graph.Compile().IsOk());

    const auto texturesBeforePhysicalize = device.GetTextureCreateCount();
    auto physicalized =
        instance.Unwrap()->PhysicalizeFrameGraph(graph, frame, rollbackToken.Unwrap());
    ASSERT_TRUE(physicalized.IsOk()) << physicalized.GetError().Message();
    const auto texturesAfterPhysicalize = device.GetTextureCreateCount();
    ASSERT_FALSE(physicalized.Unwrap().textureHandles.empty())
        << "the healthy-shutdown test needs physicalized transient entries";
    ASSERT_GT(texturesAfterPhysicalize, texturesBeforePhysicalize)
        << "physicalization must have created transient textures";
    ASSERT_TRUE(device.AbortPresentationBatch(std::move(active.batch)).IsOk());

    const auto progressBefore = device.GetLastSubmittedGpuProgress();
    const auto waitIdleBefore = device.GetWaitIdleCount();

    instance.Unwrap()->Shutdown();

    // Healthy shutdown waits for GPU work, requests an already-completed retirement token, and
    // lets the pool destroy the physicalized slot's placed resources and backing block through
    // the live device instead of abandoning them.
    EXPECT_GT(device.GetWaitIdleCount(), waitIdleBefore);
    EXPECT_NE(device.GetLastSubmittedGpuProgress(), progressBefore);
    for (std::size_t index = texturesBeforePhysicalize + 1; index <= texturesAfterPhysicalize;
         ++index) {
        EXPECT_TRUE(device.GetTextureDestroyed(static_cast<std::uint32_t>(index)))
            << "physicalized transient texture " << index
            << " must be destroyed by healthy shutdown";
    }
    EXPECT_TRUE(device.CaptureResourceLeakReport().backingResources.empty());
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(ForwardRenderPipeline, DeviceLostShutdownAbandonsTransientPoolWithoutCompletedToken) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();

    auto bootstrap =
        duct::tests::rendering::BootstrapPreviewSampleScene(world, sceneWorld, assets, resources);
    ASSERT_TRUE(bootstrap.IsOk()) << bootstrap.GetError().Message();
    auto sourceResult = MakeForwardSceneSource(world, sceneWorld, transforms, cameraSystem, jobs,
                                               vfs, assets, resources);
    ASSERT_TRUE(sourceResult.IsOk()) << std::string(sourceResult.GetError().Message());
    auto sceneSource = std::move(sourceResult).Unwrap();
    auto instance = CreateAllowNoEnvironmentPipeline(
        MakeForwardDeviceServices(device, gpuRuntime, assets, resources), library, *sceneSource);
    ASSERT_TRUE(instance.IsOk()) << instance.GetError().Message();

    // Drive the pipeline's own frame path so the real FrameTargets publishes SceneColor and the
    // transient pool materializes it, instead of hand-declaring a detached graph.
    auto capture = CaptureForwardTestFrame(*sceneSource);
    ASSERT_TRUE(capture.IsOk()) << capture.GetError().Message();
    const duct::render::FrameSnapshot snapshot{.serial = kForwardTestSerial};
    duct::render::FrameToken frameToken;
    auto begin = instance.Unwrap()->BeginFrame(duct::render::FrameBeginContext{
        .snapshot = snapshot,
        .frameToken = frameToken,
    });
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    auto settings =
        instance.Unwrap()->SetFrameSettings(duct::render_pipeline_forward::PipelineFrameSettings{
            .serial = kForwardTestSerial,
            .views = {{
                .outputId = duct::render::OutputId{"test.swapchain"},
                .clearColor = duct::rhi::ClearColor{0.0F, 0.0F, 0.0F, 1.0F},
            }},
        });
    ASSERT_TRUE(settings.IsOk()) << settings.GetError().Message();
    duct::render::FrameContext frameContext;
    auto extract = instance.Unwrap()->Extract(duct::render::ExtractContext{
        .snapshot = snapshot,
        .frameContext = frameContext,
    });
    ASSERT_TRUE(extract.IsOk()) << extract.GetError().Message();

    auto rollbackToken = device.IssueCompletedRetirementToken(duct::rhi::GpuQueueClass::Graphics,
                                                              "device_lost_pipeline_test");
    ASSERT_TRUE(rollbackToken.IsOk()) << rollbackToken.GetError().Message();
    auto presentation =
        duct::tests::rendering::BeginPresentationFrame(device, device.PrimaryPresentationTarget());
    ASSERT_TRUE(presentation.IsOk()) << presentation.GetError().Message();
    auto active = std::move(presentation).Unwrap();
    const duct::rhi::FrameResourceContext frame = active.frame;
    instance.Unwrap()->SetFrameResourceContext(frame);

    duct::frame_graph::Graph graph;
    auto built = instance.Unwrap()->BuildGraph(duct::render::GraphBuildContext{
        .snapshot = snapshot,
        .frameGraph = graph,
        .frameContext = frameContext,
        .acquiredPresentationTargets = active.acquired,
    });
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    const auto publishedSceneColor =
        instance.Unwrap()->GetPublishedSceneColor(duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(publishedSceneColor.has_value())
        << "the pipeline's own graph build must publish SceneColor";
    ASSERT_TRUE(graph.Compile().IsOk());

    auto physicalized =
        instance.Unwrap()->PhysicalizeFrameGraph(graph, frame, rollbackToken.Unwrap());
    ASSERT_TRUE(physicalized.IsOk()) << physicalized.GetError().Message();
    const auto& physicalizedTextures = physicalized.Unwrap().textureHandles;
    ASSERT_FALSE(physicalizedTextures.empty())
        << "the lost-shutdown test needs physicalized transient entries";
    ASSERT_NE(physicalizedTextures.find(publishedSceneColor->texture.resource),
              physicalizedTextures.end())
        << "the lost-shutdown test needs a physicalized SceneColor transient";
    ASSERT_TRUE(device.AbortPresentationBatch(std::move(active.batch)).IsOk());

    const auto progressBefore = device.GetLastSubmittedGpuProgress();
    const auto waitIdleBefore = device.GetWaitIdleCount();
    const auto bufferCount = device.GetMockBufferCount();
    std::vector<std::uint32_t> bufferDestroyCounts;
    bufferDestroyCounts.reserve(bufferCount);
    for (std::size_t index = 1; index <= bufferCount; ++index) {
        bufferDestroyCounts.push_back(
            device.GetBufferDestroyCount(static_cast<std::uint32_t>(index)));
    }
    const auto textureCount = device.GetTextureCreateCount();
    std::vector<std::uint32_t> textureDestroyCounts;
    textureDestroyCounts.reserve(textureCount);
    for (std::size_t index = 1; index <= textureCount; ++index) {
        textureDestroyCounts.push_back(
            device.GetTextureDestroyCount(static_cast<std::uint32_t>(index)));
    }

    device.NotifyDeviceLost();
    instance.Unwrap()->Shutdown();

    // The transient pool holds a successfully physicalized in-flight frame when the device is
    // lost, so Shutdown takes the existing abandonment fallback: no completed token was requested,
    // no WaitIdle was issued, and the gated owners did not destroy GPU resources through the lost
    // device.
    EXPECT_EQ(device.GetLastSubmittedGpuProgress(), progressBefore);
    EXPECT_EQ(device.GetWaitIdleCount(), waitIdleBefore);
    for (std::size_t index = 1; index <= bufferCount; ++index) {
        EXPECT_EQ(device.GetBufferDestroyCount(static_cast<std::uint32_t>(index)),
                  bufferDestroyCounts[index - 1]);
    }
    for (std::size_t index = 1; index <= textureCount; ++index) {
        EXPECT_EQ(device.GetTextureDestroyCount(static_cast<std::uint32_t>(index)),
                  textureDestroyCounts[index - 1]);
    }
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST_F(ForwardProductTest, OceanMediumFrameKeepsBaseLayoutAlongsideLightmappedGeometry) {
    using namespace duct;
    using namespace duct::render_pipeline_forward;
    const auto load = [&](const char* variant) {
        return library->FindVariantStage(
            {.shader = {"scene_renderer.forward"}, .variant = variant, .entryPoint = {"main"}},
            shader::Stage::Fragment, device.GetBackend());
    };
    const auto base = load("standard_pbr");
    ASSERT_TRUE(base.IsOk()) << FormatError(base.GetError());
    const auto extended = load("lightmapped");
    ASSERT_TRUE(extended.IsOk()) << FormatError(extended.GetError());
    auto created = MaterialBindings::Create(
        device, *gpu, shader::BuildPipelineLayoutDescriptor(base.Unwrap().reflection));
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto bindings = std::move(created).Unwrap();
    const auto lightmapped = bindings->EnsureClusteredFrameLayout(
        shader::BuildPipelineLayoutDescriptor(extended.Unwrap().reflection), true);
    ASSERT_TRUE(lightmapped.IsOk()) << FormatError(lightmapped.GetError());

    auto texture = gpu->CreateTexture({.width = 1,
                                       .height = 1,
                                       .format = rhi::Format::R16G16B16A16_SFloat,
                                       .usage = rhi::TextureUsage::Sampled});
    ASSERT_TRUE(texture.IsOk()) << FormatError(texture.GetError());
    const auto image = texture.Unwrap();
    const auto sampler = gpu->AcquireSampler({});
    ASSERT_TRUE(sampler.IsOk()) << FormatError(sampler.GetError());
    const auto sampled =
        rhi::CombinedImageSamplerBinding{.texture = image, .sampler = sampler.Unwrap()};
    rhi::BindGroupHandle transparent, ocean;
    const auto frameGroup =
        bindings->BindFrame({"layout.test"}, {.frameSlot = 0, .framesInFlight = 2}, {}, {}, sampled,
                            sampled, sampled, {}, sampled, true, nullptr, image, nullptr, image,
                            nullptr, &transparent, {sampled, sampled}, nullptr, &ocean);
    ASSERT_TRUE(frameGroup.IsOk()) << FormatError(frameGroup.GetError());
    EXPECT_EQ(device.RecordedGroupLayout(transparent), lightmapped.Unwrap());
    EXPECT_EQ(device.RecordedGroupLayout(ocean), bindings->FrameLayout());
    const auto& writes = device.GetBindGroupWrites(ocean);
    for (const unsigned slot : {7U, 8U}) {
        const auto found = std::ranges::find(writes, slot, &rhi::BindGroupWrite::binding);
        ASSERT_NE(found, writes.end());
        EXPECT_EQ(found->image.texture, image);
    }
    const auto retirement =
        device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics, "test");
    ASSERT_TRUE(retirement.IsOk());
    bindings.reset();
    ASSERT_TRUE(gpu->ReleaseSampler(sampler.Unwrap(), retirement.Unwrap()).IsOk());
    ASSERT_TRUE(gpu->RetireTexture(image, retirement.Unwrap()).IsOk());
}

TEST(ForwardMaterialBindings, DeviceLostDestroyAbandonsFrameRecordsWithoutDeviceDestroy) {
    duct::tests::rendering::MockDevice device;
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();

    const auto frameGroup = duct::shader::BindingGroupId{.value = "Frame"};
    duct::shader::PipelineLayoutDescriptor sceneLayout;
    sceneLayout.groups.push_back(duct::shader::PipelineLayoutGroup{
        .group = frameGroup,
        .resources =
            {
                duct::shader::ResourceBinding{
                    .group = frameGroup,
                    .name = "frame_uniforms",
                    .slot = 0,
                    .type = duct::rhi::BindingType::UniformBuffer,
                    .stages =
                        duct::rhi::ShaderStageMask::Vertex | duct::rhi::ShaderStageMask::Fragment,
                },
            },
    });

    for (const std::uint32_t slot : {1U, 2U, 3U, 4U, 7U, 8U})
        sceneLayout.groups[0].resources.push_back(
            {.group = frameGroup,
             .name = "irradiance_" + std::to_string(slot),
             .slot = slot,
             .type = slot == 1 ? duct::rhi::BindingType::UniformBuffer
                               : duct::rhi::BindingType::CombinedImageSampler,
             .stages = duct::rhi::ShaderStageMask::Fragment});
    auto atlas = gpuRuntime.CreateTexture({.width = 1,
                                           .height = 1,
                                           .format = duct::rhi::Format::R16G16B16A16_SFloat,
                                           .usage = duct::rhi::TextureUsage::Sampled});
    ASSERT_TRUE(atlas.IsOk());
    auto bindingsResult =
        duct::render_pipeline_forward::MaterialBindings::Create(device, gpuRuntime, sceneLayout);
    ASSERT_TRUE(bindingsResult.IsOk()) << bindingsResult.GetError().Message();
    auto bindings = std::move(bindingsResult).Unwrap();
    auto bound = bindings->BindFrame({"test.swapchain"}, {.frameSlot = 0, .framesInFlight = 2}, {},
                                     {}, {.texture = atlas.Unwrap()}, {.texture = atlas.Unwrap()},
                                     {.texture = atlas.Unwrap()}, {}, {}, false, nullptr,
                                     atlas.Unwrap(), nullptr, atlas.Unwrap());
    ASSERT_TRUE(bound.IsOk()) << bound.GetError().Message();
    const auto frameBindGroup = bound.Unwrap();
    const auto frameLayout = bindings->FrameLayout();
    const auto progressBefore = device.GetLastSubmittedGpuProgress();
    const auto destroyedBuffersBefore = device.GetDestroyedCount();

    device.NotifyDeviceLost();
    bindings.reset();

    // Abandoned instead of retired: no completed token, no Destroy* through the lost device, and
    // the destructor drops the frame records without terminating.
    EXPECT_EQ(device.GetLastSubmittedGpuProgress(), progressBefore);
    EXPECT_EQ(device.GetDestroyedCount(), destroyedBuffersBefore);
    EXPECT_FALSE(device.GetBindGroupFreed(frameBindGroup.index));
    EXPECT_FALSE(device.GetLayoutDestroyed(frameLayout.index));
}

TEST(ForwardEnvironment, NoLocalPayloadAndStableMaskBindingsOnlyWriteChangedInputs) {
    using namespace duct;
    tests::rendering::MockDevice device;
    auto limits = device.GetFeatureProfile().limits;
    limits.maxFragmentSamplers = 24;
    limits.maxFragmentSampledImages = 24;
    device.SetDeviceLimits(limits);
    auto createdRuntime = gpu_runtime::Runtime::Create({.device = &device});
    ASSERT_TRUE(createdRuntime.IsOk());
    auto runtime = std::move(createdRuntime).Unwrap();
    const auto layout = [](std::uint32_t imageCount) {
        shader::PipelineLayoutGroup group{.group = {"Environment"}};
        for (std::uint32_t i = 0; i <= imageCount; ++i) {
            group.resources.push_back({.group = group.group,
                                       .name = "environment_" + std::to_string(i),
                                       .slot = i,
                                       .type = i == 0 ? rhi::BindingType::UniformBuffer
                                                      : rhi::BindingType::CombinedImageSampler,
                                       .stages = rhi::ShaderStageMask::Fragment});
        }
        shader::PipelineLayoutDescriptor result;
        result.groups.push_back(std::move(group));
        return result;
    };
    auto createdEnvironment =
        render_pipeline_forward::Environment::Create(device, runtime, layout(4));
    ASSERT_TRUE(createdEnvironment.IsOk());
    auto environment = std::move(createdEnvironment).Unwrap();
    io::VFS vfs;
    resource::AssetRegistry assets;
    resource::Registry resources(vfs);
    {
        render_residency::Manager residency(device, runtime, environment->Layout());
        auto prepared = environment->Prepare({}, assets, resources, residency, nullptr);
        ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
        EXPECT_FALSE(prepared.Unwrap().local);
        EXPECT_FALSE(prepared.Unwrap().useImageBasedLighting);
        const auto updates = device.GetUpdateBindGroupCount();
        const auto allocations = runtime.CaptureLedgerSnapshot().runtimeAllocationLiveCount;
        auto repeat = environment->Prepare({}, assets, resources, residency, nullptr);
        ASSERT_TRUE(repeat.IsOk()) << repeat.GetError().Message();
        EXPECT_FALSE(repeat.Unwrap().local);
        EXPECT_EQ(device.GetUpdateBindGroupCount(), updates);
        EXPECT_EQ(runtime.CaptureLedgerSnapshot().runtimeAllocationLiveCount, allocations);
    }
    ASSERT_TRUE(environment->EnsureLocalLayout(layout(12)).IsOk());
    const rhi::TextureDesc textureDesc{.arrayLayers = 6,
                                       .format = rhi::Format::R16G16B16A16_SFloat,
                                       .dimension = rhi::TextureDimension::TextureCube};
    auto firstTexture = runtime.CreateTexture(textureDesc);
    auto secondTexture = runtime.CreateTexture(textureDesc);
    auto samplerResult = runtime.AcquireSampler({});
    ASSERT_TRUE(firstTexture.IsOk());
    ASSERT_TRUE(secondTexture.IsOk());
    ASSERT_TRUE(samplerResult.IsOk());
    const auto texture = firstTexture.Unwrap(), replacement = secondTexture.Unwrap();
    const auto sampler = samplerResult.Unwrap();
    render_pipeline_forward::PreparedLocalReflections local;
    local.globalTextures.fill({texture, sampler});
    local.localTextures.fill({texture, sampler});
    local.localUniforms.params = {2, 0, 1, 1};
    local.localUniforms.capturePriority[0].w = std::bit_cast<float>(std::int32_t{-1});
    render_pipeline_forward::GeometryDraws draws;
    draws.opaque.resize(2);
    draws.alphaTest.resize(1);
    for (auto& draw : draws.opaque)
        draw.reflectionProbeMask = 1;
    draws.alphaTest.front().reflectionProbeMask = 1;
    auto frame = rhi::FrameResourceContext{.frameSlot = 0, .framesInFlight = 2, .frameSerial = 1};
    const auto initialUpdates = device.GetUpdateBindGroupCount();
    ASSERT_TRUE(environment->BindLocalDraws({"test.first"}, frame, local, draws).IsOk());
    const auto group = draws.opaque.front().environmentBindGroup;
    EXPECT_EQ(group, draws.opaque.back().environmentBindGroup);
    EXPECT_EQ(group, draws.alphaTest.front().environmentBindGroup);
    EXPECT_EQ(device.GetUpdateBindGroupCount(), initialUpdates + 1);
    const auto initialWrites = device.GetWriteBufferCount();
    frame.frameSerial = 3;
    ASSERT_TRUE(environment->BindLocalDraws({"test.first"}, frame, local, draws).IsOk());
    EXPECT_EQ(device.GetUpdateBindGroupCount(), initialUpdates + 1);
    EXPECT_EQ(device.GetWriteBufferCount(), initialWrites);
    EXPECT_EQ(draws.opaque.front().environmentBindGroup, group);
    local.localUniforms.capturePriority[0].x = .25F;
    ASSERT_TRUE(environment->BindLocalDraws({"test.first"}, frame, local, draws).IsOk());
    EXPECT_EQ(device.GetUpdateBindGroupCount(), initialUpdates + 1);
    const auto& writes = device.GetBindGroupWrites(group);
    ASSERT_EQ(writes.size(), 13U);
    const auto& bytes = device.GetMockBuffer(writes[0].buffer.buffer).storage;
    render_pipeline_forward::LocalReflectionUniforms uploaded;
    ASSERT_GE(bytes.size(), sizeof(uploaded));
    std::memcpy(&uploaded, bytes.data(), sizeof(uploaded));
    EXPECT_FLOAT_EQ(uploaded.capturePriority[0].x, .25F);
    EXPECT_FLOAT_EQ(uploaded.params.y, 1);
    local.localTextures[0].texture = replacement;
    ASSERT_TRUE(environment->BindLocalDraws({"test.first"}, frame, local, draws).IsOk());
    EXPECT_EQ(device.GetUpdateBindGroupCount(), initialUpdates + 2);
    const auto& changedWrites = device.GetBindGroupWrites(group);
    ASSERT_EQ(changedWrites.size(), 26U);
    EXPECT_EQ(changedWrites[18].binding, 5U);
    EXPECT_EQ(changedWrites[18].image.texture, replacement);
    frame.frameSlot = 1;
    ASSERT_TRUE(environment->BindLocalDraws({"test.first"}, frame, local, draws).IsOk());
    EXPECT_NE(draws.opaque.front().environmentBindGroup, group);
    ASSERT_TRUE(environment->BindLocalDraws({"test.second"}, frame, local, draws).IsOk());
    EXPECT_EQ(device.GetUpdateBindGroupCount(), initialUpdates + 4);
    environment.reset();
    EXPECT_TRUE(gpu_runtime::RetireAfterCompletedWork(runtime, texture, "test_texture").IsOk());
    EXPECT_TRUE(gpu_runtime::RetireAfterCompletedWork(runtime, replacement, "test_texture").IsOk());
    EXPECT_TRUE(gpu_runtime::RetireAfterCompletedWork(runtime, sampler, "test_sampler").IsOk());
    runtime.CollectRetired();
    EXPECT_EQ(runtime.CaptureLedgerSnapshot().runtimeAllocationLiveCount, 0U);
}

namespace {
struct PreviewBindingFixture {
    duct::tests::rendering::MockDevice device;
    std::optional<duct::gpu_runtime::Runtime> gpu;
    std::unique_ptr<duct::render_pipeline_forward::ReflectionProbePreviewPass> pass;
    duct::rhi::BindGroupLayoutHandle frameLayout;
    duct::rhi::TextureHandle texture;
    duct::rhi::SamplerHandle sampler;

    auto Initialize(std::uint32_t capacity) -> duct::Result<void> {
        using namespace duct;
        DUCT_TRY_ASSIGN(gpu, gpu_runtime::Runtime::Create(
                                 {.device = &device, .descriptorPools = {.global = capacity}}));
        const std::array entries{rhi::BindGroupLayoutEntry{
            .binding = 0,
            .type = rhi::BindingType::UniformBuffer,
            .stages = rhi::ShaderStageMask::Vertex | rhi::ShaderStageMask::Fragment}};
        DUCT_TRY_ASSIGN(frameLayout, device.CreateBindGroupLayout({.bindings = entries}));
        DUCT_TRY_ASSIGN(auto library,
                        shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT));
        DUCT_TRY_ASSIGN(pass, render_pipeline_forward::ReflectionProbePreviewPass::Create(
                                  device, *gpu, library, frameLayout,
                                  rhi::Format::R16G16B16A16_SFloat, rhi::Format::D32_SFloat));
        DUCT_TRY_ASSIGN(texture,
                        device.CreateTexture({.arrayLayers = 6,
                                              .format = rhi::Format::R16G16B16A16_SFloat,
                                              .dimension = rhi::TextureDimension::TextureCube,
                                              .usage = rhi::TextureUsage::Sampled}));
        DUCT_TRY_ASSIGN(sampler, device.CreateSampler({}));
        return Result<void>::Ok();
    }
    ~PreviewBindingFixture() {
        pass.reset();
        if (gpu)
            gpu->CollectRetired();
        device.DestroySampler(sampler);
        device.DestroyTexture(texture);
        device.DestroyBindGroupLayout(frameLayout);
    }
};
} // namespace

TEST(ForwardReflectionProbePreview, SecondAllocationFailureLeavesOnlyAcquiredBindingsToRetire) {
    using namespace duct;
    PreviewBindingFixture fixture;
    ASSERT_TRUE(fixture.Initialize(1).IsOk());
    std::array<render_pipeline_forward::ReflectionProbePreviewDraw, 2> draws{};
    for (auto& draw : draws)
        draw.image = {fixture.texture, fixture.sampler};
    const render::OutputId output{"preview_allocation_failure"};
    const auto bound = fixture.pass->BindDraws(
        output, {.frameSlot = 0, .framesInFlight = 1, .frameSerial = 1}, draws, {});
    ASSERT_TRUE(bound.IsErr());
    ASSERT_TRUE(draws[0].binding.IsValid());
    EXPECT_FALSE(draws[1].binding.IsValid());
    auto token = fixture.device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics, "test");
    ASSERT_TRUE(token.IsOk());
    ASSERT_TRUE(fixture.pass->RetireView(output, token.Unwrap()).IsOk());
    EXPECT_TRUE(fixture.pass->RetireView(output, token.Unwrap()).IsOk());
    fixture.gpu->CollectRetired();
    EXPECT_TRUE(fixture.device.GetBindGroupFreed(draws[0].binding.index));
    EXPECT_EQ(fixture.gpu->CaptureLedgerSnapshot().descriptorLiveCount, 0U);
}

TEST(ForwardReflectionProbePreview, PartialRetirementCanResumeWithoutRetiringTheFirstBindingTwice) {
    using namespace duct;
    PreviewBindingFixture fixture;
    ASSERT_TRUE(fixture.Initialize(2).IsOk());
    std::array<render_pipeline_forward::ReflectionProbePreviewDraw, 2> draws{};
    for (auto& draw : draws)
        draw.image = {fixture.texture, fixture.sampler};
    const render::OutputId output{"preview_retirement_failure"};
    ASSERT_TRUE(
        fixture.pass
            ->BindDraws(output, {.frameSlot = 0, .framesInFlight = 1, .frameSerial = 1}, draws, {})
            .IsOk());
    auto write = fixture.gpu->BeginBindGroupWrite(draws[1].binding);
    ASSERT_TRUE(write.IsOk());
    auto token = fixture.device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics, "test");
    ASSERT_TRUE(token.IsOk());
    auto first = fixture.pass->RetireView(output, token.Unwrap());
    ASSERT_TRUE(first.IsErr());
    EXPECT_EQ(first.GetError().Code(), ErrorCode::InvalidData);
    ASSERT_TRUE(fixture.gpu->CommitBindGroupWrite(write.Unwrap()).IsOk());
    EXPECT_TRUE(fixture.pass->RetireView(output, token.Unwrap()).IsOk());
    fixture.pass.reset();
    fixture.gpu->CollectRetired();
    EXPECT_TRUE(fixture.device.GetBindGroupFreed(draws[0].binding.index));
    EXPECT_TRUE(fixture.device.GetBindGroupFreed(draws[1].binding.index));
    EXPECT_EQ(fixture.gpu->CaptureLedgerSnapshot().descriptorLiveCount, 0U);
}

TEST(ForwardReflectionProbePreview, PreparationAcrossProbeAndViewCounts) {
    using namespace duct;
    PreviewBindingFixture fixture;
    ASSERT_TRUE(fixture.Initialize(1).IsOk());
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::ReflectionProbeResourceDesc desc{.probeId = {0x7ac1, 1}, .size = 1, .mipLevels = 1};
    desc.pixels.resize(48);
    auto handle =
        resources.RegisterLoaded("/prepare/cube", resource::ReflectionProbeResource{desc});
    ASSERT_TRUE(handle.IsOk());
    render_residency::Manager residency(fixture.device, *fixture.gpu, {});
    for (std::uint64_t count : {10U, 100U, 1000U}) {
        scene_renderer::RenderSceneFrame frame;
        frame.view.camera.cameraPosition = {0, 0, 5};
        frame.view.camera.viewProjectionMatrix =
            math::float4x4::Ortho(-2, 2, -2, 2, .1F, 10) *
            math::float4x4::TryLookAt({0, 0, 5}, {0, 0, 0}, {0, 1, 0}).Unwrap();
        std::vector<core::SceneEntityId> requested;
        for (std::uint64_t id = 1; id <= count; ++id) {
            requested.push_back({0x7ac1, id});
            frame.scene.reflectionProbes.push_back(
                {.sceneEntity = requested.back(),
                 .status = scene_renderer::ReflectionProbeStatus::Ready,
                 .resource = handle.Unwrap()});
        }
        std::reverse(requested.begin(), requested.end());
        for (const bool offered : {false, true}) {
            frame.scene.reflectionPreview =
                offered
                    ? std::make_shared<const std::vector<scene_renderer::RenderReflectionProbe>>(
                          frame.scene.reflectionProbes)
                    : nullptr;
            for (const std::size_t views : {1U, 4U}) {
                std::vector<double> times;
                for (int sample = -1; sample < 30; ++sample) {
                    auto transaction = residency.BeginUploadTransaction();
                    ASSERT_TRUE(transaction.IsOk());
                    const auto start = std::chrono::steady_clock::now();
                    for (std::size_t view = 0; view < views; ++view) {
                        auto draws = fixture.pass->Prepare(requested, frame, resources, residency,
                                                           transaction.Unwrap());
                        ASSERT_TRUE(draws.IsOk()) << draws.GetError().Message();
                        ASSERT_EQ(draws.Unwrap().size(), count);
                    }
                    const double elapsed = std::chrono::duration<double, std::milli>(
                                               std::chrono::steady_clock::now() - start)
                                               .count();
                    ASSERT_TRUE(residency.SubmitUploadTransaction(transaction.Unwrap()).IsOk());
                    if (sample >= 0)
                        times.push_back(elapsed);
                }
                std::sort(times.begin(), times.end());
                std::printf("[PROBE_PREPARE] probes=%llu preview=%d views=%zu samples=30 "
                            "medianMs=%.3f p99Ms=%.3f\n",
                            static_cast<unsigned long long>(count), offered, views, times[15],
                            times[29]);
            }
        }
    }
}

namespace {
namespace shadows = duct::render_pipeline_forward;
using duct::scene_renderer::LocalLightKind;
using duct::scene_renderer::RenderLocalLight;

auto ShadowView(std::uint32_t pixels) -> shadows::LocalShadowView {
    auto camera = duct::scene_renderer::RenderViewData{};
    camera.hasActiveCamera = true;
    camera.cameraPosition = {0, 0, 4};
    camera.viewMatrix = duct::math::float4x4::TryLookAt({0, 0, 4}, {0, 0, 0}, {0, 1, 0}).Unwrap();
    camera.projectionMatrix = duct::math::float4x4::Ortho(-2, 2, -2, 2, 0.01F, 20);
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    return {camera, {pixels, pixels}};
}

auto ShadowLight(std::uint64_t id, LocalLightKind kind, float degrees = 30.F) -> RenderLocalLight {
    return {.id = {0, id},
            .axis = {0, 0, 1},
            .color = {1, 1, 1},
            .intensity = 1,
            .range = 5,
            .cosOuter = std::cos(degrees * duct::math::kPi / 180.F),
            .kind = kind,
            .enabled = true,
            .width = 2,
            .height = 1,
            .castsShadow = true};
}

TEST(ForwardLocalShadowAtlas, BudgetRecoversWholeAtomicGroupsAndUsesMortonOrder) {
    const std::array views{ShadowView(4096)};
    std::vector<RenderLocalLight> lights;
    for (std::uint64_t id = 22; id != 0; --id)
        lights.push_back(ShadowLight(id, LocalLightKind::Point));
    auto planResult = shadows::PlanLocalShadows(lights, views);
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap();
    EXPECT_EQ(plan.stats.requested, 22U);
    // Six tiles per light: each tier grants two lights, leaving four tiles to split or reject.
    EXPECT_EQ(plan.stats.granted, 8U);
    EXPECT_EQ(plan.stats.allocatedFaces, 48U);
    EXPECT_EQ(plan.stats.downgraded, 6U);
    ASSERT_EQ(plan.rejected.size(), 14U);
    EXPECT_EQ(plan.rejected[0].key.id.lo, 9U);
    EXPECT_EQ(plan.rejected[0].reason, shadows::LocalShadowRejection::AtlasFull);
    EXPECT_EQ(plan.faces[0].tile, (std::array{0U, 0U, 1024U, 10U}));
    EXPECT_EQ(plan.faces[1].tile, (std::array{1024U, 0U, 1024U, 10U}));
    EXPECT_EQ(plan.faces[2].tile, (std::array{0U, 1024U, 1024U, 10U}));
    EXPECT_EQ(plan.faces[3].tile, (std::array{1024U, 1024U, 1024U, 10U}));
    for (std::size_t i = 0; i < plan.grants.size(); ++i) {
        const auto& grant = plan.grants[i];
        EXPECT_EQ(grant.key.id.lo, i + 1);
        EXPECT_EQ(grant.firstFace, 6U * i);
        for (const auto& face : std::span{plan.faces}.subspan(grant.firstFace, 6))
            EXPECT_EQ(face.tile[2], grant.tileSize);
    }
    for (std::size_t i = 0; i < plan.faces.size(); ++i) {
        const auto [x, y, s, g] = plan.faces[i].tile;
        for (std::size_t j = i + 1; j < plan.faces.size(); ++j) {
            const auto [u, v, t, gutter] = plan.faces[j].tile;
            EXPECT_TRUE(x + s <= u || u + t <= x || y + s <= v || v + t <= y);
        }
    }

    auto faceBudget = shadows::PlanLocalShadows(lights, std::array{ShadowView(96)});
    ASSERT_TRUE(faceBudget.IsOk()) << faceBudget.GetError().Message();
    EXPECT_EQ(faceBudget.Unwrap().stats.allocatedFaces, 126U);
    ASSERT_EQ(faceBudget.Unwrap().rejected.size(), 1U);
    EXPECT_EQ(faceBudget.Unwrap().rejected[0].key.id.lo, 22U);
    EXPECT_EQ(faceBudget.Unwrap().rejected[0].reason, shadows::LocalShadowRejection::FaceBudget);

    lights.clear();
    for (std::uint64_t id = 65; id != 0; --id)
        lights.push_back(ShadowLight(id, LocalLightKind::Spot));
    auto small = shadows::PlanLocalShadows(lights, std::array{ShadowView(96)});
    ASSERT_TRUE(small.IsOk()) << small.GetError().Message();
    EXPECT_EQ(small.Unwrap().stats.granted, 64U);
    ASSERT_EQ(small.Unwrap().rejected.size(), 1U);
    EXPECT_EQ(small.Unwrap().rejected[0].key.id.lo, 65U);
    EXPECT_EQ(small.Unwrap().rejected[0].reason, shadows::LocalShadowRejection::LightBudget);
}

TEST(ForwardLocalShadowAtlas, ProjectionCoverageAndClusterRecordsFollowTheirOwnOrders) {
    using namespace duct;
    std::array lights{
        ShadowLight(7, LocalLightKind::Point),        ShadowLight(6, LocalLightKind::Spot, 30),
        ShadowLight(5, LocalLightKind::Spot, 75),     ShadowLight(4, LocalLightKind::Spot, 76),
        ShadowLight(3, LocalLightKind::Spot, 89.99F), ShadowLight(2, LocalLightKind::Spot, 90),
        ShadowLight(1, LocalLightKind::Rectangle)};
    lights[0].sourceRadius = 3.2F * 2.F / 54.F;
    lights[1].sourceRadius = 0.2F;
    lights[3].sourceRadius = 0.5F;
    const std::array angles{45.F, 30.F, 75.F, 45.F, 45.F, 45.F, 45.F};
    const std::array masks{0x3fU, 1U, 1U, 0x1fU, 0x1fU, 0x1fU, 0x1fU};
    const auto result = shadows::PlanLocalShadows(lights, std::array{ShadowView(128)});
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& plan = result.Unwrap();
    ASSERT_EQ(plan.grants.size(), lights.size());

    auto clusterResult =
        shadows::BuildLightClusterInput(lights, ShadowView(128).camera, {128, 128});
    ASSERT_TRUE(clusterResult.IsOk()) << clusterResult.GetError().Message();
    const auto& cluster = clusterResult.Unwrap();
    EXPECT_EQ(cluster.sourceLightIndices, (std::vector<std::size_t>{0, 1, 2, 3, 4, 5, 6}));
    ASSERT_FALSE(plan.grants.empty());
    EXPECT_EQ(plan.grants.front().sourceIndex, 6U); // Rectangle radiant weight wins world order.
    const auto metadata = shadows::BuildLocalShadowMetadata(plan, cluster);
    EXPECT_EQ(metadata.header, (std::array{7U, 28U, 4096U, 0U}));
    for (std::size_t i = 0; i < cluster.sourceLightIndices.size(); ++i) {
        const auto source = cluster.sourceLightIndices[i];
        const auto& record = metadata.lights[i];
        EXPECT_EQ(record.indices[0], i);
        EXPECT_EQ(record.indices[2], masks[source]);
        EXPECT_FLOAT_EQ(record.settings.z, source == 6 ? 1.F : lights[source].sourceRadius);
        EXPECT_EQ(record.settings.w, source == 6 ? 0.5F : 0.F);
        const auto& face = metadata.faces[record.indices[1]];
        if (source == 0) {
            // Axial receiver and a blocker at half its depth (PCSS scale = 1).
            const float radiusTexels =
                0.5F * float(face.tile[2]) * record.settings.z / (2.F * face.projection.z);
            EXPECT_NEAR(radiusTexels, 3.2F, 1e-5F);
        }
        if (source != 1 && source != 2)
            continue;
        for (const float sign : {-1.F, 1.F}) {
            const auto tangent = std::tan(angles[source] * math::kPi / 180.F);
            const auto edge = face.logicalWorldToClip * math::float4{sign * tangent, 0, 1, 1};
            const float pixel = (edge.x / edge.w * 0.5F + 0.5F) * float(face.tile[2]);
            EXPECT_NEAR(std::min(pixel, float(face.tile[2]) - pixel), 10.F, 2e-4F);
        }
    }
    for (const auto& face : plan.faces) {
        const auto& m = face.logicalWorldToClip.m;
        for (const auto& column : m)
            for (float component : column)
                EXPECT_TRUE(std::isfinite(component));
        const auto right = math::Normalize(math::float3{m[0][0], m[1][0], m[2][0]});
        const auto down = math::Normalize(math::float3{m[0][1], m[1][1], m[2][1]});
        const auto depth = math::Normalize(math::float3{m[0][3], m[1][3], m[2][3]});
        EXPECT_NEAR(math::Dot(right, down), 0.F, 2e-6F);
        EXPECT_NEAR(math::Dot(right, depth), 0.F, 2e-6F);
        EXPECT_NEAR(math::Dot(down, depth), 0.F, 2e-6F);
    }
}

TEST(ForwardLocalShadowAtlas, HemisphereFaceFourRecoversRotatedLocalCoordinates) {
    using namespace duct;
    auto light = ShadowLight(1, LocalLightKind::Rectangle);
    light.position = {0.4F, -0.2F, 0.5F};
    light.rotation = math::Quat::FromAxisAngle(math::Normalize(math::float3{1, 2, 3}), 0.7F);
    const std::array lights{light};
    const auto plan = shadows::PlanLocalShadows(lights, std::array{ShadowView(128)});
    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    ASSERT_EQ(plan.Unwrap().faces.size(), 5U);
    const auto& face = plan.Unwrap().faces[4];
    for (const auto xyz :
         {math::float3{4, -1, 0.25F}, {-0.5F, 4, 1}, {0.5F, 0.75F, 3}, {1, -4, -0.5F}}) {
        const auto world = light.position + light.rotation.RotateVector(xyz);
        const auto clip = face.logicalWorldToClip * math::float4{world.x, world.y, world.z, 1};
        EXPECT_NEAR(-clip.x * face.projection.z, xyz.x, 1e-6F);
        EXPECT_NEAR(-clip.y * face.projection.w, xyz.y, 1e-6F);
        EXPECT_NEAR(clip.w, xyz.z, 1e-6F);
    }
}

TEST(ForwardLocalShadowAtlas, MultipleViewsUseMaximumAndStableExtentRetainsTier) {
    const std::array lights{ShadowLight(1, LocalLightKind::Spot)};
    const auto small = ShadowView(180);
    auto first = shadows::PlanLocalShadows(lights, std::array{small});
    ASSERT_TRUE(first.IsOk());
    ASSERT_EQ(first.Unwrap().grants.size(), 1U);
    EXPECT_EQ(first.Unwrap().grants[0].tileSize, 128U);
    for (int frame = 0; frame < 120; ++frame) {
        const auto width = frame % 2 ? 175U : 195U;
        auto next = shadows::PlanLocalShadows(lights, std::array{ShadowView(width), small},
                                              first.Unwrap().grants);
        ASSERT_TRUE(next.IsOk());
        ASSERT_EQ(next.Unwrap().grants.size(), 1U);
        EXPECT_EQ(next.Unwrap().grants[0].tileSize, 128U);
        first = std::move(next);
    }
    auto multiple = shadows::PlanLocalShadows(lights, std::array{small, small, small, small});
    ASSERT_TRUE(multiple.IsOk());
    ASSERT_EQ(multiple.Unwrap().grants.size(), 1U);
    EXPECT_EQ(multiple.Unwrap().grants[0].tileSize, 128U);
}

TEST(ForwardLocalShadowAtlas, PerspectiveRetainsNearCrossingAndClipsRectangleRearBounds) {
    using namespace duct;
    const std::array lights{ShadowLight(1, LocalLightKind::Rectangle)};
    const auto result = shadows::PlanLocalShadows(lights, std::array{ShadowView(256)});
    ASSERT_TRUE(result.IsOk());
    const auto& plan = result.Unwrap();
    ASSERT_EQ(plan.faces.size(), 5U);
    const std::array bounds{math::AABB{{0.25F, -0.1F, -0.05F}, {0.5F, 0.1F, 0.F}},
                            math::AABB{{0.25F, -0.1F, -0.05F}, {0.5F, 0.1F, 0.05F}},
                            math::AABB{{-0.001F, -0.001F, 0.0001F}, {0.001F, 0.001F, 0.2F}}};
    shadows::GeometryDraws draws;
    shadows::CullShadowCasters(draws, bounds, {}, &plan);
    EXPECT_EQ(draws.visibleShadowCasterIndices, (std::vector<std::size_t>{1, 2}));
    ASSERT_EQ(draws.localShadowFaceCasters.size(), 5U);
    EXPECT_TRUE(std::ranges::find(draws.localShadowFaceCasters[0], 0U) !=
                draws.localShadowFaceCasters[0].end());
    EXPECT_TRUE(std::ranges::find(draws.localShadowFaceCasters[4], 1U) !=
                draws.localShadowFaceCasters[4].end());
}
} // namespace

TEST(ForwardFroxel, GridIsBoundedAndRadialMapRoundTripsAtEveryBoundary) {
    using namespace duct;
    using namespace render_pipeline_forward;
    const auto projection = math::float4x4::TryPerspective(.8F, 16.F / 9.F, .1F, 1000.F).Unwrap();
    struct Example {
        render::Extent2D extent;
        unsigned width, height;
    };
    const std::array examples{Example{{1280, 720}, 160, 90}, Example{{1416, 782}, 177, 98},
                              Example{{1920, 1080}, 240, 135}, Example{{3840, 2160}, 240, 135},
                              Example{{1080, 1920}, 135, 240}};
    EXPECT_EQ(kFroxelDepth, 128U);
    for (const auto& example : examples) {
        const auto grid = BuildFroxelGrid(example.extent, projection, 64.F);
        ASSERT_TRUE(grid.has_value());
        EXPECT_EQ(grid->width, example.width);
        EXPECT_EQ(grid->height, example.height);
        EXPECT_FLOAT_EQ(grid->depthScale, 4.F);
        EXPECT_FLOAT_EQ(FroxelBoundary(0, *grid), 0.F);
        EXPECT_FLOAT_EQ(FroxelBoundary(kFroxelDepth, *grid), 64.F);
        EXPECT_FLOAT_EQ(FroxelCoordinate(-1.F, *grid), 0.F);
        for (unsigned i = 1; i <= kFroxelDepth; ++i) {
            const float b = FroxelBoundary(i, *grid);
            EXPECT_GT(b, FroxelBoundary(i - 1, *grid));
            EXPECT_NEAR(FroxelCoordinate(b, *grid), float(i), 1e-4F);
        }
        const auto at10m = static_cast<unsigned>(FroxelCoordinate(10.F, *grid));
        EXPECT_LT(FroxelBoundary(at10m + 1, *grid) - FroxelBoundary(at10m, *grid), .35F);
    }
    EXPECT_FALSE(BuildFroxelGrid({0, 720}, projection, 64.F));
    EXPECT_FALSE(BuildFroxelGrid({1280, 720}, projection, .05F));
    EXPECT_FALSE(BuildFroxelGrid({1280, 720}, math::float4x4::Identity(), 64.F));
}

namespace {
#define FOG_MAX std::max
#define FOG_CLAMP std::clamp
#define FOG_SQRT std::sqrt
#include "shaders/src/scene_renderer/fog/volumetric_phase.inc"
#undef FOG_SQRT
#undef FOG_CLAMP
#undef FOG_MAX
} // namespace

TEST(ForwardFroxel, TwoLobePhaseConservesEnergyAndBrightensSideScatter) {
    constexpr auto inverseFourPi = 1.F / (4.F * duct::math::kPi);
    EXPECT_FLOAT_EQ(VolumetricPhase(0.F, -1.F), inverseFourPi);
    EXPECT_FLOAT_EQ(VolumetricPhase(0.F, 1.F), inverseFourPi);
    EXPECT_NEAR(VolumetricPhase(.8F, 0.F) / HenyeyGreenstein(.8F, 0.F), 2.28F, .015F);
    EXPECT_GT(VolumetricPhase(.8F, 1.F), 0.7F * HenyeyGreenstein(.8F, 1.F));
    constexpr unsigned steps = 32768;
    for (float g : {-0.9F, 0.0F, 0.9F}) {
        double integral = 0.0;
        float previous = VolumetricPhase(g, -1.F);
        for (unsigned i = 0; i < steps; ++i) {
            const float c = (2.F * i + 1.F) / steps - 1.F;
            const float phase = VolumetricPhase(g, c);
            if (!(phase > 0.F) || (g < 0.F ? phase > previous : phase < previous))
                FAIL() << "g=" << g << " cosine=" << c << " phase=" << phase;
            integral += phase;
            previous = phase;
        }
        EXPECT_NEAR(integral * (4.0 * duct::math::kPi / steps), 1.0, 0.0001);
    }
}

TEST(ForwardFroxel, AbortedOrInactiveFramesDoNotPublishOrAdvanceHistory) {
    using namespace duct::render_pipeline_forward;
    VolumetricFogView view;
    view.pending = FroxelHistory{.serial = 1};
    view.EndFrame(true);
    ASSERT_TRUE(view.history.has_value());
    EXPECT_EQ(view.history->serial, 1U);
    EXPECT_EQ(view.readIndex, 1U);
    EXPECT_EQ(view.phase, 1U);
    view.pending = FroxelHistory{.serial = 2};
    view.EndFrame(false);
    EXPECT_FALSE(view.history);
    EXPECT_FALSE(view.pending);
    EXPECT_EQ(view.readIndex, 1U);
    EXPECT_EQ(view.phase, 1U);
    view.pending = FroxelHistory{.serial = 3};
    view.EndFrame(true);
    EXPECT_EQ(view.readIndex, 0U);
    EXPECT_EQ(view.phase, 2U);
    ASSERT_TRUE(view.history);
    EXPECT_EQ(view.history->serial, 3U);
    view.EndFrame(true);
    EXPECT_FALSE(view.history);
    EXPECT_EQ(view.phase, 2U);
}

TEST(OceanQuadtree, SmallCameraMoveRetainsWorldGrid) {
    using duct::render_pipeline_forward::BuildOceanPatches;
    duct::math::Frustum unbounded{};
    for (auto& plane : unbounded.planes)
        plane.distance = 1e6F;
    const auto first = BuildOceanPatches({11.10F, 3, -29.25F}, unbounded, 8000, 0, 16);
    const auto next = BuildOceanPatches({11.11F, 3, -29.24F}, unbounded, 8000, 0, 16);
    ASSERT_FALSE(first.empty());
    ASSERT_EQ(next.size(), first.size());
    for (std::size_t i = 0; i < first.size(); ++i) {
        EXPECT_EQ(next[i].originXZ, first[i].originXZ);
        EXPECT_EQ(next[i].lodLevel, first[i].lodLevel);
        const float edge = first[i].patchSize;
        EXPECT_FLOAT_EQ(std::remainder(first[i].originXZ.x, edge), 0.0F);
        EXPECT_FLOAT_EQ(std::remainder(first[i].originXZ.y, edge), 0.0F);
    }
}

TEST(OceanQuadtree, CullingUsesWorldElevationAndWaveBounds) {
    duct::math::Frustum above{};
    for (auto& plane : above.planes)
        plane.distance = 1e6F;
    above.planes[0] = {{0, 1, 0}, -10.0F};
    using duct::render_pipeline_forward::BuildOceanPatches;
    EXPECT_TRUE(BuildOceanPatches({0, 10, 0}, above, 600, 0, 9).empty());
    EXPECT_FALSE(BuildOceanPatches({0, 10, 0}, above, 600, 0, 11).empty());
    EXPECT_FALSE(BuildOceanPatches({0, 10, 0}, above, 600, 12, 0).empty());
}
