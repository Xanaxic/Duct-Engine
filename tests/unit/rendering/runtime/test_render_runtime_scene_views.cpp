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

TEST(RenderRuntimeInstance, RequireActiveEnvironmentRejectsMissingEnvironmentOnExtract) {
    duct::tests::rendering::MockDevice device;
    device.EnableIndexedMaterials();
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
    auto pipelines = CreateForwardPipelineRegistration();
    ASSERT_TRUE(pipelines.IsOk()) << std::string(pipelines.GetError().Message());
    auto pipelineRegistration = std::move(pipelines).Unwrap();

    duct::render_runtime::CreateDesc desc{.shaderLibrary = library};
    SelectForwardPipeline(desc, pipelineRegistration);
    desc.context.rhiDevice = &device;
    desc.context.primaryPresentationTarget = device.PrimaryPresentationTarget();
    desc.context.gpuRuntime = &gpuRuntime;
    desc.context.vfs = &vfs;
    desc.context.assetRegistry = &assets;
    desc.context.resourceRegistry = &resources;
    desc.context.world = &world;
    desc.context.sceneWorld = &sceneWorld;
    desc.context.computeWorldTransforms = &transforms;
    desc.context.cameraSystem = &cameraSystem;
    desc.context.jobSystem = &jobs;
    auto instance = duct::render_runtime::Instance::Create(std::move(desc));
    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetError().Message());
    auto runtime = std::move(instance).Unwrap();

    auto lifecycle = duct::render::FrameLifecycle::Create(duct::render::FrameLifecycleDesc{
        .framesInFlight =
            duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kTestRenderOwner,
    });
    ASSERT_TRUE(lifecycle.IsOk()) << std::string(lifecycle.GetError().Message());
    auto frameLifecycle = std::move(lifecycle).Unwrap();
    ASSERT_TRUE(runtime->BindFrameLifecycle(frameLifecycle).IsOk());
    auto outputSet = MakeOutputSet();
    const std::vector<duct::render_runtime::ViewShading> modes{
        duct::render_runtime::ViewLitShading{},
        duct::render_runtime::ViewWireframeShading{{0, 1, 0, 1}}};
    for (const auto& shading : modes) {
        SCOPED_TRACE(shading.index());
        auto token = frameLifecycle.BeginFrame(duct::render::FrameBeginDesc{
            .kind = duct::render::FrameKind::Scene,
            .ownerToken = kTestRenderOwner,
            .outputSet = outputSet,
        });
        ASSERT_TRUE(token.IsOk()) << std::string(token.GetError().Message());
        auto frameToken = std::move(token).Unwrap();
        auto serial = frameToken.GetFrameSerial();
        ASSERT_TRUE(serial.IsOk()) << std::string(serial.GetError().Message());
        auto snapshotResult = duct::render::CreateFrameSnapshot(
            duct::render::FrameKind::Scene, serial.Unwrap(), outputSet, 0.0, 0.0);
        ASSERT_TRUE(snapshotResult.IsOk()) << std::string(snapshotResult.GetError().Message());
        const auto& snapshot = snapshotResult.Unwrap();
        duct::render::FrameContext frameContext;

        ASSERT_TRUE(runtime->BeginFrame(snapshot, frameToken).IsOk());
        auto request = MakeEcsViewRequest();
        request.shading = shading;
        auto extract = runtime->Extract(snapshot, frameContext, {request});

        ASSERT_TRUE(extract.IsErr());
        EXPECT_EQ(extract.GetError().Code(), duct::ErrorCode::InvalidData);
        EXPECT_NE(std::string(extract.GetError().Message())
                      .find("requires an active EnvironmentComponent"),
                  std::string::npos);
        EXPECT_TRUE(runtime->EndFrame(serial.Unwrap(), false).IsOk());
        ASSERT_TRUE(
            frameLifecycle.Abort(frameToken, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(frameLifecycle.RetireFrame(serial.Unwrap()).IsOk());
        ASSERT_TRUE(frameLifecycle.CancelUnsubmittedFrame(serial.Unwrap()).IsOk());
    }
    runtime->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, AllowNoEnvironmentRecordsPolicyDiagnostic) {
    duct::tests::rendering::MockDevice device;
    device.EnableIndexedMaterials();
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
    auto pipelines = CreateForwardPipelineRegistration();
    ASSERT_TRUE(pipelines.IsOk()) << std::string(pipelines.GetError().Message());
    auto pipelineRegistration = std::move(pipelines).Unwrap();

    duct::render_runtime::CreateDesc desc{.shaderLibrary = library};
    SelectForwardPipeline(desc, pipelineRegistration);
    desc.context.rhiDevice = &device;
    desc.context.primaryPresentationTarget = device.PrimaryPresentationTarget();
    desc.context.gpuRuntime = &gpuRuntime;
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
    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetError().Message());
    auto runtime = std::move(instance).Unwrap();

    auto lifecycle = duct::render::FrameLifecycle::Create(duct::render::FrameLifecycleDesc{
        .framesInFlight =
            duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kTestRenderOwner,
    });
    ASSERT_TRUE(lifecycle.IsOk()) << std::string(lifecycle.GetError().Message());
    auto frameLifecycle = std::move(lifecycle).Unwrap();
    auto outputSet = MakeOutputSet();
    auto token = frameLifecycle.BeginFrame(duct::render::FrameBeginDesc{
        .kind = duct::render::FrameKind::Scene,
        .ownerToken = kTestRenderOwner,
        .outputSet = outputSet,
    });
    ASSERT_TRUE(token.IsOk()) << std::string(token.GetError().Message());
    auto frameToken = std::move(token).Unwrap();
    auto serial = frameToken.GetFrameSerial();
    ASSERT_TRUE(serial.IsOk()) << std::string(serial.GetError().Message());
    auto snapshotResult = duct::render::CreateFrameSnapshot(duct::render::FrameKind::Scene,
                                                            serial.Unwrap(), outputSet, 0.0, 0.0);
    ASSERT_TRUE(snapshotResult.IsOk()) << std::string(snapshotResult.GetError().Message());
    const auto& snapshot = snapshotResult.Unwrap();
    duct::render::FrameContext frameContext;

    ASSERT_TRUE(runtime->BindFrameLifecycle(frameLifecycle).IsOk());
    ASSERT_TRUE(runtime->BeginFrame(snapshot, frameToken).IsOk());
    auto extract = runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()});

    ASSERT_TRUE(extract.IsOk()) << std::string(extract.GetError().Message());
    EXPECT_EQ(runtime->GetFrameDiagnostics().allowedNoEnvironmentUseCount, 1U);
    EXPECT_TRUE(runtime->EndFrame(serial.Unwrap(), false).IsOk());
    runtime->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, PreviewEnvironmentOverrideUsesLightingWithoutInertDiagnostic) {
    duct::tests::rendering::MockDevice device;
    device.EnableIndexedMaterials();
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountEnvironmentTestResources(vfs, assets);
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
    auto pipelines = CreateForwardPipelineRegistration();
    ASSERT_TRUE(pipelines.IsOk()) << std::string(pipelines.GetError().Message());
    auto pipelineRegistration = std::move(pipelines).Unwrap();

    duct::render_runtime::CreateDesc desc{.shaderLibrary = library};
    SelectForwardPipeline(desc, pipelineRegistration);
    desc.context.rhiDevice = &device;
    desc.context.primaryPresentationTarget = device.PrimaryPresentationTarget();
    desc.context.gpuRuntime = &gpuRuntime;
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
    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetError().Message());
    auto runtime = std::move(instance).Unwrap();

    auto lifecycle = duct::render::FrameLifecycle::Create(duct::render::FrameLifecycleDesc{
        .framesInFlight =
            duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kTestRenderOwner,
    });
    ASSERT_TRUE(lifecycle.IsOk()) << std::string(lifecycle.GetError().Message());
    auto frameLifecycle = std::move(lifecycle).Unwrap();
    auto outputSet = MakeOutputSet();
    auto token = frameLifecycle.BeginFrame(duct::render::FrameBeginDesc{
        .kind = duct::render::FrameKind::Scene,
        .ownerToken = kTestRenderOwner,
        .outputSet = outputSet,
    });
    ASSERT_TRUE(token.IsOk()) << std::string(token.GetError().Message());
    auto frameToken = std::move(token).Unwrap();
    auto serial = frameToken.GetFrameSerial();
    ASSERT_TRUE(serial.IsOk()) << std::string(serial.GetError().Message());
    auto snapshotResult = duct::render::CreateFrameSnapshot(duct::render::FrameKind::Scene,
                                                            serial.Unwrap(), outputSet, 0.0, 0.0);
    ASSERT_TRUE(snapshotResult.IsOk()) << std::string(snapshotResult.GetError().Message());
    const auto& snapshot = snapshotResult.Unwrap();
    duct::render::FrameContext frameContext;

    ASSERT_TRUE(runtime->BindFrameLifecycle(frameLifecycle).IsOk());
    ASSERT_TRUE(runtime->BeginFrame(snapshot, frameToken).IsOk());
    auto previewRequest = MakeEcsViewRequest();
    previewRequest.clearColor = duct::rhi::ClearColor{0.2F, 0.2F, 0.2F, 1.0F};
    previewRequest.environmentFallback = MakePreviewEnvironmentFallback();
    auto extract = runtime->Extract(snapshot, frameContext, {previewRequest});
    EXPECT_TRUE(runtime->EndFrame(serial.Unwrap(), false).IsOk());
    runtime->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, MissingPreviewEnvironmentReportsTheRequestedOutputAndAsset) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk());
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    auto request = MakeExternalViewRequest();
    request.environmentFallback = MakePreviewEnvironmentFallback();
    request.environmentFallback->environmentAssetId = {55, 99};
    duct::render::FrameContext context;
    auto result = harness.runtime->Extract(snapshot, context, {request});
    ASSERT_TRUE(result.IsErr());
    const auto error = duct::FormatError(result.GetError());
    EXPECT_NE(error.find("Preview environment asset resolution: output=" + request.outputId.value +
                         " asset=" +
                         duct::core::FormatGuid(request.environmentFallback->environmentAssetId)),
              std::string::npos);
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, WireframeDoesNotPrepareEnvironmentGpuResources) {
    for (const bool fallback : {false, true}) {
        SCOPED_TRACE(fallback);
        SceneRuntimeHarness harness;
        ASSERT_TRUE(harness.CreateRuntime(fallback));
        auto begun = harness.BeginSceneFrame();
        ASSERT_TRUE(begun.IsOk());
        auto [token, snapshot] = std::move(begun).Unwrap();
        ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
        auto request = MakeExternalViewRequest();
        request.shading = duct::render_runtime::ViewWireframeShading{{0, 1, 0, 1}};
        if (fallback) {
            request.environmentFallback = MakePreviewEnvironmentFallback();
        }
        const auto uploadsBefore = harness.gpuRuntime->CaptureUploadSubmissionDiagnostics();
        duct::render::FrameContext context;
        auto extracted = harness.runtime->Extract(snapshot, context, {request});
        ASSERT_TRUE(extracted.IsOk()) << extracted.GetError().Message();
        const auto diagnostics = harness.runtime->GetFrameDiagnostics();
        EXPECT_EQ(diagnostics.allowedNoEnvironmentUseCount, fallback ? 0U : 1U);
        EXPECT_EQ(diagnostics.residency.current.environmentCount, 0U);
        EXPECT_EQ(diagnostics.residency.current.textureCount, 0U);
        const auto uploadsAfter = harness.gpuRuntime->CaptureUploadSubmissionDiagnostics();
        EXPECT_EQ(uploadsAfter.stagingCopyOperationCount, uploadsBefore.stagingCopyOperationCount);
        EXPECT_EQ(uploadsAfter.stagingCopyBytes, uploadsBefore.stagingCopyBytes);
        EXPECT_EQ(uploadsAfter.blockingSubmissionCount, uploadsBefore.blockingSubmissionCount);
        if (fallback) {
            EXPECT_TRUE(harness.resources
                            .FindLoaded<duct::resource::TextureResource>(
                                duct::scene_renderer::kBrdfLutVfsPath)
                            .IsErr());
        }
        ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
        ASSERT_TRUE(
            harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
        ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
        harness.Shutdown();
    }
}

TEST(RenderRuntimeInstance, RejectsNonFiniteWireframeColorBeforeCapture) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk());
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext context;
    for (float value :
         {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
        for (const auto color :
             {duct::math::float4{value, 0, 0, 1}, duct::math::float4{0, value, 0, 1},
              duct::math::float4{0, 0, value, 1}, duct::math::float4{0, 0, 0, value}}) {
            auto request = MakeExternalViewRequest();
            request.shading = duct::render_runtime::ViewWireframeShading{color};
            auto rejected = harness.runtime->Extract(snapshot, context, {request});
            ASSERT_TRUE(rejected.IsErr());
            EXPECT_EQ(rejected.GetError().Code(), duct::ErrorCode::InvalidData);
        }
    }
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, UnsupportedWireframeReturnsErrorThroughRuntimeFrame) {
    SceneRuntimeHarness harness;
    ASSERT_FALSE(harness.device.GetFeatureProfile().supportsWireframeFill);
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk());
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    auto request = MakeExternalViewRequest();
    request.shading = duct::render_runtime::ViewWireframeShading{{0, 1, 0, 1}};
    duct::render::FrameContext context;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, context, {request}).IsOk());
    duct::frame_graph::Graph graph;
    const duct::rhi::FrameResourceContext frame{.frameSlot = token.GetFrameSlot().Unwrap().value,
                                                .framesInFlight = 2,
                                                .frameSerial = snapshot.serial.value};
    const duct::rhi::AcquiredPresentationTarget acquired[]{
        {.target = harness.device.PrimaryPresentationTarget(),
         .info =
             harness.device.GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget())
                 .Unwrap()}};
    ASSERT_TRUE(harness.runtime
                    ->BuildFrameGraph(snapshot, context,
                                      {.frameGraph = graph,
                                       .frameResource = frame,
                                       .acquiredPresentationTargets = acquired})
                    .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    auto retirement = harness.device.IssueCompletedRetirementToken(
        duct::rhi::GpuQueueClass::Graphics, "unsupported_wireframe_frame");
    ASSERT_TRUE(retirement.IsOk());
    auto physical = harness.runtime->PhysicalizeFrameGraph(graph, frame, retirement.Unwrap());
    ASSERT_TRUE(physical.IsOk()) << physical.GetError().Message();
    duct::tests::rendering::MockCommandList commands;
    auto rejected = graph.Execute(harness.device, commands, physical.Unwrap());
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(rejected.GetError().Message().find("wireframe fill is not supported"),
              std::string_view::npos);
    ASSERT_TRUE(harness.runtime->AbortPhysicalizedFrame(frame, retirement.Unwrap()).IsOk());
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    graph.Reset();
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, HiddenSceneIdsClassifyCandidatesWithoutChangingAuthoringVisibility) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    const auto created = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk());
    const auto entity = created.Unwrap();
    const auto id = *harness.sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(harness.world.AddComponent<duct::scene::MeshRenderer>(entity).IsOk());
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk());
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    auto request = MakeExternalViewRequest();
    request.hiddenSceneEntityIds = {id};
    duct::render::FrameContext context;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, context, {request}).IsOk());
    const auto published = harness.runtime->ReadPublishedFrame(
        snapshot.serial, duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(published.IsOk());
    const auto& frame = published.Unwrap().get();
    ASSERT_EQ(frame.scene.candidates.size(), 1U);
    EXPECT_EQ(frame.scene.candidates.front().sourceSceneEntity, id);
    EXPECT_FALSE(frame.scene.candidates.front().authoringVisible);
    const auto entries = frame.visibility.items.GetVisibilitySet().GetEntries();
    ASSERT_EQ(entries.size(), 1U);
    EXPECT_EQ(entries.front().sourceSceneEntity, id);
    EXPECT_EQ(entries.front().classification,
              duct::scene_renderer::VisibilityClassification::HiddenByAuthoring);
    EXPECT_EQ(entries.front().reason, duct::scene_renderer::VisibilityReason::HiddenByAuthoring);
    EXPECT_TRUE(frame.visibility.items.GetItems().empty());
    EXPECT_TRUE(
        harness.world.GetComponent<duct::scene::MeshRenderer>(entity).Unwrap().get().visible);
    harness.runtime->InvalidateFrameInputs();
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, SameExtentIsCapturedOnConsecutiveFrames) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    duct::render::FrameContext frameContext;
    std::vector<duct::render::FrameSerial> serials;
    for (int i = 0; i < 2; ++i) {
        auto begun = harness.BeginSceneFrame();
        ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
        auto [token, snapshot] = std::move(begun).Unwrap();
        ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
        auto request = MakeExternalViewRequest();
        request.environmentFallback = MakePreviewEnvironmentFallback();
        auto extract = harness.runtime->Extract(snapshot, frameContext, {request});
        ASSERT_TRUE(extract.IsOk()) << extract.GetError().Message();
        auto published = harness.runtime->ReadPublishedFrame(
            snapshot.serial, duct::render::OutputId{"test.swapchain"});
        ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
        EXPECT_EQ(published.Unwrap().get().view.extent.width, 1280U);
        EXPECT_EQ(published.Unwrap().get().view.extent.height, 720U);
        serials.push_back(snapshot.serial);
        ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
        ASSERT_TRUE(
            harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
        ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    }
    ASSERT_EQ(serials.size(), 2U);
    EXPECT_NE(serials[0].value, serials[1].value);
    harness.Shutdown();
}

// Golden dump of the default Forward CompilePlan, captured through the existing DebugDump path
// (no new golden infrastructure). The default path here is: external camera view, fallback
// environment, no overlay passes, swapchain output. The cold frame copies the fallback textures
// before scene color samples them, and returns the swapchain image to the present state.
constexpr const char* kDefaultForwardDumpGolden = R"(DebugDump
passes:
  [0] upload_scene_resources live
  [1] scene_color/test.swapchain live
  [2] tonemap/test.swapchain live
resources:
  [0] Forward upload texture first=0 last=1
  [1] Forward upload texture first=0 last=1
  [2] Forward upload texture first=0 last=1
  [3] Forward upload texture first=0 last=1
  [4] Forward upload texture first=0 last=1
  [5] Forward upload texture first=0 last=1
  [6] Forward upload texture first=0 last=1
  [7] Forward staging ring first=0 last=0
  [8] SceneColor first=1 last=2
  [9] SceneDepth first=1 last=1
  [10] primary_presentation_target/test.swapchain first=2 last=2
barriers:
  resource=0 before=0 reason=pass access transition
  resource=1 before=0 reason=pass access transition
  resource=2 before=0 reason=pass access transition
  resource=3 before=0 reason=pass access transition
  resource=4 before=0 reason=pass access transition
  resource=5 before=0 reason=pass access transition
  resource=6 before=0 reason=pass access transition
  resource=4 before=1 reason=pass access transition
  resource=5 before=1 reason=pass access transition
  resource=6 before=1 reason=pass access transition
  resource=3 before=1 reason=pass access transition
  resource=0 before=1 reason=pass access transition
  resource=1 before=1 reason=pass access transition
  resource=2 before=1 reason=pass access transition
  resource=8 before=1 reason=pass access transition
  resource=9 before=1 reason=pass access transition
  resource=8 before=2 reason=pass access transition
  resource=10 before=2 reason=pass access transition
  resource=0 before=4294967295 reason=resource final state policy
  resource=1 before=4294967295 reason=resource final state policy
  resource=2 before=4294967295 reason=resource final state policy
  resource=3 before=4294967295 reason=resource final state policy
  resource=4 before=4294967295 reason=resource final state policy
  resource=5 before=4294967295 reason=resource final state policy
  resource=6 before=4294967295 reason=resource final state policy
  resource=10 before=4294967295 reason=resource final state policy
alias-plan: conservative-no-reuse (Compile is device-free; physical aliasing is decided by the physicalization planner)
  allocation=0 resource=8 aliases=false
  allocation=1 resource=9 aliases=false
)";

TEST(RenderRuntimeInstance, DefaultForwardCompilePlanDebugDumpMatchesGolden) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    auto request = MakeExternalViewRequest();
    request.environmentFallback = MakePreviewEnvironmentFallback();
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {request}).IsOk());

    duct::frame_graph::Graph graph;
    auto primary =
        harness.device.GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget());
    ASSERT_TRUE(primary.IsOk()) << primary.GetError().Message();
    const duct::rhi::AcquiredPresentationTarget acquired[]{
        {.target = harness.device.PrimaryPresentationTarget(), .info = primary.Unwrap()},
    };
    auto built = harness.runtime->BuildFrameGraph(
        snapshot, frameContext,
        duct::render_runtime::FrameGraphContext{
            .frameGraph = graph,
            .frameResource = duct::rhi::FrameResourceContext{.frameSlot = 0,
                                                             .framesInFlight = 2,
                                                             .frameSerial = snapshot.serial.value},
            .acquiredPresentationTargets = acquired,
        });
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    ASSERT_TRUE(graph.Compile().IsOk());

    auto requirement = graph.RequiresTransientPhysicalization();
    ASSERT_TRUE(requirement.IsOk()) << requirement.GetError().Message();
    EXPECT_TRUE(requirement.Unwrap());

    EXPECT_EQ(graph.GetLastDebugDump().text, kDefaultForwardDumpGolden);

    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, FallbackReferenceRemainsStableAndShutdownReleasesOnlyItsLease) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    auto path = harness.assets.GetPath(duct::scene_renderer::kDefaultEnvironmentAssetId);
    ASSERT_TRUE(path.IsOk());
    auto external = harness.resources.Load<duct::resource::EnvironmentResource>(path.Unwrap());
    ASSERT_TRUE(external.IsOk());
    const auto handle = external.Unwrap();
    const auto externalRefs = harness.resources.Get(handle).Unwrap().get().GetRefCount();
    duct::render::FrameContext frameContext;
    std::vector<duct::render::FrameSerial> serials;
    for (int i = 0; i < 8; ++i) {
        auto begun = harness.BeginSceneFrame();
        ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
        auto [token, snapshot] = std::move(begun).Unwrap();
        ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
        auto request = MakeExternalViewRequest();
        request.environmentFallback = MakePreviewEnvironmentFallback();
        auto extract = harness.runtime->Extract(snapshot, frameContext, {request});
        ASSERT_TRUE(extract.IsOk()) << extract.GetError().Message();
        auto published = harness.runtime->ReadPublishedFrame(
            snapshot.serial, duct::render::OutputId{"test.swapchain"});
        ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
        EXPECT_EQ(published.Unwrap().get().view.extent.width, 1280U);
        EXPECT_EQ(published.Unwrap().get().view.extent.height, 720U);
        ASSERT_TRUE(harness.resources.Get(handle).IsOk());
        EXPECT_EQ(harness.resources.Get(handle).Unwrap().get().GetRefCount(), externalRefs + 1);
        serials.push_back(snapshot.serial);
        ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
        ASSERT_TRUE(
            harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
        ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    }
    ASSERT_EQ(serials.size(), 8U);
    EXPECT_NE(serials[0].value, serials[1].value);
    harness.Shutdown();
    ASSERT_TRUE(harness.resources.Get(handle).IsOk());
    EXPECT_EQ(harness.resources.Get(handle).Unwrap().get().GetRefCount(), externalRefs);
    EXPECT_TRUE(harness.resources.Unload(handle).IsOk());
}

TEST(RenderRuntimeInstance, EcsAndExternalCameraAspectDoNotStealEachOther) {
    SceneRuntimeHarness ecsHarness;
    ASSERT_TRUE(ecsHarness.CreateRuntime(false));
    auto cameraEntity = ecsHarness.sceneWorld.CreateEntity();
    ASSERT_TRUE(cameraEntity.IsOk()) << cameraEntity.GetError().Message();
    auto& camera =
        ecsHarness.world.AddComponent<duct::camera::CameraComponent>(cameraEntity.Unwrap())
            .Unwrap()
            .get();
    camera.active = true;
    camera.projection = duct::camera::ProjectionType::Perspective;
    camera.fovY = duct::math::kPi / 4.0F;
    camera.nearPlane = 0.1F;
    camera.farPlane = 1000.0F;
    ecsHarness.world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{2.0F});

    auto begun = ecsHarness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(ecsHarness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    ASSERT_TRUE(ecsHarness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    auto published = ecsHarness.runtime->ReadPublishedFrame(
        snapshot.serial, duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
    const float ecsAspect = 1280.0F / 720.0F;
    EXPECT_NEAR(ecsHarness.world.GetSingleton<duct::scene::Viewport>().Unwrap().get().aspectRatio,
                ecsAspect, 1.0e-5F);
    EXPECT_NEAR(published.Unwrap().get().view.camera.projectionMatrix.m[1][1] /
                    published.Unwrap().get().view.camera.projectionMatrix.m[0][0],
                -ecsAspect, 1.0e-3F);
    ASSERT_TRUE(ecsHarness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(ecsHarness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                    .IsOk());
    ASSERT_TRUE(ecsHarness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ecsHarness.Shutdown();

    SceneRuntimeHarness externalHarness;
    ASSERT_TRUE(externalHarness.CreateRuntime(true));
    externalHarness.world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{3.0F});
    auto externalBegun = externalHarness.BeginSceneFrame();
    ASSERT_TRUE(externalBegun.IsOk()) << externalBegun.GetError().Message();
    auto [externalToken, externalSnapshot] = std::move(externalBegun).Unwrap();
    ASSERT_TRUE(externalHarness.runtime->BeginFrame(externalSnapshot, externalToken).IsOk());
    auto externalView = MakeActiveCameraView();
    externalView.projectionMatrix = duct::math::float4x4::Identity();
    externalView.projectionMatrix.m[0][0] = 1.0F;
    externalView.projectionMatrix.m[1][1] = -0.5F;
    auto request = MakeExternalViewRequest(externalView);
    request.environmentFallback = MakePreviewEnvironmentFallback();
    ASSERT_TRUE(externalHarness.runtime->Extract(externalSnapshot, frameContext, {request}).IsOk());
    EXPECT_NEAR(
        externalHarness.world.GetSingleton<duct::scene::Viewport>().Unwrap().get().aspectRatio,
        3.0F, 1.0e-5F);
    auto externalPublished = externalHarness.runtime->ReadPublishedFrame(
        externalSnapshot.serial, duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(externalPublished.IsOk()) << externalPublished.GetError().Message();
    EXPECT_NEAR(externalPublished.Unwrap().get().view.camera.projectionMatrix.m[1][1], -0.5F,
                1.0e-5F);
    ASSERT_TRUE(externalHarness.runtime->EndFrame(externalSnapshot.serial, false).IsOk());
    ASSERT_TRUE(externalHarness.lifecycle
                    ->Abort(externalToken, duct::render::FrameAbortReason::ValidationFailed)
                    .IsOk());
    ASSERT_TRUE(externalHarness.lifecycle->RetireFrame(externalSnapshot.serial).IsOk());
    externalHarness.Shutdown();
}

TEST(RenderRuntimeInstance, SceneEnvironmentWinsAndErrorIsNotMaskedByFallback) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    auto environmentPath = harness.assets.GetPath(duct::scene_renderer::kDefaultEnvironmentAssetId);
    ASSERT_TRUE(environmentPath.IsOk()) << environmentPath.GetError().Message();
    ASSERT_TRUE(
        harness.resources.Load<duct::resource::EnvironmentResource>(environmentPath.Unwrap())
            .IsOk());
    auto envEntity = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(envEntity.IsOk()) << envEntity.GetError().Message();
    auto& environment =
        harness.world.AddComponent<duct::scene::EnvironmentComponent>(envEntity.Unwrap())
            .Unwrap()
            .get();
    environment.environment.assetId = duct::scene_renderer::kDefaultEnvironmentAssetId;
    environment.isActive = true;

    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    auto request = MakeExternalViewRequest();
    request.clearColor = MakePreviewClearColor();
    request.environmentFallback = MakePreviewEnvironmentFallback();
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {request}).IsOk());
    auto published = harness.runtime->ReadPublishedFrame(snapshot.serial,
                                                         duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
    EXPECT_FALSE(published.Unwrap().get().scene.environment.usedFallback);
    EXPECT_TRUE(published.Unwrap().get().scene.environment.drawSkybox);
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());

    auto secondEnv = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(secondEnv.IsOk()) << secondEnv.GetError().Message();
    auto& extra = harness.world.AddComponent<duct::scene::EnvironmentComponent>(secondEnv.Unwrap())
                      .Unwrap()
                      .get();
    extra.environment.assetId = duct::scene_renderer::kDefaultEnvironmentAssetId;
    extra.isActive = true;
    auto errorFrame = harness.BeginSceneFrame();
    ASSERT_TRUE(errorFrame.IsOk()) << errorFrame.GetError().Message();
    auto [errorToken, errorSnapshot] = std::move(errorFrame).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(errorSnapshot, errorToken).IsOk());
    auto masked = harness.runtime->Extract(errorSnapshot, frameContext, {request});
    ASSERT_TRUE(masked.IsErr());
    EXPECT_TRUE(
        harness.runtime
            ->ReadPublishedFrame(errorSnapshot.serial, duct::render::OutputId{"test.swapchain"})
            .IsErr());
    ASSERT_TRUE(harness.runtime->EndFrame(errorSnapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(errorToken, duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(errorSnapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, UnloadedSceneEnvironmentIsNotLoadedByCaptureOrReplacedByFallback) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    auto entity = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    auto environment =
        harness.world.AddComponent<duct::scene::EnvironmentComponent>(entity.Unwrap());
    ASSERT_TRUE(environment.IsOk()) << environment.GetError().Message();
    environment.Unwrap().get().environment.assetId =
        duct::scene_renderer::kDefaultEnvironmentAssetId;
    environment.Unwrap().get().isActive = true;
    auto path = harness.assets.GetPath(duct::scene_renderer::kDefaultEnvironmentAssetId);
    ASSERT_TRUE(path.IsOk()) << path.GetError().Message();
    ASSERT_TRUE(
        harness.resources.FindLoaded<duct::resource::EnvironmentResource>(path.Unwrap()).IsErr());

    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext context;
    auto request = MakeExternalViewRequest();
    request.environmentFallback = MakePreviewEnvironmentFallback();
    EXPECT_TRUE(harness.runtime->Extract(snapshot, context, {request}).IsErr());
    EXPECT_TRUE(harness.runtime
                    ->ReadPublishedFrame(snapshot.serial, duct::render::OutputId{"test.swapchain"})
                    .IsErr());
    EXPECT_TRUE(
        harness.resources.FindLoaded<duct::resource::EnvironmentResource>(path.Unwrap()).IsErr());
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, CameraSourceIsChosenByEachFrameRequest) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    auto request = MakeExternalViewRequest();
    request.environmentFallback = MakePreviewEnvironmentFallback();
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {request}).IsOk());
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());

    auto second = harness.BeginSceneFrame();
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    auto [secondToken, secondSnapshot] = std::move(second).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(secondSnapshot, secondToken).IsOk());
    auto ecsRequest = MakeEcsViewRequest();
    ecsRequest.environmentFallback = MakePreviewEnvironmentFallback();
    ASSERT_TRUE(harness.runtime->Extract(secondSnapshot, frameContext, {ecsRequest}).IsOk());
    auto published = harness.runtime->ReadPublishedFrame(secondSnapshot.serial,
                                                         duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(published.IsOk());
    EXPECT_FALSE(published.Unwrap().get().view.camera.hasActiveCamera);
    ASSERT_TRUE(harness.runtime->EndFrame(secondSnapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(secondToken, duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(secondSnapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, SequentialViewsDoNotLeakVisibilityAndPublishedMatricesStayFrozen) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    MountPreviewSampleAssets(harness.vfs, harness.assets);
    auto bootstrap = duct::tests::rendering::BootstrapPreviewSampleScene(
        harness.world, harness.sceneWorld, harness.assets, harness.resources);
    ASSERT_TRUE(bootstrap.IsOk()) << bootstrap.GetError().Message();

    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    auto firstPublished = harness.runtime->ReadPublishedFrame(
        snapshot.serial, duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(firstPublished.IsOk()) << firstPublished.GetError().Message();
    ASSERT_FALSE(firstPublished.Unwrap().get().visibility.items.GetItems().empty());
    const auto frozenMatrix =
        firstPublished.Unwrap().get().visibility.items.GetItems().front().worldFromLocal;
    bool markedDirty = true;
    harness.world.ForEachEntityWith<duct::scene::MeshRenderer, duct::scene::Transform>(
        [&](duct::ecs::EntityHandle entity, const duct::scene::MeshRenderer&,
            duct::scene::Transform& transform) {
            transform.position = duct::math::float3{0.5F, 0.0F, 0.0F};
            if (duct::scene::MarkTransformDirty(harness.world, entity).IsErr()) {
                markedDirty = false;
            }
        });
    ASSERT_TRUE(markedDirty);
    auto stillFrozen = harness.runtime->ReadPublishedFrame(
        snapshot.serial, duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(stillFrozen.IsOk()) << stillFrozen.GetError().Message();
    EXPECT_TRUE(duct::math::NearlyEqual(
        stillFrozen.Unwrap().get().visibility.items.GetItems().front().worldFromLocal,
        frozenMatrix));
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());

    auto second = harness.BeginSceneFrame();
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    auto [secondToken, secondSnapshot] = std::move(second).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(secondSnapshot, secondToken).IsOk());
    ASSERT_TRUE(
        harness.runtime->Extract(secondSnapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    EXPECT_TRUE(harness.runtime
                    ->ReadPublishedFrame(snapshot.serial, duct::render::OutputId{"test.swapchain"})
                    .IsErr());
    auto secondPublished = harness.runtime->ReadPublishedFrame(
        secondSnapshot.serial, duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(secondPublished.IsOk()) << secondPublished.GetError().Message();
    ASSERT_FALSE(secondPublished.Unwrap().get().visibility.items.GetItems().empty());
    EXPECT_FALSE(duct::math::NearlyEqual(
        secondPublished.Unwrap().get().visibility.items.GetItems().front().worldFromLocal,
        frozenMatrix));
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::Prepared);
    ASSERT_TRUE(harness.runtime->EndFrame(secondSnapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(secondToken, duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(secondSnapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, FailedCaptureDoesNotPublishPartialFrame) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    auto first = harness.sceneWorld.CreateEntity();
    auto second = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    harness.world.AddComponent<duct::scene::EnvironmentComponent>(first.Unwrap())
        .Unwrap()
        .get()
        .environment.assetId = duct::scene_renderer::kDefaultEnvironmentAssetId;
    harness.world.AddComponent<duct::scene::EnvironmentComponent>(second.Unwrap())
        .Unwrap()
        .get()
        .environment.assetId = duct::scene_renderer::kDefaultEnvironmentAssetId;

    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    auto request = MakeExternalViewRequest();
    request.environmentFallback = MakePreviewEnvironmentFallback();
    auto extract = harness.runtime->Extract(snapshot, frameContext, {request});
    ASSERT_TRUE(extract.IsErr());
    EXPECT_TRUE(harness.runtime
                    ->ReadPublishedFrame(snapshot.serial, duct::render::OutputId{"test.swapchain"})
                    .IsErr());
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::Failed);
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, NoActiveCameraSkipsGeometryResourceResolution) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    MountPreviewSampleAssets(harness.vfs, harness.assets);
    auto bootstrap = duct::tests::rendering::BootstrapPreviewSampleScene(
        harness.world, harness.sceneWorld, harness.assets, harness.resources);
    ASSERT_TRUE(bootstrap.IsOk()) << bootstrap.GetError().Message();

    harness.world.ForEachEntityWith<duct::scene::MeshRenderer>(
        [](duct::ecs::EntityHandle, duct::scene::MeshRenderer& mesh) {
            ASSERT_FALSE(mesh.materials.empty());
            ASSERT_FALSE(mesh.materials.front().assetId.IsNull());
            mesh.meshRef = {};
            mesh.meshRef.assetId = mesh.materials.front().assetId;
        });

    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    duct::scene::CameraView emptyView;
    emptyView.hasActiveCamera = false;
    auto request = MakeExternalViewRequest(emptyView);
    request.environmentFallback = MakePreviewEnvironmentFallback();
    auto extract = harness.runtime->Extract(snapshot, frameContext, {request});
    ASSERT_TRUE(extract.IsOk()) << extract.GetError().Message();
    EXPECT_EQ(harness.runtime->GetFrameDiagnostics().preparedGeometryCount, 0U);
    auto published = harness.runtime->ReadPublishedFrame(snapshot.serial,
                                                         duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
    EXPECT_FALSE(published.Unwrap().get().view.camera.hasActiveCamera);
    EXPECT_EQ(harness.runtime->GetFrameDiagnostics().allowedNoEnvironmentUseCount, 0U);
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, FrameDiagnosticsCarryForwardResidencyCounters) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    MountPreviewSampleAssets(harness.vfs, harness.assets);
    auto bootstrap = duct::tests::rendering::BootstrapPreviewSampleScene(
        harness.world, harness.sceneWorld, harness.assets, harness.resources);
    ASSERT_TRUE(bootstrap.IsOk()) << bootstrap.GetError().Message();

    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsOk());

    EXPECT_EQ(harness.runtime->GetFrameDiagnostics().residency.current.meshCount, 0U);
    duct::frame_graph::Graph graph;
    const duct::rhi::FrameResourceContext frame{token.GetFrameSlot().Unwrap().value, 2,
                                                snapshot.serial.value};
    const auto primary = harness.device.PrimaryPresentationTarget();
    const duct::rhi::AcquiredPresentationTarget acquired[]{
        {.target = primary, .info = harness.device.GetPresentationTargetInfo(primary).Unwrap()}};
    ASSERT_TRUE(harness.runtime
                    ->BuildFrameGraph(snapshot, frameContext,
                                      {.frameGraph = graph,
                                       .frameResource = frame,
                                       .acquiredPresentationTargets = acquired})
                    .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    const auto rollback = harness.device.IssueCompletedRetirementToken(
        duct::rhi::GpuQueueClass::Graphics, "diagnostics_rollback");
    ASSERT_TRUE(rollback.IsOk());
    auto physicalized = harness.runtime->PhysicalizeFrameGraph(graph, frame, rollback.Unwrap());
    ASSERT_TRUE(physicalized.IsOk()) << physicalized.GetError().Message();
    duct::tests::rendering::MockCommandList commands;
    ASSERT_TRUE(graph.Execute(harness.device, commands, physicalized.Unwrap()).IsOk());
    auto submitted = harness.SubmitRecordedFrame(token, frame);
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();

    const auto diagnostics = harness.runtime->GetFrameDiagnostics();
    EXPECT_GE(diagnostics.residency.current.meshCount, 1U);
    EXPECT_GT(diagnostics.residency.current.residentBytes, 0U);

    harness.device.MarkCompletedGpuProgressForTest(submitted.Unwrap());
    graph.Reset();
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, ProductExtractUpdatesWorldTransformsOnce) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto entity = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    harness.world.GetComponent<duct::scene::Transform>(entity.Unwrap()).Unwrap().get().position =
        duct::math::float3{5.0F, 0.0F, 0.0F};

    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    const auto afterExtract = harness.world.GetComponent<duct::scene::LocalToWorld>(entity.Unwrap())
                                  .Unwrap()
                                  .get()
                                  .matrix;
    EXPECT_NEAR(afterExtract.GetTranslation().x, 5.0F, 1.0e-4F);

    harness.world.GetComponent<duct::scene::Transform>(entity.Unwrap()).Unwrap().get().position =
        duct::math::float3{8.0F, 0.0F, 0.0F};
    EXPECT_NEAR(harness.world.GetComponent<duct::scene::LocalToWorld>(entity.Unwrap())
                    .Unwrap()
                    .get()
                    .matrix.GetTranslation()
                    .x,
                5.0F, 1.0e-4F);
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, MixedWorldViewsSelectCameraAndDetachInvalidatesFrames) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false, nullptr,
                                      duct::render_runtime::ViewportOutput::ViewportTexture));
    ASSERT_TRUE(harness.sceneWorld.InitializeSnapshotCodecs().IsOk());
    ASSERT_TRUE(duct::camera::RegisterSceneSnapshot(harness.sceneWorld).IsOk());
    const auto mesh = harness.sceneWorld.CreateEntity().Unwrap();
    const auto meshId = *harness.sceneWorld.GetSceneId(mesh);
    ASSERT_TRUE(harness.world.AddComponent<duct::scene::MeshRenderer>(mesh).IsOk());
    harness.world.GetComponent<duct::scene::Transform>(mesh).Unwrap().get().position = {1, 0, -5};
    const auto camera = harness.sceneWorld.CreateEntity().Unwrap();
    const auto cameraId = *harness.sceneWorld.GetSceneId(camera);
    ASSERT_TRUE(harness.world.AddComponent<duct::camera::CameraComponent>(camera).IsOk());

    duct::ecs::World playWorld;
    duct::scene::World playScene(playWorld);
    duct::scene::ComputeWorldTransforms playTransforms(playWorld);
    duct::camera::CameraSystem playCamera(playWorld);
    ASSERT_TRUE(harness.sceneWorld.CloneTo(playScene).IsOk());
    playWorld.GetComponent<duct::scene::Transform>(*playScene.FindBySceneId(meshId))
        .Unwrap()
        .get()
        .position = {7, 0, -5};
    const auto playCameraEntity = *playScene.FindBySceneId(cameraId);
    playWorld.GetComponent<duct::scene::Transform>(playCameraEntity).Unwrap().get().position = {
        4, 0, 0};
    auto attached = harness.runtime->AttachWorld({.world = &playWorld,
                                                  .sceneWorld = &playScene,
                                                  .computeWorldTransforms = &playTransforms,
                                                  .cameraSystem = &playCamera});
    ASSERT_TRUE(attached.IsOk());
    const auto id = attached.Unwrap();
    auto views = MakeOppositeViews();
    views[0].camera = duct::render_runtime::ViewExternalCamera{MakeActiveCameraView()};
    views[1].world = duct::render_runtime::ViewAttachedWorld{id};
    views[1].camera = duct::render_runtime::ViewEcsCamera{};
    duct::render::FrameContext context;
    for (int frame = 0; frame != 3; ++frame) {
        auto begun = harness.BeginSceneFrame(MakeViewOutputs(views));
        ASSERT_TRUE(begun.IsOk());
        auto [token, snapshot] = std::move(begun).Unwrap();
        ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
        auto extracted = harness.runtime->Extract(snapshot, context, views);
        if (frame == 2) {
            ASSERT_TRUE(extracted.IsErr());
            EXPECT_EQ(extracted.GetError().Code(), duct::ErrorCode::InvalidData);
            EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::Failed);
        } else {
            ASSERT_TRUE(extracted.IsOk()) << extracted.GetError().Message();
            const auto main =
                harness.runtime->ReadPublishedFrame(snapshot.serial, views[0].outputId);
            const auto play =
                harness.runtime->ReadPublishedFrame(snapshot.serial, views[1].outputId);
            ASSERT_TRUE(main.IsOk());
            ASSERT_TRUE(play.IsOk());
            ASSERT_EQ(main.Unwrap().get().scene.candidates.size(), 1U);
            ASSERT_EQ(play.Unwrap().get().scene.candidates.size(), 1U);
            EXPECT_FLOAT_EQ(
                main.Unwrap().get().scene.candidates[0].worldFromLocal.GetTranslation().x, 1);
            EXPECT_FLOAT_EQ(
                play.Unwrap().get().scene.candidates[0].worldFromLocal.GetTranslation().x, 7);
            EXPECT_EQ(play.Unwrap().get().view.worldId, id);
            EXPECT_EQ(play.Unwrap().get().view.camera.hasActiveCamera, frame == 0);
            if (frame == 0) {
                EXPECT_FLOAT_EQ(play.Unwrap().get().view.camera.cameraPosition.x, 4);
                EXPECT_TRUE(harness.runtime->DetachWorld(id).IsErr());
            } else {
                EXPECT_TRUE(play.Unwrap().get().visibility.items.GetItems().empty());
            }
        }
        ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
        ASSERT_TRUE(
            harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
        ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
        if (frame == 0) {
            ASSERT_TRUE(playScene.DestroyEntity(playCameraEntity).IsOk());
        } else if (frame == 1) {
            ASSERT_TRUE(harness.runtime->DetachWorld(id).IsOk());
            EXPECT_TRUE(
                harness.runtime->ReadPublishedFrame(snapshot.serial, views[0].outputId).IsErr());
            EXPECT_TRUE(
                harness.runtime->ReadPublishedFrame(snapshot.serial, views[1].outputId).IsErr());
        }
    }
    harness.Shutdown();
}

} // namespace duct::tests::rendering::runtime_fixture
