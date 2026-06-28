#include "engine/rendering/render_runtime/render_runtime_instance.h"

#include "engine/camera/camera_system.h"
#include "engine/core/io/vfs.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#ifndef DUCT_SHADER_PACKAGE_ROOT
#define DUCT_SHADER_PACKAGE_ROOT "../../../../shaders"
#endif

namespace {

constexpr duct::render::OwnerThreadToken kTestRenderOwner{1};

[[nodiscard]] auto TestWindow() noexcept -> duct::platform::Window* {
    return reinterpret_cast<duct::platform::Window*>(static_cast<std::uintptr_t>(1U));
}

[[nodiscard]] auto MakeOutputSet() -> duct::render::RenderOutputSetDesc {
    duct::render::RenderOutputSetDesc outputSet;
    outputSet.outputs.push_back(duct::render::RenderOutputDesc{
        .outputId = duct::render::RenderOutputId{"test.swapchain"},
        .surfaceId = duct::render::RenderSurfaceId{"test.surface"},
        .kind = duct::render::RenderOutputKind::Swapchain,
        .format = duct::rhi::Format::B8G8R8A8_UNorm,
        .extent = duct::render::RenderExtent2D{.width = 1280, .height = 720},
        .extentPolicy = duct::render::RenderViewportExtentPolicy::SameFrameLayoutResolved,
    });
    return outputSet;
}

TEST(RenderRuntimeInstance, DefaultsDoNotBootstrapSampleScene) {
    duct::tests::rendering::MockDevice device;
    device.SetSwapchain(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto bridge = duct::gpu::GPUResourceBridge::Create(device);
    ASSERT_TRUE(bridge.IsOk());
    auto gpuBridge = std::move(bridge).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetMessage());
    auto library = std::move(shaderLibrary).Unwrap();

    duct::render_runtime::RenderRuntimeCreateDesc desc;
    desc.context.window = TestWindow();
    desc.context.rhiDevice = &device;
    desc.context.gpuBridge = gpuBridge.get();
    desc.context.vfs = &vfs;
    desc.context.assetRegistry = &assets;
    desc.context.resourceRegistry = &resources;
    desc.context.world = &world;
    desc.context.sceneWorld = &sceneWorld;
    desc.context.computeWorldTransforms = &transforms;
    desc.context.cameraSystem = &cameraSystem;
    desc.context.jobSystem = &jobs;
    desc.shaderLibrary = &library;

    auto instance = duct::render_runtime::RenderRuntimeInstance::Create(std::move(desc));

    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetMessage());
    EXPECT_EQ(world.GetEntityCount(), 0U);
    instance.Unwrap()->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, RequireActiveEnvironmentRejectsMissingEnvironmentOnExtract) {
    duct::tests::rendering::MockDevice device;
    device.SetSwapchain(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto bridge = duct::gpu::GPUResourceBridge::Create(device);
    ASSERT_TRUE(bridge.IsOk());
    auto gpuBridge = std::move(bridge).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetMessage());
    auto library = std::move(shaderLibrary).Unwrap();

    duct::render_runtime::RenderRuntimeCreateDesc desc;
    desc.context.window = TestWindow();
    desc.context.rhiDevice = &device;
    desc.context.gpuBridge = gpuBridge.get();
    desc.context.vfs = &vfs;
    desc.context.assetRegistry = &assets;
    desc.context.resourceRegistry = &resources;
    desc.context.world = &world;
    desc.context.sceneWorld = &sceneWorld;
    desc.context.computeWorldTransforms = &transforms;
    desc.context.cameraSystem = &cameraSystem;
    desc.context.jobSystem = &jobs;
    desc.shaderLibrary = &library;
    auto instance = duct::render_runtime::RenderRuntimeInstance::Create(std::move(desc));
    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetMessage());
    auto runtime = std::move(instance).Unwrap();

    auto lifecycle = duct::render::RenderFrameLifecycle::Create(duct::render::RenderFrameLifecycleDesc{
        .framesInFlight =
            duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kTestRenderOwner,
    });
    ASSERT_TRUE(lifecycle.IsOk()) << std::string(lifecycle.GetMessage());
    auto frameLifecycle = std::move(lifecycle).Unwrap();
    auto outputSet = MakeOutputSet();
    auto token = frameLifecycle.BeginFrame(duct::render::RenderFrameBeginDesc{
        .kind = duct::render::RenderFrameKind::Scene,
        .ownerToken = kTestRenderOwner,
        .outputSet = outputSet,
    });
    ASSERT_TRUE(token.IsOk()) << std::string(token.GetMessage());
    auto frameToken = std::move(token).Unwrap();
    auto serial = frameToken.GetFrameSerial();
    ASSERT_TRUE(serial.IsOk()) << std::string(serial.GetMessage());
    auto snapshotResult = duct::render::CreateRenderFrameSnapshot(
        duct::render::RenderFrameKind::Scene, serial.Unwrap(), outputSet, 0.0, 0.0);
    ASSERT_TRUE(snapshotResult.IsOk()) << std::string(snapshotResult.GetMessage());
    const auto& snapshot = snapshotResult.Unwrap();
    duct::render::FrameContext frameContext;

    ASSERT_TRUE(runtime->BeginFrame(snapshot, frameToken).IsOk());
    auto extract = runtime->Extract(snapshot, frameContext);

    ASSERT_TRUE(extract.IsErr());
    EXPECT_EQ(extract.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(extract.GetMessage()).find("requires an active EnvironmentComponent"),
              std::string::npos);
    EXPECT_TRUE(runtime->EndFrame(serial.Unwrap(), false).IsOk());
    runtime->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, AllowNoEnvironmentRecordsPolicyDiagnostic) {
    duct::tests::rendering::MockDevice device;
    device.SetSwapchain(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto bridge = duct::gpu::GPUResourceBridge::Create(device);
    ASSERT_TRUE(bridge.IsOk());
    auto gpuBridge = std::move(bridge).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetMessage());
    auto library = std::move(shaderLibrary).Unwrap();

    duct::render_runtime::RenderRuntimeCreateDesc desc;
    desc.context.window = TestWindow();
    desc.context.rhiDevice = &device;
    desc.context.gpuBridge = gpuBridge.get();
    desc.context.vfs = &vfs;
    desc.context.assetRegistry = &assets;
    desc.context.resourceRegistry = &resources;
    desc.context.world = &world;
    desc.context.sceneWorld = &sceneWorld;
    desc.context.computeWorldTransforms = &transforms;
    desc.context.cameraSystem = &cameraSystem;
    desc.context.jobSystem = &jobs;
    desc.shaderLibrary = &library;
    desc.options.environmentPolicy =
        duct::render_runtime::RuntimeEnvironmentPolicy::AllowNoEnvironment;
    auto instance = duct::render_runtime::RenderRuntimeInstance::Create(std::move(desc));
    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetMessage());
    auto runtime = std::move(instance).Unwrap();

    auto lifecycle = duct::render::RenderFrameLifecycle::Create(duct::render::RenderFrameLifecycleDesc{
        .framesInFlight =
            duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kTestRenderOwner,
    });
    ASSERT_TRUE(lifecycle.IsOk()) << std::string(lifecycle.GetMessage());
    auto frameLifecycle = std::move(lifecycle).Unwrap();
    auto outputSet = MakeOutputSet();
    auto token = frameLifecycle.BeginFrame(duct::render::RenderFrameBeginDesc{
        .kind = duct::render::RenderFrameKind::Scene,
        .ownerToken = kTestRenderOwner,
        .outputSet = outputSet,
    });
    ASSERT_TRUE(token.IsOk()) << std::string(token.GetMessage());
    auto frameToken = std::move(token).Unwrap();
    auto serial = frameToken.GetFrameSerial();
    ASSERT_TRUE(serial.IsOk()) << std::string(serial.GetMessage());
    auto snapshotResult = duct::render::CreateRenderFrameSnapshot(
        duct::render::RenderFrameKind::Scene, serial.Unwrap(), outputSet, 0.0, 0.0);
    ASSERT_TRUE(snapshotResult.IsOk()) << std::string(snapshotResult.GetMessage());
    const auto& snapshot = snapshotResult.Unwrap();
    duct::render::FrameContext frameContext;

    ASSERT_TRUE(runtime->BeginFrame(snapshot, frameToken).IsOk());
    auto extract = runtime->Extract(snapshot, frameContext);

    ASSERT_TRUE(extract.IsOk()) << std::string(extract.GetMessage());
    EXPECT_EQ(runtime->GetFrameDiagnostics().allowedNoEnvironmentUseCount, 1U);
    EXPECT_TRUE(runtime->EndFrame(serial.Unwrap(), false).IsOk());
    runtime->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, RejectsMissingShaderService) {
    duct::render_runtime::RenderRuntimeCreateDesc desc;

    auto instance = duct::render_runtime::RenderRuntimeInstance::Create(std::move(desc));

    EXPECT_TRUE(instance.IsErr());
    EXPECT_EQ(instance.GetError(), duct::ErrorCode::InvalidData);
}

TEST(RenderRuntimeInstance, RejectsMissingRhiDeviceAfterShaderServiceValidation) {
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetMessage());
    auto library = std::move(shaderLibrary).Unwrap();
    duct::render_runtime::RenderRuntimeCreateDesc desc;
    desc.shaderLibrary = &library;
    desc.options.output = duct::render_runtime::RuntimeViewportOutput::ViewportTexture;
    desc.options.bootstrapSampleScene = false;
    desc.options.cameraSource = duct::render_runtime::RuntimeCameraSource::ExternalSceneCameraView;
    desc.options.environmentPolicy =
        duct::render_runtime::RuntimeEnvironmentPolicy::AllowNoEnvironment;

    auto instance = duct::render_runtime::RenderRuntimeInstance::Create(std::move(desc));

    EXPECT_TRUE(instance.IsErr());
    EXPECT_EQ(instance.GetError(), duct::ErrorCode::InvalidData);
}

} // namespace
