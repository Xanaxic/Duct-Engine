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

class RecordingOverlayPass final : public duct::render::OverlayPass {
  public:
    explicit RecordingOverlayPass(std::string debugName = "test_overlay")
        : debugName_(std::move(debugName)) {}

    [[nodiscard]] auto Build(duct::render::OverlayFrameContext& context)
        -> duct::Result<void> override {
        ++callCount;
        if (!context.displayColor.has_value() || !context.sceneDepth.has_value()) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "RecordingOverlayPass missing viewport color or scene depth",
                duct::ErrorSubsystem::Rendering);
        }
        seenViewportColor = context.displayColor->texture.resource;
        seenSceneDepth = context.sceneDepth->texture.resource;
        seenWidth = context.displayColor->texture.extent.width;
        seenHeight = context.displayColor->texture.extent.height;
        seenViewportColorFormat = context.displayColor->texture.format;
        seenSceneDepthFormat = context.sceneDepth->texture.format;

        auto& builder = context.frameGraph.GetBuilder();
        auto pass = builder.BeginPass(debugName_, duct::frame_graph::PassType::Graphics,
                                      [](duct::frame_graph::ExecuteContext&) -> duct::Result<void> {
                                          return duct::Result<void>::Ok();
                                      });
        if (pass.IsErr()) {
            return pass;
        }
        auto color = builder.SetColorAttachment(context.displayColor->texture.resource,
                                                duct::rhi::LoadOp::Load, duct::rhi::StoreOp::Store);
        if (color.IsErr()) {
            return color;
        }
        return builder.SetDepthReadAttachment(context.sceneDepth->texture.resource,
                                              duct::rhi::LoadOp::Load, duct::rhi::StoreOp::None);
    }

    int callCount = 0;
    duct::frame_graph::ResourceHandle seenViewportColor = duct::frame_graph::kInvalidResourceHandle;
    duct::frame_graph::ResourceHandle seenSceneDepth = duct::frame_graph::kInvalidResourceHandle;
    std::uint32_t seenWidth = 0;
    std::uint32_t seenHeight = 0;
    duct::rhi::Format seenViewportColorFormat = duct::rhi::Format::Undefined;
    duct::rhi::Format seenSceneDepthFormat = duct::rhi::Format::Undefined;

  private:
    std::string debugName_;
};

[[nodiscard]] auto MakeOverlaySet(std::shared_ptr<duct::render::OverlayPass> pass,
                                  std::string id = "duct.test.overlay")
    -> duct::render::OverlaySetDesc {
    return duct::render::OverlaySetDesc{
        .passes =
            {
                duct::render::OverlayPassDesc{
                    .id = std::move(id),
                    .readsSceneDepth = true,
                    .pass = std::move(pass),
                },
            },
    };
}

TEST(RenderRuntimeInstance, OverlayRequiresViewportOutputAndPreservedDepthAndRunsAfterTonemap) {
    duct::tests::rendering::MockDevice device;
    device.EnableIndexedMaterials();
    device.SetTextureCompressionSupport(true);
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
    desc.options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    desc.options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;

    auto instanceWithoutDepth = duct::render_runtime::Instance::Create(desc);
    ASSERT_TRUE(instanceWithoutDepth.IsOk())
        << std::string(instanceWithoutDepth.GetError().Message());
    auto overlay = std::make_shared<RecordingOverlayPass>();
    auto rejectedOverlay = instanceWithoutDepth.Unwrap()->ConfigureOverlayPasses(
        MakeOverlaySet(overlay, "duct.test.overlay.depth"));
    ASSERT_TRUE(rejectedOverlay.IsErr());
    EXPECT_EQ(rejectedOverlay.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(rejectedOverlay.GetError().Message()).find("preserveSceneDepth"),
              std::string::npos);
    instanceWithoutDepth.Unwrap()->Shutdown();

    desc.options.output = duct::render_runtime::ViewportOutput::Swapchain;
    auto swapchain = duct::render_runtime::Instance::Create(desc);
    ASSERT_TRUE(swapchain.IsOk()) << swapchain.GetError().Message();
    auto unsupported = swapchain.Unwrap()->ConfigureOverlayPasses(MakeOverlaySet(overlay));
    ASSERT_TRUE(unsupported.IsErr());
    EXPECT_EQ(unsupported.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(unsupported.GetError().Message().find("ViewportTexture"), std::string::npos);
    swapchain.Unwrap()->Shutdown();

    desc.options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    desc.options.preserveSceneDepth = true;
    auto instance = duct::render_runtime::Instance::Create(std::move(desc));
    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetError().Message());
    auto runtime = std::move(instance).Unwrap();

    duct::render::OverlaySetDesc duplicateOverlaySet;
    duplicateOverlaySet.passes.push_back(duct::render::OverlayPassDesc{
        .id = "duct.test.overlay.duplicate",
        .readsSceneDepth = true,
        .pass = overlay,
    });
    duplicateOverlaySet.passes.push_back(duct::render::OverlayPassDesc{
        .id = "duct.test.overlay.duplicate",
        .readsSceneDepth = true,
        .pass = overlay,
    });
    auto duplicateOverlay = runtime->ConfigureOverlayPasses(std::move(duplicateOverlaySet));
    ASSERT_TRUE(duplicateOverlay.IsErr());
    EXPECT_EQ(duplicateOverlay.GetError().Code(), duct::ErrorCode::InvalidData);

    auto nullOverlay = runtime->ConfigureOverlayPasses(duct::render::OverlaySetDesc{
        .passes =
            {
                duct::render::OverlayPassDesc{
                    .id = "duct.test.overlay.null",
                    .readsSceneDepth = true,
                    .pass = {},
                },
            },
    });
    ASSERT_TRUE(nullOverlay.IsErr());
    EXPECT_EQ(nullOverlay.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyId = runtime->ConfigureOverlayPasses(MakeOverlaySet(overlay, ""));
    ASSERT_TRUE(emptyId.IsErr());
    EXPECT_EQ(emptyId.GetError().Code(), duct::ErrorCode::InvalidData);

    auto acceptedOverlay =
        runtime->ConfigureOverlayPasses(MakeOverlaySet(overlay, "duct.test.overlay.accepted"));
    ASSERT_TRUE(acceptedOverlay.IsOk()) << acceptedOverlay.GetError().Message();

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
    EXPECT_TRUE(runtime->ClearOverlayPasses().IsErr());
    EXPECT_TRUE(runtime->ConfigureOverlayPasses({}).IsErr());
    auto overlayRequest = MakeExternalViewRequest();
    overlayRequest.environmentFallback = MakePreviewEnvironmentFallback();
    ASSERT_TRUE(runtime->Extract(snapshot, frameContext, {overlayRequest}).IsOk());
    EXPECT_TRUE(runtime->ClearOverlayPasses().IsErr());
    EXPECT_TRUE(runtime->ConfigureOverlayPasses({}).IsErr());
    const auto persistentAfterExtract =
        runtime->GetPersistentOutput(duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(persistentAfterExtract.has_value());
    ASSERT_TRUE(duct::render::IsValid(*persistentAfterExtract));
    EXPECT_EQ(persistentAfterExtract->format, duct::rhi::Format::R8G8B8A8_UNorm);
    EXPECT_EQ(persistentAfterExtract->extent.width, 1280U);
    EXPECT_EQ(persistentAfterExtract->extent.height, 720U);
    duct::frame_graph::Graph graph;
    duct::rhi::FrameResourceContext frameResource{
        .frameSlot = 0,
        .framesInFlight = 2,
        .frameSerial = serial.Unwrap().value,
    };
    auto primaryInfo = device.GetPresentationTargetInfo(device.PrimaryPresentationTarget());
    ASSERT_TRUE(primaryInfo.IsOk()) << primaryInfo.GetError().Message();
    const duct::rhi::AcquiredPresentationTarget acquiredPrimary[]{
        duct::rhi::AcquiredPresentationTarget{
            .target = device.PrimaryPresentationTarget(),
            .info = primaryInfo.Unwrap(),
        },
    };
    auto build = runtime->BuildFrameGraph(snapshot, frameContext,
                                          duct::render_runtime::FrameGraphContext{
                                              .frameGraph = graph,
                                              .frameResource = frameResource,
                                              .acquiredPresentationTargets = acquiredPrimary,
                                          });
    ASSERT_TRUE(build.IsOk()) << build.GetError().Message();
    EXPECT_TRUE(runtime->ClearOverlayPasses().IsErr());
    EXPECT_TRUE(runtime->ConfigureOverlayPasses({}).IsErr());
    ASSERT_TRUE(graph.Compile().IsOk());
    auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();

    const auto scenePass = FindPassIndexByName(plan, "scene_color/test.swapchain");
    const auto overlayPass = FindPassIndexByName(plan, "test_overlay");
    const auto tonemapPass = FindPassIndexByName(plan, "tonemap/test.swapchain");
    ASSERT_NE(scenePass, duct::frame_graph::kInvalidPassIndex);
    ASSERT_NE(overlayPass, duct::frame_graph::kInvalidPassIndex);
    ASSERT_NE(tonemapPass, duct::frame_graph::kInvalidPassIndex);
    EXPECT_LT(scenePass, tonemapPass);
    EXPECT_LT(tonemapPass, overlayPass);
    EXPECT_EQ(CountPassesByName(plan, "tonemap/test.swapchain"), 1U);
    EXPECT_EQ(CountPassesByName(plan, "indexed_object_mask"), 0U);
    EXPECT_EQ(CountPassesByName(plan, "editor_selection_outline"), 0U);

    const auto publishedSceneColor =
        runtime->GetPublishedSceneColor(duct::render::OutputId{"test.swapchain"});
    const auto publishedSceneDepth =
        runtime->GetPublishedSceneDepth(duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(publishedSceneColor.has_value());
    ASSERT_TRUE(publishedSceneDepth.has_value());
    ASSERT_EQ(overlay->callCount, 1);
    const auto publishedViewport = runtime->GetPublishedDisplayColor({"test.swapchain"});
    ASSERT_TRUE(publishedViewport.has_value());
    EXPECT_EQ(publishedViewport->colorDomain, duct::render::ColorDomain::DisplayAcesUnorm);
    EXPECT_EQ(overlay->seenViewportColor, publishedViewport->texture.resource);
    EXPECT_NE(overlay->seenViewportColor, publishedSceneColor->texture.resource);
    EXPECT_EQ(overlay->seenSceneDepth, publishedSceneDepth->texture.resource);
    EXPECT_NE(overlay->seenViewportColor, duct::frame_graph::kInvalidResourceHandle);
    EXPECT_NE(overlay->seenSceneDepth, duct::frame_graph::kInvalidResourceHandle);
    EXPECT_EQ(overlay->seenWidth, 1280U);
    EXPECT_EQ(overlay->seenHeight, 720U);
    EXPECT_EQ(overlay->seenViewportColorFormat, duct::rhi::Format::R8G8B8A8_UNorm);
    EXPECT_TRUE(duct::rhi::IsDepthFormat(overlay->seenSceneDepthFormat));
    EXPECT_EQ(publishedSceneColor->colorDomain, duct::render::ColorDomain::SceneLinearHdr);

    const auto sceneDepthUses = duct::frame_graph::GetDepthAttachments(plan.passes[scenePass]);
    ASSERT_EQ(sceneDepthUses.size(), 1U);
    EXPECT_EQ(sceneDepthUses[0].storeOp, duct::rhi::StoreOp::Store);

    const auto overlayDepthUses = duct::frame_graph::GetDepthAttachments(plan.passes[overlayPass]);
    ASSERT_EQ(overlayDepthUses.size(), 1U);
    EXPECT_EQ(overlayDepthUses[0].kind, duct::frame_graph::UseKind::DepthReadAttachment);
    EXPECT_EQ(overlayDepthUses[0].state, duct::rhi::ResourceState::DepthRead);

    duct::frame_graph::Graph foreignGraph;
    ASSERT_TRUE(foreignGraph.Compile().IsOk());
    auto foreignPhysicalization = runtime->PhysicalizeFrameGraph(foreignGraph, frameResource, {});
    ASSERT_TRUE(foreignPhysicalization.IsErr());
    EXPECT_NE(std::string(foreignPhysicalization.GetError().Message()).find("scope"),
              std::string::npos);
    EXPECT_EQ(
        runtime->GetPublishedSceneColor(duct::render::OutputId{"test.swapchain"})->texture.scope,
        graph.GetBuilder().GetScope());
    graph.Reset();
    ASSERT_TRUE(graph.Compile().IsOk());
    EXPECT_TRUE(runtime->PhysicalizeFrameGraph(graph, frameResource, {}).IsErr());
    EXPECT_TRUE(runtime->GetPersistentOutput(duct::render::OutputId{"test.swapchain"}).has_value());
    EXPECT_EQ(runtime->GetPersistentOutput(duct::render::OutputId{"test.swapchain"})->texture,
              persistentAfterExtract->texture);

    EXPECT_TRUE(runtime->EndFrame(serial.Unwrap(), false).IsOk());
    EXPECT_FALSE(
        runtime->GetPublishedSceneColor(duct::render::OutputId{"test.swapchain"}).has_value());
    EXPECT_FALSE(
        runtime->GetPublishedSceneDepth(duct::render::OutputId{"test.swapchain"}).has_value());
    EXPECT_FALSE(
        runtime->GetPublishedDisplayColor(duct::render::OutputId{"test.swapchain"}).has_value());
    ASSERT_TRUE(runtime->GetPersistentOutput(duct::render::OutputId{"test.swapchain"}).has_value());
    EXPECT_EQ(runtime->GetPersistentOutput(duct::render::OutputId{"test.swapchain"})->texture,
              persistentAfterExtract->texture);
    ASSERT_TRUE(
        frameLifecycle.Abort(frameToken, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(frameLifecycle.RetireFrame(serial.Unwrap()).IsOk());
    ASSERT_TRUE(frameLifecycle.CancelUnsubmittedFrame(serial.Unwrap()).IsOk());

    auto buildFrameAndCheckPlan = [&](auto&& checkPlan) {
        auto nextToken = frameLifecycle.BeginFrame(duct::render::FrameBeginDesc{
            .kind = duct::render::FrameKind::Scene,
            .ownerToken = kTestRenderOwner,
            .outputSet = outputSet,
        });
        ASSERT_TRUE(nextToken.IsOk()) << std::string(nextToken.GetError().Message());
        auto nextFrameToken = std::move(nextToken).Unwrap();
        auto nextSerial = nextFrameToken.GetFrameSerial();
        ASSERT_TRUE(nextSerial.IsOk()) << std::string(nextSerial.GetError().Message());
        auto nextSlot = nextFrameToken.GetFrameSlot();
        ASSERT_TRUE(nextSlot.IsOk()) << std::string(nextSlot.GetError().Message());
        const auto nextSerialValue = nextSerial.Unwrap();
        auto nextSnapshotResult = duct::render::CreateFrameSnapshot(
            duct::render::FrameKind::Scene, nextSerialValue, outputSet, 0.0, 0.0);
        ASSERT_TRUE(nextSnapshotResult.IsOk())
            << std::string(nextSnapshotResult.GetError().Message());
        const auto& nextSnapshot = nextSnapshotResult.Unwrap();
        duct::render::FrameContext nextFrameContext;

        auto begin = runtime->BeginFrame(nextSnapshot, nextFrameToken);
        ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
        auto nextRequest = MakeExternalViewRequest();
        nextRequest.environmentFallback = MakePreviewEnvironmentFallback();
        auto extract = runtime->Extract(nextSnapshot, nextFrameContext, {nextRequest});
        ASSERT_TRUE(extract.IsOk()) << extract.GetError().Message();
        duct::frame_graph::Graph nextGraph;
        duct::rhi::FrameResourceContext nextFrameResource{
            .frameSlot = nextSlot.Unwrap().value,
            .framesInFlight = 2,
            .frameSerial = nextSerialValue.value,
        };
        auto nextBuild =
            runtime->BuildFrameGraph(nextSnapshot, nextFrameContext,
                                     duct::render_runtime::FrameGraphContext{
                                         .frameGraph = nextGraph,
                                         .frameResource = nextFrameResource,
                                         .acquiredPresentationTargets = acquiredPrimary,
                                     });
        ASSERT_TRUE(nextBuild.IsOk()) << nextBuild.GetError().Message();
        ASSERT_TRUE(nextGraph.Compile().IsOk());
        auto nextPlanResult = nextGraph.GetCompilePlan();
        ASSERT_TRUE(nextPlanResult.IsOk()) << nextPlanResult.GetError().Message();
        checkPlan(nextPlanResult.Unwrap().get());
        EXPECT_TRUE(runtime->EndFrame(nextSerialValue, false).IsOk());
        ASSERT_TRUE(
            frameLifecycle.Abort(nextFrameToken, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(frameLifecycle.RetireFrame(nextSerialValue).IsOk());
        ASSERT_TRUE(frameLifecycle.CancelUnsubmittedFrame(nextSerialValue).IsOk());
    };

    ASSERT_TRUE(runtime->ClearOverlayPasses().IsOk());
    buildFrameAndCheckPlan([&](const duct::frame_graph::CompilePlan& clearedPlan) {
        EXPECT_EQ(FindPassIndexByName(clearedPlan, "test_overlay"),
                  duct::frame_graph::kInvalidPassIndex);
        EXPECT_EQ(overlay->callCount, 1);
    });

    auto replacementOverlay = std::make_shared<RecordingOverlayPass>("test_overlay_reconfigured");
    auto replacementInstall = runtime->ConfigureOverlayPasses(
        MakeOverlaySet(replacementOverlay, "duct.test.overlay.reconfigured"));
    ASSERT_TRUE(replacementInstall.IsOk()) << replacementInstall.GetError().Message();
    buildFrameAndCheckPlan([&](const duct::frame_graph::CompilePlan& reconfiguredPlan) {
        EXPECT_EQ(overlay->callCount, 1);
        EXPECT_EQ(replacementOverlay->callCount, 1);
        EXPECT_NE(FindPassIndexByName(reconfiguredPlan, "test_overlay_reconfigured"),
                  duct::frame_graph::kInvalidPassIndex);
    });

    runtime->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, ExtractBeforeBeginFrameDoesNotUpdateWorldOrPublish) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto entity = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    harness.world.GetComponent<duct::scene::Transform>(entity.Unwrap()).Unwrap().get().position =
        duct::math::float3{4.0F, 0.0F, 0.0F};
    const auto before = harness.world.GetComponent<duct::scene::LocalToWorld>(entity.Unwrap())
                            .Unwrap()
                            .get()
                            .matrix;

    duct::render::FrameContext frameContext;
    duct::render::OutputSetDesc outputSet = MakeOutputSet();
    auto snapshotResult = duct::render::CreateFrameSnapshot(
        duct::render::FrameKind::Scene, duct::render::FrameSerial{1}, outputSet, 0.0, 0.0);
    ASSERT_TRUE(snapshotResult.IsOk()) << snapshotResult.GetError().Message();
    auto extract =
        harness.runtime->Extract(snapshotResult.Unwrap(), frameContext, {MakeEcsViewRequest()});
    ASSERT_TRUE(extract.IsErr());
    EXPECT_EQ(extract.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::NoActiveInputs);
    EXPECT_TRUE(duct::math::NearlyEqual(
        harness.world.GetComponent<duct::scene::LocalToWorld>(entity.Unwrap())
            .Unwrap()
            .get()
            .matrix,
        before));
    auto published = harness.runtime->ReadPublishedFrame(duct::render::FrameSerial{1},
                                                         duct::render::OutputId{"test.swapchain"});
    EXPECT_TRUE(published.IsErr());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, ExpiredTokenAndDuplicateExtractDoNotRepublish) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto entity = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    harness.world.GetComponent<duct::scene::Transform>(entity.Unwrap()).Unwrap().get().position =
        duct::math::float3{2.0F, 0.0F, 0.0F};

    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    duct::render::FrameContext frameContext;
    auto expired = harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()});
    ASSERT_TRUE(expired.IsErr());
    const auto afterExpired = harness.world.GetComponent<duct::scene::LocalToWorld>(entity.Unwrap())
                                  .Unwrap()
                                  .get()
                                  .matrix;
    EXPECT_TRUE(duct::math::NearlyEqual(afterExpired, duct::math::float4x4::Identity()));
    EXPECT_TRUE(harness.runtime
                    ->ReadPublishedFrame(snapshot.serial, duct::render::OutputId{"test.swapchain"})
                    .IsErr());
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::AwaitingInputs);

    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());

    auto second = harness.BeginSceneFrame();
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    auto [secondToken, secondSnapshot] = std::move(second).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(secondSnapshot, secondToken).IsOk());
    auto firstExtract =
        harness.runtime->Extract(secondSnapshot, frameContext, {MakeEcsViewRequest()});
    ASSERT_TRUE(firstExtract.IsOk()) << firstExtract.GetError().Message();
    harness.world.GetComponent<duct::scene::Transform>(entity.Unwrap()).Unwrap().get().position =
        duct::math::float3{9.0F, 0.0F, 0.0F};
    auto duplicate = harness.runtime->Extract(secondSnapshot, frameContext, {MakeEcsViewRequest()});
    ASSERT_TRUE(duplicate.IsErr());
    EXPECT_EQ(duplicate.GetError().Code(), duct::ErrorCode::InvalidState);
    auto published = harness.runtime->ReadPublishedFrame(secondSnapshot.serial,
                                                         duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
    EXPECT_TRUE(harness.runtime->EndFrame(secondSnapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(secondToken, duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(secondSnapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, DeviceLossInvalidateClearsPublishedFrameWithoutEndFrame) {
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
    ASSERT_TRUE(harness.runtime
                    ->ReadPublishedFrame(snapshot.serial, duct::render::OutputId{"test.swapchain"})
                    .IsOk());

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
    ASSERT_TRUE(harness.runtime->GetPublishedDisplayColor(duct::render::OutputId{"test.swapchain"})
                    .has_value());

    harness.runtime->InvalidateFrameInputs();
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::NoActiveInputs);
    EXPECT_TRUE(harness.runtime
                    ->ReadPublishedFrame(snapshot.serial, duct::render::OutputId{"test.swapchain"})
                    .IsErr());
    EXPECT_EQ(harness.runtime->GetFrameDiagnostics().preparedGeometryCount, 0U);
    EXPECT_EQ(harness.runtime->GetFrameDiagnostics().objectMask.requestedEntityCount, 0U);
    EXPECT_FALSE(harness.runtime->GetPublishedSceneColor(duct::render::OutputId{"test.swapchain"})
                     .has_value());
    EXPECT_FALSE(harness.runtime->GetPublishedSceneDepth(duct::render::OutputId{"test.swapchain"})
                     .has_value());
    EXPECT_FALSE(harness.runtime->GetPublishedDisplayColor(duct::render::OutputId{"test.swapchain"})
                     .has_value());

    ASSERT_TRUE(harness.lifecycle->Abort(token, duct::render::FrameAbortReason::DeviceLost).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, RejectsMismatchedExtentAndIllegalBeginFramePreservesActiveInputs) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::AwaitingInputs);
    auto duplicateBegin = harness.runtime->BeginFrame(snapshot, token);
    ASSERT_TRUE(duplicateBegin.IsErr());
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::AwaitingInputs);

    duct::render::FrameContext frameContext;
    auto mismatched =
        harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest(640, 360)});
    ASSERT_TRUE(mismatched.IsErr());
    EXPECT_NE(std::string(mismatched.GetError().Message()).find("extent"), std::string::npos);
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::AwaitingInputs);
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, ObjectMaskRequestIsCopiedBeforeExtract) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    auto request = MakeExternalViewRequest();
    request.environmentFallback = MakePreviewEnvironmentFallback();
    request.objectMask.selectedSceneEntityIds = {duct::core::SceneEntityId{10, 20}};
    auto extract = harness.runtime->Extract(snapshot, frameContext, {request});
    request.objectMask.selectedSceneEntityIds.clear();
    ASSERT_TRUE(extract.IsOk()) << extract.GetError().Message();
    EXPECT_EQ(harness.runtime->GetFrameDiagnostics().objectMask.requestedEntityCount, 1U);
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, FailedBuildClearsObjectMaskRequest) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    auto request = MakeExternalViewRequest();
    request.environmentFallback = MakePreviewEnvironmentFallback();
    request.objectMask.selectedSceneEntityIds = {duct::core::SceneEntityId{10, 20}};
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {request}).IsOk());
    EXPECT_EQ(harness.runtime->GetFrameDiagnostics().objectMask.requestedEntityCount, 1U);

    duct::frame_graph::Graph graph;
    auto failedBuild = harness.runtime->BuildFrameGraph(snapshot, frameContext,
                                                        duct::render_runtime::FrameGraphContext{
                                                            .frameGraph = graph,
                                                        });
    ASSERT_TRUE(failedBuild.IsErr());
    EXPECT_EQ(harness.runtime->GetFrameDiagnostics().objectMask.requestedEntityCount, 0U);

    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());

    auto nextBegun = harness.BeginSceneFrame();
    ASSERT_TRUE(nextBegun.IsOk()) << nextBegun.GetError().Message();
    auto [nextToken, nextSnapshot] = std::move(nextBegun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(nextSnapshot, nextToken).IsOk());
    auto emptyRequest = MakeExternalViewRequest();
    emptyRequest.environmentFallback = MakePreviewEnvironmentFallback();
    ASSERT_TRUE(harness.runtime->Extract(nextSnapshot, frameContext, {emptyRequest}).IsOk());
    EXPECT_EQ(harness.runtime->GetFrameDiagnostics().objectMask.requestedEntityCount, 0U);
    ASSERT_TRUE(harness.runtime->EndFrame(nextSnapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(nextToken, duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(nextSnapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, ExtractRejectsUnknownOutputIdWithoutConsumingFrame) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());

    duct::render::FrameContext frameContext;
    auto unknownOutput = MakeEcsViewRequest();
    unknownOutput.outputId = duct::render::OutputId{"scene.unknown"};
    auto rejected = harness.runtime->Extract(snapshot, frameContext, {unknownOutput});
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(rejected.GetError().Message()).find("not in the active snapshot"),
              std::string::npos);
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::AwaitingInputs)
        << "a rejected output id must leave the frame available for a corrected request";

    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsOk())
        << "the corrected request must still consume the same frame";
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, BeginFrameRejectsExpiredTokenAndNextFrameStillBegins) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());

    auto stale = harness.runtime->BeginFrame(snapshot, token);
    ASSERT_TRUE(stale.IsErr());
    EXPECT_EQ(stale.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::NoActiveInputs)
        << "a rejected stale token must not occupy the input slot";

    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());

    auto next = harness.BeginSceneFrame();
    ASSERT_TRUE(next.IsOk()) << next.GetError().Message();
    auto [nextToken, nextSnapshot] = std::move(next).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(nextSnapshot, nextToken).IsOk());
    duct::render::FrameContext frameContext;
    ASSERT_TRUE(
        harness.runtime->Extract(nextSnapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    ASSERT_TRUE(harness.runtime->EndFrame(nextSnapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(nextToken, duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(nextSnapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, EndFrameIsSingleShotAndNextFrameStillBegins) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());

    auto repeated = harness.runtime->EndFrame(snapshot.serial, false);
    ASSERT_TRUE(repeated.IsErr());
    EXPECT_EQ(repeated.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::NoActiveInputs);

    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());

    auto next = harness.BeginSceneFrame();
    ASSERT_TRUE(next.IsOk()) << next.GetError().Message();
    auto [nextToken, nextSnapshot] = std::move(next).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(nextSnapshot, nextToken).IsOk());
    ASSERT_TRUE(
        harness.runtime->Extract(nextSnapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    ASSERT_TRUE(harness.runtime->EndFrame(nextSnapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(nextToken, duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(nextSnapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, WrongEndSerialPreservesCurrentFrame) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    duct::render::FrameContext frameContext;
    std::vector<duct::render::FrameSerial> serials;
    for (int i = 0; i < 1; ++i) {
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
        const auto wrong = harness.runtime->EndFrame({.value = snapshot.serial.value + 1}, false);
        EXPECT_TRUE(wrong.IsErr());
        EXPECT_TRUE(harness.runtime->EndFrame(snapshot.serial, true).IsErr());
        EXPECT_TRUE(
            harness.runtime
                ->ReadPublishedFrame(snapshot.serial, duct::render::OutputId{"test.swapchain"})
                .IsOk());
        EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::Prepared);
        serials.push_back(snapshot.serial);
        ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
        ASSERT_TRUE(
            harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
        ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    }
    ASSERT_EQ(serials.size(), 1U);
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, ResultEntrypointsAfterShutdownRejectSafely) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    harness.runtime->Shutdown();
    EXPECT_EQ(harness.runtime->ConfigureOverlayPasses({}).GetError().Code(),
              duct::ErrorCode::NotInitialized);
    EXPECT_EQ(harness.runtime->ClearOverlayPasses().GetError().Code(),
              duct::ErrorCode::NotInitialized);
    EXPECT_EQ(harness.runtime->EndFrame({.value = 1}, false).GetError().Code(),
              duct::ErrorCode::NotInitialized);
    EXPECT_TRUE(harness.runtime->BindFrameLifecycle(*harness.lifecycle).IsErr());
    harness.runtime->OnFramebufferResized(10, 10);
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, OverlayReplacementRetiresGpuWorkBeforeReleasingOwnership) {
    class Waiter final : public duct::render::IFrameRetirementWaiter {
      public:
        std::weak_ptr<duct::render::OverlayPass> overlay;
        bool allowCompletion = false;
        int calls = 0;
        auto WaitForFrameRetirement(duct::render::FrameSerial) -> duct::Result<void> override {
            ++calls;
            EXPECT_FALSE(overlay.expired());
            if (!allowCompletion) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidState,
                                               "GPU completion pending",
                                               duct::ErrorSubsystem::Rendering);
            }
            return duct::Result<void>::Ok();
        }
    } waiter;
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false, &waiter,
                                      duct::render_runtime::ViewportOutput::ViewportTexture));
    auto overlay = std::make_shared<RecordingOverlayPass>();
    waiter.overlay = overlay;
    ASSERT_TRUE(harness.runtime
                    ->ConfigureOverlayPasses({.passes = {{.id = "retirement",
                                                          .readsSceneDepth = false,
                                                          .pass = std::move(overlay)}}})
                    .IsOk());
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk());
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.lifecycle->AcquireOutputs(token).IsOk());
    ASSERT_TRUE(harness.lifecycle->BeginGraphBuild(token).IsOk());
    ASSERT_TRUE(harness.lifecycle->PrepareSubmission(token).IsOk());
    ASSERT_TRUE(harness.lifecycle->ConfirmGpuSubmission(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->Present().IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    EXPECT_TRUE(harness.runtime->ClearOverlayPasses().IsErr());
    EXPECT_FALSE(waiter.overlay.expired());
    EXPECT_EQ(harness.lifecycle->InFlightCount(), 1U);
    waiter.allowCompletion = true;
    ASSERT_TRUE(harness.runtime->ClearOverlayPasses().IsOk());
    EXPECT_EQ(waiter.calls, 2);
    EXPECT_EQ(harness.lifecycle->InFlightCount(), 0U);
    EXPECT_TRUE(waiter.overlay.expired());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, RecordedOverlaySurvivesRejectedClearAndExecutesWithUniqueOwnership) {
    class CallbackOverlay final : public duct::render::OverlayPass {
      public:
        CallbackOverlay(int& observed, int& destroyed)
            : observed_(observed), destroyed_(destroyed) {}
        ~CallbackOverlay() override { ++destroyed_; }
        auto Build(duct::render::OverlayFrameContext& context) -> duct::Result<void> override {
            return context.frameGraph.GetBuilder().BeginPass(
                "owned_callback", duct::frame_graph::PassType::Graphics,
                [this](duct::frame_graph::ExecuteContext&) {
                    observed_ += value_;
                    return duct::Result<void>::Ok();
                },
                {.hasSideEffects = true});
        }

      private:
        int& observed_;
        int& destroyed_;
        int value_ = 17;
    };
    int observed = 0;
    int destroyed = 0;
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false, nullptr,
                                      duct::render_runtime::ViewportOutput::ViewportTexture));
    auto overlay = std::make_shared<CallbackOverlay>(observed, destroyed);
    std::weak_ptr<CallbackOverlay> weak = overlay;
    ASSERT_TRUE(harness.runtime
                    ->ConfigureOverlayPasses({.passes = {{.id = "owned_callback",
                                                          .readsSceneDepth = false,
                                                          .pass = std::move(overlay)}}})
                    .IsOk());
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk());
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext context;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, context, {MakeExternalViewRequest()}).IsOk());
    duct::frame_graph::Graph graph;
    const duct::rhi::FrameResourceContext frame{
        .frameSlot = token.GetFrameSlot().Unwrap().value,
        .framesInFlight = 2,
        .frameSerial = snapshot.serial.value,
    };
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
    ASSERT_TRUE(harness.runtime->ClearOverlayPasses().IsErr());
    EXPECT_FALSE(weak.expired());
    EXPECT_EQ(destroyed, 0);
    ASSERT_TRUE(graph.Compile().IsOk());
    auto retirement = harness.device.IssueCompletedRetirementToken(
        duct::rhi::GpuQueueClass::Graphics, "unsubmitted_callback_frame");
    ASSERT_TRUE(retirement.IsOk());
    auto physical = harness.runtime->PhysicalizeFrameGraph(graph, frame, retirement.Unwrap());
    ASSERT_TRUE(physical.IsOk()) << physical.GetError().Message();
    duct::tests::rendering::MockCommandList commands;
    auto executed = graph.Execute(harness.device, commands, physical.Unwrap());
    ASSERT_TRUE(executed.IsOk()) << executed.GetError().Message();
    EXPECT_EQ(observed, 17);
    ASSERT_TRUE(harness.runtime->AbortPhysicalizedFrame(frame, retirement.Unwrap()).IsOk());
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.runtime->ClearOverlayPasses().IsOk());
    EXPECT_FALSE(weak.expired());
    EXPECT_EQ(destroyed, 0);
    graph.Reset();
    EXPECT_TRUE(weak.expired());
    EXPECT_EQ(destroyed, 1);
    harness.Shutdown();
}

} // namespace duct::tests::rendering::runtime_fixture
