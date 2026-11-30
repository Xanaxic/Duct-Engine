#include "engine/rendering/render_runtime/render_runtime_instance.h"

#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/vfs.h"
#include "engine/core/math/constants.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/mat4.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_graph_semantics.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/render_core/render_setup.h"
#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"
#include "tests/shared/irradiance_volume_fixture.h"

#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/scene_renderer/render_scene_frame.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/scene/transform_dirty.h"
#include "tests/shared/rendering/mock_rhi_device.h"
#include "tests/shared/rendering/preview_sample_scene.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#ifndef DUCT_SHADER_PACKAGE_ROOT
#define DUCT_SHADER_PACKAGE_ROOT "../../../../shaders"
#endif

#ifndef DUCT_ENGINE_RESOURCE_DIR
#define DUCT_ENGINE_RESOURCE_DIR "resources/engine"
#endif

#include "render_runtime_fixture.h"

namespace duct::tests::rendering::runtime_fixture {

[[nodiscard]] auto MakeOutputSet() -> duct::render::OutputSetDesc {
    duct::render::OutputSetDesc outputSet;
    outputSet.outputs.push_back(duct::render::OutputDesc{
        .outputId = duct::render::OutputId{"test.swapchain"},
        .surfaceId = duct::render::SurfaceId{"test.surface"},
        .kind = duct::render::OutputKind::Swapchain,
        .format = duct::rhi::Format::B8G8R8A8_UNorm,
        .extent = duct::render::Extent2D{.width = 1280, .height = 720},
        .extentPolicy = duct::render::ViewportExtentPolicy::SameFrameLayoutResolved,
    });
    return outputSet;
}

[[nodiscard]] auto CreateForwardPipelineRegistration()
    -> duct::Result<RuntimePipelineRegistration> {
    RuntimePipelineRegistration registration;
    auto forwardProvider = duct::render_pipeline_forward_runtime::CreateForwardRuntimeProvider();
    auto registerResult = registration.registry.Register(std::move(forwardProvider));
    if (registerResult.IsErr()) {
        return duct::PropagateError(std::move(registerResult).TakeError(),
                                    "forward runtime provider registration failed");
    }
    return duct::Result<RuntimePipelineRegistration>::Ok(std::move(registration));
}

void SelectForwardPipeline(duct::render_runtime::CreateDesc& desc,
                           const RuntimePipelineRegistration& registration) {
    desc.pipelineId = duct::render_pipeline_forward::kRenderPipelineId;
    desc.pipelineRegistry = &registration.registry;
}

void MountEnvironmentTestResources(duct::io::VFS& vfs,
                                   duct::resource::AssetRegistry& assetRegistry) {
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/engine";
    mountDesc.physicalRoot = DUCT_ENGINE_RESOURCE_DIR;
    mountDesc.priority = 200;
    auto mount = vfs.Mount(mountDesc);
    ASSERT_TRUE(mount.IsOk()) << mount.GetError().Message();

    auto registerBrdf = assetRegistry.RegisterAsset(
        duct::scene_renderer::kBrdfLutAssetId, duct::scene_renderer::kBrdfLutVfsPath,
        duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash());
    ASSERT_TRUE(registerBrdf.IsOk()) << registerBrdf.GetError().Message();

    auto registerEnvironment = assetRegistry.RegisterAsset(
        duct::scene_renderer::kDefaultEnvironmentAssetId,
        duct::scene_renderer::kDefaultEnvironmentVfsPath,
        duct::resource::Traits<duct::resource::EnvironmentResource>::GetTypeHash());
    ASSERT_TRUE(registerEnvironment.IsOk()) << registerEnvironment.GetError().Message();
}

void MountPreviewSampleAssets(duct::io::VFS& vfs, duct::resource::AssetRegistry& assetRegistry) {
    MountEnvironmentTestResources(vfs, assetRegistry);
    auto registerMesh = assetRegistry.RegisterAsset(
        duct::scene_renderer::kPreviewMeshAssetId, duct::scene_renderer::kPreviewMeshVfsPath,
        duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash());
    ASSERT_TRUE(registerMesh.IsOk()) << registerMesh.GetError().Message();
    auto registerTexture = assetRegistry.RegisterAsset(
        duct::scene_renderer::kPreviewTextureAssetId, duct::scene_renderer::kPreviewTextureVfsPath,
        duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash());
    ASSERT_TRUE(registerTexture.IsOk()) << registerTexture.GetError().Message();
    auto registerMaterial = assetRegistry.RegisterAsset(
        duct::scene_renderer::kPreviewMaterialAssetId,
        duct::scene_renderer::kPreviewMaterialVfsPath,
        duct::resource::Traits<duct::resource::MaterialResource>::GetTypeHash());
    ASSERT_TRUE(registerMaterial.IsOk()) << registerMaterial.GetError().Message();
}

[[nodiscard]] auto MakeActiveCameraView() -> duct::scene::CameraView {
    duct::scene::CameraView view;
    view.hasActiveCamera = true;
    view.viewMatrix = duct::math::float4x4::Identity();
    view.projectionMatrix = duct::math::float4x4::Identity();
    view.viewProjectionMatrix = duct::math::float4x4::Identity();
    return view;
}

[[nodiscard]] auto MakeEcsViewRequest(std::uint32_t width, std::uint32_t height)
    -> duct::render_runtime::ViewRequest {
    return duct::render_runtime::ViewRequest{
        .outputId = duct::render::OutputId{"test.swapchain"},
        .frameKind = duct::render::FrameKind::Scene,
        .camera = duct::render_runtime::ViewEcsCamera{},
        .extent = duct::render::Extent2D{.width = width, .height = height},
        .clearColor = duct::rhi::ClearColor{0.0F, 0.0F, 0.0F, 1.0F},
        .environmentFallback = std::nullopt,
        .objectMask = {},
    };
}

[[nodiscard]] auto MakeExternalViewRequest(duct::scene::CameraView view, std::uint32_t width,
                                           std::uint32_t height)
    -> duct::render_runtime::ViewRequest {
    auto request = MakeEcsViewRequest(width, height);
    request.camera = duct::render_runtime::ViewExternalCamera{.view = std::move(view)};
    return request;
}

[[nodiscard]] auto MakePreviewEnvironmentFallback() -> duct::render_runtime::EnvironmentOverride {
    return duct::render_runtime::EnvironmentOverride{
        .environmentAssetId = duct::scene_renderer::kDefaultEnvironmentAssetId,
        .drawSkybox = false,
    };
}

[[nodiscard]] auto MakePreviewClearColor() -> duct::rhi::ClearColor {
    return duct::rhi::ClearColor{0.045F, 0.048F, 0.052F, 1.0F};
}

[[nodiscard]] auto FindPassIndexByName(const duct::frame_graph::CompilePlan& plan,
                                       std::string_view name) -> std::uint32_t {
    for (const auto passIndex : plan.execution.passes) {
        if (passIndex < plan.passes.size() && plan.passes[passIndex].name == name) {
            return passIndex;
        }
    }
    return duct::frame_graph::kInvalidPassIndex;
}

[[nodiscard]] auto CountPassesByName(const duct::frame_graph::CompilePlan& plan,
                                     std::string_view name) -> std::size_t {
    std::size_t count = 0;
    for (const auto& pass : plan.passes) {
        if (pass.name == name) {
            ++count;
        }
    }
    return count;
}

[[nodiscard]] auto SceneRuntimeHarness::CreateRuntime(bool mountEnvironment,
                                                      duct::render::IFrameRetirementWaiter* waiter,
                                                      duct::render_runtime::ViewportOutput output)
    -> bool {
    device.EnableIndexedMaterials();
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    if (mountEnvironment) {
        MountEnvironmentTestResources(vfs, assets);
    }
    if (!jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk()) {
        ADD_FAILURE() << "JobSystem initialize failed";
        return false;
    }
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    if (!runtimeResult.IsOk()) {
        ADD_FAILURE() << runtimeResult.GetError().Message();
        return false;
    }
    gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    if (!shaderLibrary.IsOk()) {
        ADD_FAILURE() << std::string(shaderLibrary.GetError().Message());
        return false;
    }
    library = std::move(shaderLibrary).Unwrap();
    auto pipelineRegistration = CreateForwardPipelineRegistration();
    if (!pipelineRegistration.IsOk()) {
        ADD_FAILURE() << std::string(pipelineRegistration.GetError().Message());
        return false;
    }
    pipelines = std::move(pipelineRegistration).Unwrap();
    duct::render_runtime::CreateDesc desc{.shaderLibrary = *library};
    SelectForwardPipeline(desc, pipelines);
    desc.context.rhiDevice = &device;
    desc.context.primaryPresentationTarget = device.PrimaryPresentationTarget();
    desc.context.gpuRuntime = &*gpuRuntime;
    desc.context.vfs = &vfs;
    desc.context.assetRegistry = &assets;
    desc.context.resourceRegistry = &resources;
    desc.context.world = &world;
    desc.context.sceneWorld = &sceneWorld;
    desc.context.computeWorldTransforms = &transforms;
    desc.context.cameraSystem = &cameraSystem;
    desc.context.jobSystem = &jobs;
    desc.options.output = output;
    desc.options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
    auto instance = duct::render_runtime::Instance::Create(std::move(desc));
    if (!instance.IsOk()) {
        ADD_FAILURE() << std::string(instance.GetError().Message());
        return false;
    }
    runtime = std::move(instance).Unwrap();
    auto createdLifecycle = duct::render::FrameLifecycle::Create(duct::render::FrameLifecycleDesc{
        .framesInFlight =
            duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kTestRenderOwner,
        .retirementWaiter = waiter,
    });
    if (!createdLifecycle.IsOk()) {
        ADD_FAILURE() << std::string(createdLifecycle.GetError().Message());
        return false;
    }
    lifecycle = std::move(createdLifecycle).Unwrap();
    auto bind = runtime->BindFrameLifecycle(*lifecycle);
    if (!bind.IsOk()) {
        ADD_FAILURE() << bind.GetError().Message();
        return false;
    }
    return true;
}

[[nodiscard]] auto SceneRuntimeHarness::CreateRuntimeFromRegistry(
    duct::render_runtime::PipelineRegistry& registry, duct::render::PipelineId pipelineId,
    bool mountEnvironment, duct::render::CapabilityReport capabilities) -> bool {
    if (pipelineId == duct::render_pipeline_forward::kRenderPipelineId)
        device.EnableIndexedMaterials();
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    if (mountEnvironment) {
        MountEnvironmentTestResources(vfs, assets);
    }
    if (!jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk()) {
        ADD_FAILURE() << "JobSystem initialize failed";
        return false;
    }
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    if (!runtimeResult.IsOk()) {
        ADD_FAILURE() << runtimeResult.GetError().Message();
        return false;
    }
    gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    if (!shaderLibrary.IsOk()) {
        ADD_FAILURE() << std::string(shaderLibrary.GetError().Message());
        return false;
    }
    library = std::move(shaderLibrary).Unwrap();
    duct::render_runtime::CreateDesc desc{.shaderLibrary = *library};
    desc.pipelineId = std::move(pipelineId);
    desc.pipelineRegistry = &registry;
    desc.capabilities = std::move(capabilities);
    desc.context.rhiDevice = &device;
    desc.context.primaryPresentationTarget = device.PrimaryPresentationTarget();
    desc.context.gpuRuntime = &*gpuRuntime;
    desc.context.vfs = &vfs;
    desc.context.assetRegistry = &assets;
    desc.context.resourceRegistry = &resources;
    desc.context.world = &world;
    desc.context.sceneWorld = &sceneWorld;
    desc.context.computeWorldTransforms = &transforms;
    desc.context.cameraSystem = &cameraSystem;
    desc.context.jobSystem = &jobs;
    desc.options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
    auto instance = duct::render_runtime::Instance::Create(std::move(desc));
    if (!instance.IsOk()) {
        ADD_FAILURE() << std::string(instance.GetError().Message());
        return false;
    }
    runtime = std::move(instance).Unwrap();
    auto createdLifecycle = duct::render::FrameLifecycle::Create(duct::render::FrameLifecycleDesc{
        .framesInFlight =
            duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kTestRenderOwner,
    });
    if (!createdLifecycle.IsOk()) {
        ADD_FAILURE() << std::string(createdLifecycle.GetError().Message());
        return false;
    }
    lifecycle = std::move(createdLifecycle).Unwrap();
    auto bind = runtime->BindFrameLifecycle(*lifecycle);
    if (!bind.IsOk()) {
        ADD_FAILURE() << bind.GetError().Message();
        return false;
    }
    return true;
}

[[nodiscard]] auto SceneRuntimeHarness::BeginSceneFrame(duct::render::OutputSetDesc outputSet)
    -> duct::Result<std::pair<duct::render::FrameToken, duct::render::FrameSnapshot>> {
    auto token = lifecycle->BeginFrame(duct::render::FrameBeginDesc{
        .kind = duct::render::FrameKind::Scene,
        .ownerToken = kTestRenderOwner,
        .outputSet = outputSet,
    });
    if (token.IsErr()) {
        return duct::Result<std::pair<duct::render::FrameToken, duct::render::FrameSnapshot>>::Err(
            std::move(token).TakeError());
    }
    auto frameToken = std::move(token).Unwrap();
    auto serial = frameToken.GetFrameSerial();
    if (serial.IsErr()) {
        return duct::Result<std::pair<duct::render::FrameToken, duct::render::FrameSnapshot>>::Err(
            std::move(serial).TakeError());
    }
    auto snapshotResult = duct::render::CreateFrameSnapshot(duct::render::FrameKind::Scene,
                                                            serial.Unwrap(), outputSet, 0.0, 0.0);
    if (snapshotResult.IsErr()) {
        return duct::Result<std::pair<duct::render::FrameToken, duct::render::FrameSnapshot>>::Err(
            std::move(snapshotResult).TakeError());
    }
    return duct::Result<std::pair<duct::render::FrameToken, duct::render::FrameSnapshot>>::Ok(
        std::make_pair(std::move(frameToken), std::move(snapshotResult).Unwrap()));
}

auto SceneRuntimeHarness::SubmitRecordedFrame(duct::render::FrameToken& token,
                                              duct::rhi::FrameResourceContext frame)
    -> duct::Result<duct::rhi::GpuProgressValue> {
    DUCT_TRY_ASSIGN(const auto serial, token.GetFrameSerial());
    DUCT_TRY(lifecycle->AcquireOutputs(token));
    DUCT_TRY(lifecycle->BeginGraphBuild(token));
    DUCT_TRY(lifecycle->PrepareSubmission(token));
    const duct::rhi::GpuRetirementToken submitted{
        .progress = {device.GetLastSubmittedGpuProgress().value + 1}, .frameSerial = serial.value};
    device.MarkSubmittedGpuProgressForTest(submitted.progress);
    DUCT_TRY(runtime->SubmitPhysicalizedFrame(frame, submitted));
    DUCT_TRY(lifecycle->ConfirmGpuSubmission(serial));
    DUCT_TRY(runtime->EndFrame(serial, true));
    DUCT_TRY(lifecycle->Present());
    DUCT_TRY(lifecycle->RetireFrame(serial));
    DUCT_TRY(lifecycle->MarkGpuFenceRetired(serial));
    return duct::Result<duct::rhi::GpuProgressValue>::Ok(submitted.progress);
}

void SceneRuntimeHarness::Shutdown() {
    if (runtime) {
        runtime->Shutdown();
    }
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

[[nodiscard]] auto MakeViewOutputs(const std::vector<duct::render_runtime::ViewRequest>& views)
    -> duct::render::OutputSetDesc {
    duct::render::OutputSetDesc outputs;
    for (const auto& view : views) {
        outputs.outputs.push_back({.outputId = view.outputId,
                                   .kind = duct::render::OutputKind::ViewportTexture,
                                   .format = duct::rhi::Format::R8G8B8A8_UNorm,
                                   .extent = view.extent});
    }
    return outputs;
}

[[nodiscard]] auto MakeOppositeViews() -> std::vector<duct::render_runtime::ViewRequest> {
    std::vector<duct::render_runtime::ViewRequest> views;
    for (const auto direction : {-1.0F, 1.0F}) {
        const auto extent =
            direction < 0.0F ? duct::render::Extent2D{64, 48} : duct::render::Extent2D{40, 60};
        auto camera = MakeActiveCameraView();
        camera.viewMatrix =
            duct::math::float4x4::TryLookAt({}, {0.0F, 0.0F, direction}, {0.0F, 1.0F, 0.0F})
                .Unwrap();
        camera.projectionMatrix =
            duct::math::float4x4::TryPerspective(duct::math::kPi / 2.0F,
                                                 static_cast<float>(extent.width) / extent.height,
                                                 0.1F, 100.0F)
                .Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        auto request = MakeExternalViewRequest(camera, extent.width, extent.height);
        request.outputId = {direction < 0.0F ? "test.front" : "test.back"};
        views.push_back(request);
    }
    return views;
}

} // namespace duct::tests::rendering::runtime_fixture
