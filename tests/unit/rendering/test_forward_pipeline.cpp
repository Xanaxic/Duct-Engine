#include "engine/rendering/pipelines/forward/forward_pipeline_frame_state.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline_internal.h"

#include "engine/camera/camera_system.h"
#include "engine/core/io/vfs.h"
#include "engine/core/math/quat.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>

#ifndef DUCT_SHADER_PACKAGE_ROOT
#define DUCT_SHADER_PACKAGE_ROOT "../../../../shaders"
#endif

#ifndef DUCT_ENGINE_RESOURCE_DIR
#define DUCT_ENGINE_RESOURCE_DIR "resources/engine"
#endif

namespace {

[[nodiscard]] auto TestWindow() noexcept -> duct::platform::Window* {
    return reinterpret_cast<duct::platform::Window*>(static_cast<std::uintptr_t>(1U));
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

    duct::render_pipeline_forward::ForwardSceneRuntimeContext runtime{
        .window = TestWindow(),
        .rhiDevice = &device,
        .primaryPresentationTarget = device.PrimaryPresentationTarget(),
        .gpuRuntime = &gpuRuntime,
        .vfs = &vfs,
        .assetRegistry = &assets,
        .resourceRegistry = &resources,
        .world = &world,
        .sceneWorld = &sceneWorld,
        .computeWorldTransforms = &transforms,
        .cameraSystem = &cameraSystem,
        .jobSystem = &jobs,
    };
    duct::render_pipeline_forward::ForwardRenderPipelineAssemblyServices services{
        duct::render_pipeline_forward::ForwardRenderPipelineCreateDesc{
            .runtime = runtime,
            .shaderLibrary = library,
            .options = {},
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

TEST(ForwardRenderPipeline, OverlayMeshDrawsPublishOnlyAfterSuccessfulExtract) {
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

    duct::render_pipeline_forward::ForwardSceneRuntimeContext runtime{
        .window = TestWindow(),
        .rhiDevice = &device,
        .primaryPresentationTarget = device.PrimaryPresentationTarget(),
        .gpuRuntime = &gpuRuntime,
        .vfs = &vfs,
        .assetRegistry = &assets,
        .resourceRegistry = &resources,
        .world = &world,
        .sceneWorld = &sceneWorld,
        .computeWorldTransforms = &transforms,
        .cameraSystem = &cameraSystem,
        .jobSystem = &jobs,
    };
    auto backend = duct::render_pipeline_forward::TraditionalGeometryBackend::Create(
        runtime, library,
        duct::render_pipeline_forward::ForwardPipelineCreateOptions{
            .bootstrapSampleScene = true,
            .environmentPolicy =
                duct::render_pipeline_forward::ForwardEnvironmentPolicy::AllowNoEnvironment,
        });
    ASSERT_TRUE(backend.IsOk()) << backend.GetError().Message();

    auto firstExtract = backend.Unwrap()->Tick(runtime);
    ASSERT_TRUE(firstExtract.IsOk()) << firstExtract.GetError().Message();
    EXPECT_FALSE(backend.Unwrap()->GetOverlayMeshDraws().empty());

    runtime.window = nullptr;
    auto failedExtract = backend.Unwrap()->Tick(runtime);
    ASSERT_TRUE(failedExtract.IsErr());
    EXPECT_TRUE(backend.Unwrap()->GetOverlayMeshDraws().empty());

    backend.Unwrap()->Shutdown(runtime);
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

} // namespace
