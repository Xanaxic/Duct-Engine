#include "engine/rendering/pipelines/forward/forward_geometry_pass.h"
#include "engine/rendering/pipelines/forward/forward_material_support.h"
#include "engine/rendering/pipelines/forward/forward_pipeline_frame_state.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline_internal.h"
#include "engine/rendering/pipelines/forward/forward_runtime_controls.h"

#include "engine/camera/camera_system.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/io/vfs.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_core/frame_context.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/mock_rhi_device.h"
#include "tests/shared/rendering/preview_sample_scene.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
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

constexpr duct::render::RenderFrameSerial kForwardTestSerial{1};

[[nodiscard]] auto MakeForwardDeviceServices(duct::tests::rendering::MockDevice& device,
                                             duct::gpu_runtime::GpuRuntime& gpuRuntime,
                                             duct::resource::AssetRegistry& assets,
                                             duct::resource::ResourceRegistry& resources)
    -> duct::render_pipeline_forward::ForwardPipelineDeviceServices {
    return duct::render_pipeline_forward::ForwardPipelineDeviceServices{
        .rhiDevice = &device,
        .gpuRuntime = &gpuRuntime,
        .assetRegistry = &assets,
        .resourceRegistry = &resources,
        .primaryPresentationTarget = device.PrimaryPresentationTarget(),
    };
}

[[nodiscard]] auto
MakeForwardSceneSource(duct::ecs::World& world, duct::scene::SceneWorld& sceneWorld,
                       duct::scene::ComputeWorldTransforms& transforms,
                       duct::camera::CameraSystem& cameraSystem, duct::jobs::JobSystem& jobs,
                       duct::io::VFS& vfs, duct::resource::AssetRegistry& assets,
                       duct::resource::ResourceRegistry& resources)
    -> duct::Result<std::unique_ptr<duct::scene_renderer::RenderSceneSource>> {
    return duct::scene_renderer::RenderSceneSource::Create(
        duct::scene_renderer::RenderSceneSourceDesc{
            .world = &world,
            .sceneWorld = &sceneWorld,
            .computeWorldTransforms = &transforms,
            .cameraSystem = &cameraSystem,
            .jobSystem = &jobs,
            .vfs = &vfs,
            .assetRegistry = &assets,
            .resourceRegistry = &resources,
            .cameraMode = duct::scene_renderer::RenderSceneCameraMode::EcsWorldCamera,
        });
}

[[nodiscard]] auto CaptureForwardTestFrame(duct::scene_renderer::RenderSceneSource& source)
    -> duct::Result<void> {
    return source.Capture(duct::scene_renderer::RenderSceneCaptureRequest{
        .serial = kForwardTestSerial,
        .outputId = duct::render::RenderOutputId{"test.swapchain"},
        .frameKind = duct::render::RenderFrameKind::Scene,
        .extent = duct::render::RenderExtent2D{.width = 1280, .height = 720},
        .camera = duct::scene_renderer::EcsCameraRequest{},
    });
}

[[nodiscard]] auto
ExtractPublishedFrame(duct::render_pipeline_forward::ForwardRenderPipelineInstance& instance,
                      duct::render::ObjectMaskRequest objectMask = {}) -> duct::Result<void> {
    duct::render::FrameToken token;
    duct::render::RenderFrameSnapshot snapshot{.serial = kForwardTestSerial};
    auto begin = instance.BeginFrame(duct::render::RenderFrameBeginContext{
        .snapshot = snapshot,
        .frameToken = token,
    });
    if (begin.IsErr()) {
        return begin;
    }
    auto settings =
        instance.SetFrameSettings(duct::render_pipeline_forward::ForwardPipelineFrameSettings{
            .serial = kForwardTestSerial,
            .clearColor = duct::rhi::ClearColor{0.0F, 0.0F, 0.0F, 1.0F},
            .objectMask = std::move(objectMask),
        });
    if (settings.IsErr()) {
        (void)instance.EndFrame(duct::render::RenderFrameEndContext{
            .serial = kForwardTestSerial,
            .submitted = false,
        });
        return settings;
    }
    duct::render::FrameContext frameContext;
    auto extract = instance.Extract(duct::render::RenderExtractContext{
        .snapshot = snapshot,
        .frameContext = frameContext,
    });
    auto end = instance.EndFrame(duct::render::RenderFrameEndContext{
        .serial = kForwardTestSerial,
        .submitted = false,
    });
    if (extract.IsErr()) {
        return extract;
    }
    return end;
}

[[nodiscard]] auto CreateAllowNoEnvironmentPipeline(
    duct::render_pipeline_forward::ForwardPipelineDeviceServices device,
    const duct::shader::ShaderLibrary& library,
    const duct::scene_renderer::RenderSceneSource& sceneSource)
    -> duct::Result<std::unique_ptr<duct::render_pipeline_forward::ForwardRenderPipelineInstance>> {
    return duct::render_pipeline_forward::ForwardRenderPipelineInstance::Create(
        duct::render_pipeline_forward::ForwardRenderPipelineCreateDesc{
            .device = device,
            .shaderLibrary = library,
            .options =
                duct::render_pipeline_forward::ForwardPipelineCreateOptions{
                    .environmentPolicy =
                        duct::render_pipeline_forward::ForwardEnvironmentPolicy::AllowNoEnvironment,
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
                  duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeHash());
    registerAsset(duct::scene_renderer::kPreviewMeshAssetId,
                  duct::scene_renderer::kPreviewMeshVfsPath,
                  duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeHash());
    registerAsset(duct::scene_renderer::kPreviewTextureAssetId,
                  duct::scene_renderer::kPreviewTextureVfsPath,
                  duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeHash());
    registerAsset(duct::scene_renderer::kPreviewMaterialAssetId,
                  duct::scene_renderer::kPreviewMaterialVfsPath,
                  duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeHash());
}

TEST(ForwardRenderPipeline, ExposesStablePipelineId) {
    duct::render_pipeline_forward::ForwardRenderPipeline pipeline;
    EXPECT_EQ(pipeline.PipelineId().value, "duct.forward");
}

TEST(ForwardRenderPipeline, DrawQueuePipelineStateMatchesTransparencyContract) {
    const auto opaque = duct::render_pipeline_forward::MakeForwardDrawQueuePipelineState(
        duct::scene_renderer::RenderQueue::Opaque, duct::rhi::Format::D32_SFloat);
    ASSERT_TRUE(opaque.IsOk()) << opaque.GetError().Message();
    EXPECT_TRUE(opaque.Unwrap().depthStencil.depthTestEnable);
    EXPECT_TRUE(opaque.Unwrap().depthStencil.depthWriteEnable);
    EXPECT_FALSE(opaque.Unwrap().colorBlend.blendEnable);

    const auto alphaTest = duct::render_pipeline_forward::MakeForwardDrawQueuePipelineState(
        duct::scene_renderer::RenderQueue::AlphaTest, duct::rhi::Format::D32_SFloat);
    ASSERT_TRUE(alphaTest.IsOk()) << alphaTest.GetError().Message();
    EXPECT_TRUE(alphaTest.Unwrap().depthStencil.depthTestEnable);
    EXPECT_TRUE(alphaTest.Unwrap().depthStencil.depthWriteEnable);
    EXPECT_FALSE(alphaTest.Unwrap().colorBlend.blendEnable);

    const auto transparent = duct::render_pipeline_forward::MakeForwardDrawQueuePipelineState(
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

    const auto order = duct::render_pipeline_forward::SortForwardTransparentRenderItems(
        items, duct::math::float4x4::Identity());

    ASSERT_TRUE(order.IsOk()) << order.GetError().Message();
    ASSERT_EQ(order.Unwrap().size(), 3U);
    EXPECT_EQ(order.Unwrap()[0], 1U);
    EXPECT_EQ(order.Unwrap()[1], 2U);
    EXPECT_EQ(order.Unwrap()[2], 0U);
}

TEST(ForwardRenderPipeline, RejectsCreateWithoutForwardAssemblyServices) {
    duct::render_pipeline_forward::ForwardRenderPipeline pipeline;
    duct::render::RenderPipelineCreateContext context{
        .pipelineId = duct::render_pipeline_forward::kForwardRenderPipelineId,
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
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();

    auto sourceResult = MakeForwardSceneSource(world, sceneWorld, transforms, cameraSystem, jobs,
                                               vfs, assets, resources);
    ASSERT_TRUE(sourceResult.IsOk()) << std::string(sourceResult.GetError().Message());
    auto sceneSource = std::move(sourceResult).Unwrap();
    duct::render_pipeline_forward::ForwardRenderPipelineAssemblyServices services{
        duct::render_pipeline_forward::ForwardRenderPipelineCreateDesc{
            .device = MakeForwardDeviceServices(device, gpuRuntime, assets, resources),
            .shaderLibrary = library,
            .options = {},
            .sceneSource = sceneSource.get(),
        }};
    duct::render_pipeline_forward::ForwardRenderPipeline pipeline;

    auto instance = pipeline.CreateInstance(duct::render::RenderPipelineCreateContext{
        .pipelineId = duct::render_pipeline_forward::kForwardRenderPipelineId,
        .capabilities = {},
        .assemblyServices = &services,
    });

    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetError().Message());
    auto pipelineInstance = std::move(instance).Unwrap();
    EXPECT_NE(dynamic_cast<duct::render_pipeline_forward::ForwardRuntimeControls*>(
                  pipelineInstance.get()),
              nullptr);
    dynamic_cast<duct::render_pipeline_forward::ForwardRuntimeControls&>(*pipelineInstance)
        .Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(ForwardRenderPipeline, PreparedGeometryPublishedOnlyAfterSuccessfulExtract) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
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
    duct::render_pipeline_forward::ForwardPipelineFrameStateMachine state;

    EXPECT_TRUE(state.BeginFrame().IsOk());
    EXPECT_TRUE(state.BeginExtract().IsOk());
    EXPECT_TRUE(state.CompleteExtract().IsOk());
    EXPECT_TRUE(state.BeginBuildGraph().IsOk());
    EXPECT_TRUE(state.CompleteBuildGraph().IsOk());
    EXPECT_TRUE(state.EndFrame(true).IsOk());
    EXPECT_EQ(state.State(), duct::render_pipeline_forward::ForwardPipelineFrameState::Ready);
}

TEST(ForwardPipelineFrameStateMachine, RejectsIllegalOrderAndShutdownUse) {
    duct::render_pipeline_forward::ForwardPipelineFrameStateMachine state;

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
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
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
    auto tick = ExtractPublishedFrame(*instance.Unwrap());
    ASSERT_TRUE(tick.IsOk()) << tick.GetError().Message();
    EXPECT_GT(instance.Unwrap()->GetFrameDiagnostics().preparedGeometryCount, 0U);

    const auto& diagnostics = instance.Unwrap()->GetFrameDiagnostics();
    EXPECT_GE(diagnostics.extraction.generatedRenderItemCount, 1U);
    EXPECT_EQ(diagnostics.extraction.hardResourceErrorCount, 0U);
    EXPECT_EQ(diagnostics.hardGpuErrorCount, 0U);
    EXPECT_GE(diagnostics.materialEntryCount, 1U);
    EXPECT_GT(diagnostics.materialResidentBytes, 0U);

    instance.Unwrap()->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(ForwardRenderPipeline, UploadFailureDoesNotPublishPreparedGeometry) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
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
    auto firstTick = ExtractPublishedFrame(*instance.Unwrap());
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
            .RegisterAsset(
                textureAssetId, "/textures/upload_fail_albedo",
                duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeHash())
            .IsOk());
    duct::resource::MaterialTextureSlots slots;
    slots.albedoMap.assetId = textureAssetId;
    duct::resource::MaterialResource material(duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f,
                                              0.5f, 1.0f, duct::math::float3{0.0f, 0.0f, 0.0f},
                                              slots);
    ASSERT_TRUE(resources
                    .RegisterLoaded<duct::resource::MaterialResource>("/materials/upload_fail",
                                                                      std::move(material))
                    .IsOk());
    ASSERT_TRUE(
        assets
            .RegisterAsset(
                materialAssetId, "/materials/upload_fail",
                duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeHash())
            .IsOk());

    auto entity = sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    auto& meshRenderer =
        world.AddComponent<duct::scene::MeshRenderer>(entity.Unwrap()).Unwrap().get();
    meshRenderer.visible = true;
    meshRenderer.meshRef.assetId = duct::scene_renderer::kPreviewMeshAssetId;
    meshRenderer.materialRef.assetId = materialAssetId;

    device.SetFailNextCreateTexture(true);
    auto recapture = CaptureForwardTestFrame(*sceneSource);
    ASSERT_TRUE(recapture.IsOk()) << recapture.GetError().Message();
    auto failedTick = ExtractPublishedFrame(*instance.Unwrap());
    ASSERT_TRUE(failedTick.IsErr());
    EXPECT_EQ(instance.Unwrap()->GetFrameDiagnostics().preparedGeometryCount, 0U);
    EXPECT_GE(instance.Unwrap()->GetFrameDiagnostics().hardGpuErrorCount, 1U);

    instance.Unwrap()->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(ForwardRenderPipeline, RejectsDoubleSidedAfterResidentMaterialsExist) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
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
    auto firstTick = ExtractPublishedFrame(*instance.Unwrap());
    ASSERT_TRUE(firstTick.IsOk()) << firstTick.GetError().Message();
    EXPECT_GE(instance.Unwrap()->GetFrameDiagnostics().materialEntryCount, 1U);

    const auto materialAssetId = duct::core::AssetId{0x5555555555555555ULL, 0x6666666666666666ULL};
    duct::resource::MaterialResource doubleSided(duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f,
                                                 0.5f, 1.0f, duct::math::float3{0.0f, 0.0f, 0.0f},
                                                 {}, duct::resource::MaterialAlphaMode::Opaque,
                                                 0.5f, true);
    ASSERT_TRUE(duct::resource::ValidateMaterial(doubleSided).IsOk());
    ASSERT_TRUE(
        duct::render_pipeline_forward::ValidateForwardStandardPBRMaterial(doubleSided).IsErr());
    ASSERT_TRUE(resources
                    .RegisterLoaded<duct::resource::MaterialResource>("/materials/double_sided",
                                                                      std::move(doubleSided))
                    .IsOk());
    ASSERT_TRUE(
        assets
            .RegisterAsset(
                materialAssetId, "/materials/double_sided",
                duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeHash())
            .IsOk());

    auto entity = sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    auto& meshRenderer =
        world.AddComponent<duct::scene::MeshRenderer>(entity.Unwrap()).Unwrap().get();
    meshRenderer.visible = true;
    meshRenderer.meshRef.assetId = duct::scene_renderer::kPreviewMeshAssetId;
    meshRenderer.materialRef.assetId = materialAssetId;

    auto recapture = CaptureForwardTestFrame(*sceneSource);
    ASSERT_TRUE(recapture.IsOk()) << recapture.GetError().Message();
    auto failedTick = ExtractPublishedFrame(*instance.Unwrap());
    ASSERT_TRUE(failedTick.IsErr());
    EXPECT_EQ(instance.Unwrap()->GetFrameDiagnostics().preparedGeometryCount, 0U);
    EXPECT_GE(instance.Unwrap()->GetFrameDiagnostics().hardGpuErrorCount, 1U);

    instance.Unwrap()->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(ForwardRenderPipeline, DomainOwnerCreateFailureAllowsSubsequentCreate) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();

    auto sourceResult = MakeForwardSceneSource(world, sceneWorld, transforms, cameraSystem, jobs,
                                               vfs, assets, resources);
    ASSERT_TRUE(sourceResult.IsOk()) << std::string(sourceResult.GetError().Message());
    auto sceneSource = std::move(sourceResult).Unwrap();
    const auto deviceServices = MakeForwardDeviceServices(device, gpuRuntime, assets, resources);

    device.SetFailNextCreateBuffer(true);
    auto failed = CreateAllowNoEnvironmentPipeline(deviceServices, library, *sceneSource);
    ASSERT_TRUE(failed.IsErr());

    device.SetFailNextCreateBuffer(false);
    auto created = CreateAllowNoEnvironmentPipeline(deviceServices, library, *sceneSource);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    created.Unwrap()->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(ForwardRenderPipeline, ObjectMaskRequestIsCopiedBeforeExtract) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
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
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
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
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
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

    auto unsafe = duct::render::RenderFrameLifecycle::Create(duct::render::RenderFrameLifecycleDesc{
        .framesInFlight = {.maxFramesInFlight = 2, .cpuSubmitLead = 2},
    });
    ASSERT_TRUE(unsafe.IsOk());
    auto rejected = instance.Unwrap()->BindFrameLifecycle(unsafe.Unwrap());
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), duct::ErrorCode::InvalidData);
    auto safe = duct::render::RenderFrameLifecycle::Create(duct::render::RenderFrameLifecycleDesc{
        .framesInFlight = {.maxFramesInFlight = 2, .cpuSubmitLead = 1},
    });
    ASSERT_TRUE(safe.IsOk());
    EXPECT_TRUE(instance.Unwrap()->BindFrameLifecycle(safe.Unwrap()).IsOk());
    instance.Unwrap()->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}
