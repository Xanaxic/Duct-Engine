// Integration test: Scene Renderer v0 through the full render frame path.
// Platform -> Window -> RHI Device -> render_runtime RenderRuntimeInstance -> FrameGraph -> Submit
// -> Present.
//
// Returns a structured GPU test outcome so GTest XML distinguishes environment skips from passes.

#include "engine/application/engine_context.h"
#include "engine/application/engine_resources.h"
#include "engine/camera/camera_system.h"
#include "engine/core/error/result.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_environment.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/camera_view.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/gpu_test_helpers.h"
#include "tests/shared/rendering/presentation_clear_frame.h"
#include "tests/shared/rendering/preview_sample_scene.h"

#include <gtest/gtest.h>

#include <cstdio>

#include <memory>
#include <optional>

#include <string>

#include <string_view>

#include <utility>

#include <vector>

#ifndef DUCT_SHADER_DIR
#define DUCT_SHADER_DIR "../../../../shaders"
#endif

#ifndef DUCT_ENGINE_RESOURCE_DIR
#define DUCT_ENGINE_RESOURCE_DIR "../../../../resources/engine"
#endif

namespace {

constexpr duct::render::OwnerThreadToken kTestRenderOwner{1};

[[nodiscard]] auto ToRenderRuntimeContext(duct::app::EngineContext& context)
    -> duct::render_runtime::RenderRuntimeContext {
    return duct::render_runtime::RenderRuntimeContext{
        .rhiDevice = context.rhiDevice,
        .primaryPresentationTarget = context.primaryPresentationTarget,
        .gpuRuntime = context.gpuRuntime,
        .vfs = context.vfs,
        .assetRegistry = context.assetRegistry,
        .resourceRegistry = context.resourceRegistry,
        .world = context.world,
        .sceneWorld = context.sceneWorld,
        .computeWorldTransforms = context.computeWorldTransforms,
        .cameraSystem = context.cameraSystem,
        .jobSystem = context.jobSystem,
    };
}

struct RuntimePipelineRegistration {
    duct::render_runtime::RenderRuntimePipelineRegistry registry;
};

[[nodiscard]] auto CreateForwardPipelineRegistration()
    -> duct::Result<RuntimePipelineRegistration> {
    RuntimePipelineRegistration registration;
    auto forwardProvider =
        duct::render_pipeline_forward_runtime::CreateForwardRenderRuntimeProvider();
    auto registerResult = registration.registry.Register(std::move(forwardProvider));
    if (registerResult.IsErr()) {
        return duct::PropagateError(std::move(registerResult).TakeError(),
                                    "forward runtime provider registration failed");
    }
    return duct::Result<RuntimePipelineRegistration>::Ok(std::move(registration));
}

template <typename T> void PrintResultError(std::string_view step, const duct::Result<T>& result) {
    const auto msg = result.GetError().Message();
    std::printf("[FAIL] %.*s: ErrorCode=%u message=%.*s\n", static_cast<int>(step.size()),
                step.data(), static_cast<unsigned>(result.GetError().Code()),
                static_cast<int>(msg.size()), msg.data());
}

void PrintResultError(std::string_view step, const duct::Result<void>& result) {
    const auto msg = result.GetError().Message();
    std::printf("[FAIL] %.*s: ErrorCode=%u message=%.*s\n", static_cast<int>(step.size()),
                step.data(), static_cast<unsigned>(result.GetError().Code()),
                static_cast<int>(msg.size()), msg.data());
}

auto MountEngineResources(duct::io::VFS& vfs, duct::resource::AssetRegistry& assets)
    -> duct::Result<void> {
    return duct::app::MountEngineResourcesAndRegisterBuiltinAssets(assets, vfs,
                                                                   DUCT_ENGINE_RESOURCE_DIR);
}

[[nodiscard]] bool IsShaderConfigError(duct::ErrorCode code) {
    return code == duct::ErrorCode::FileNotFound || code == duct::ErrorCode::FileCorrupted;
}

[[nodiscard]] auto MakeTestOutputSet() -> duct::render::RenderOutputSetDesc {
    duct::render::RenderOutputSetDesc outputSet;
    outputSet.outputs.push_back(duct::render::RenderOutputDesc{
        .outputId = duct::render::RenderOutputId{"test.swapchain"},
        .surfaceId = duct::render::RenderSurfaceId{"test.surface"},
        .kind = duct::render::RenderOutputKind::Swapchain,
        .format = duct::rhi::Format::B8G8R8A8_UNorm,
        .extent = duct::render::RenderExtent2D{.width = 800, .height = 600},
        .extentPolicy = duct::render::RenderViewportExtentPolicy::SameFrameLayoutResolved,
    });
    return outputSet;
}

[[nodiscard]] auto MakeSceneViewRequest(duct::render_runtime::RenderViewCamera camera,
                                        std::uint32_t width = 800, std::uint32_t height = 600)
    -> duct::render_runtime::RenderViewRequest {
    return duct::render_runtime::RenderViewRequest{
        .outputId = duct::render::RenderOutputId{"test.swapchain"},
        .frameKind = duct::render::RenderFrameKind::Scene,
        .camera = std::move(camera),
        .extent = duct::render::RenderExtent2D{.width = width, .height = height},
        .clearColor = duct::rhi::ClearColor{0.0F, 0.0F, 0.0F, 1.0F},
        .environmentFallback = std::nullopt,
        .objectMask = {},
    };
}

struct TestRuntimeFrame {
    duct::render::RenderFrameLifecycle* lifecycle = nullptr;
    duct::render::FrameToken token;
    duct::render::RenderFrameSerial serial;
    duct::render::RenderFrameSnapshot snapshot;
    duct::render::FrameContext frameContext;
};

[[nodiscard]] auto CreateTestRuntimeLifecycle() -> duct::Result<duct::render::RenderFrameLifecycle> {
    return duct::render::RenderFrameLifecycle::Create(duct::render::RenderFrameLifecycleDesc{
        .framesInFlight =
            duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kTestRenderOwner,
    });
}

[[nodiscard]] auto BeginTestRuntimeFrame(duct::render::RenderFrameLifecycle& lifecycle,
                                         duct::render::RenderFrameKind kind)
    -> duct::Result<TestRuntimeFrame> {
    auto outputSet = MakeTestOutputSet();
    auto tokenResult = lifecycle.BeginFrame(duct::render::RenderFrameBeginDesc{
        .kind = kind,
        .ownerToken = kTestRenderOwner,
        .outputSet = outputSet,
    });
    if (tokenResult.IsErr()) {
        return duct::Result<TestRuntimeFrame>::Err(std::move(tokenResult).TakeError());
    }
    auto token = std::move(tokenResult).Unwrap();
    auto serialResult = token.GetFrameSerial();
    if (serialResult.IsErr()) {
        return duct::Result<TestRuntimeFrame>::Err(std::move(serialResult).TakeError());
    }
    auto snapshotResult =
        duct::render::CreateRenderFrameSnapshot(kind, serialResult.Unwrap(), outputSet, 0.0, 0.0);
    if (snapshotResult.IsErr()) {
        return duct::Result<TestRuntimeFrame>::Err(std::move(snapshotResult).TakeError());
    }

    return duct::Result<TestRuntimeFrame>::Ok(TestRuntimeFrame{
        .lifecycle = &lifecycle,
        .token = std::move(token),
        .serial = serialResult.Unwrap(),
        .snapshot = std::move(snapshotResult).Unwrap(),
        .frameContext = duct::render::FrameContext{},
    });
}

[[nodiscard]] auto BeginTestRuntimeFrameGraph(TestRuntimeFrame& frame) -> duct::Result<void> {
    auto acquire = frame.lifecycle->AcquireOutputs(frame.token);
    if (acquire.IsErr()) {
        return duct::Result<void>::Err(std::move(acquire).TakeError());
    }
    auto graphBegin = frame.lifecycle->BeginGraphBuild(frame.token);
    if (graphBegin.IsErr()) {
        return duct::Result<void>::Err(std::move(graphBegin).TakeError());
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto AbortTestRuntimeFrame(duct::render_runtime::RenderRuntimeInstance& runtime,
                                         TestRuntimeFrame& frame) -> duct::Result<void> {
    auto runtimeEnd = runtime.EndFrame(frame.serial, false);
    if (runtimeEnd.IsErr()) {
        return duct::Result<void>::Err(std::move(runtimeEnd).TakeError());
    }

    auto abort =
        frame.lifecycle->Abort(frame.token, duct::render::RenderFrameAbortReason::ValidationFailed);
    if (abort.IsErr()) {
        return duct::Result<void>::Err(std::move(abort).TakeError());
    }

    auto retire = frame.lifecycle->RetireFrame(frame.serial);
    if (retire.IsErr()) {
        return duct::Result<void>::Err(std::move(retire).TakeError());
    }
    auto canceled = frame.lifecycle->CancelUnsubmittedFrame(frame.serial);
    if (canceled.IsErr()) {
        return duct::Result<void>::Err(std::move(canceled).TakeError());
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto SubmitTestRuntimeFrame(duct::render_runtime::RenderRuntimeInstance& runtime,
                                          TestRuntimeFrame& frame) -> duct::Result<void> {
    auto prepare = frame.lifecycle->PrepareSubmission(frame.token);
    if (prepare.IsErr()) {
        return duct::Result<void>::Err(std::move(prepare).TakeError());
    }
    auto confirm = frame.lifecycle->ConfirmGpuSubmission(frame.serial);
    if (confirm.IsErr()) {
        return duct::Result<void>::Err(std::move(confirm).TakeError());
    }
    auto runtimeEnd = runtime.EndFrame(frame.serial, true);
    if (runtimeEnd.IsErr()) {
        return duct::Result<void>::Err(std::move(runtimeEnd).TakeError());
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto PresentAndRetireSubmittedTestRuntimeFrame(TestRuntimeFrame& frame)
    -> duct::Result<void> {
    auto present = frame.lifecycle->Present();
    if (present.IsErr()) {
        return duct::Result<void>::Err(std::move(present).TakeError());
    }
    auto retire = frame.lifecycle->RetireFrame(frame.serial);
    if (retire.IsErr()) {
        return duct::Result<void>::Err(std::move(retire).TakeError());
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto MarkSubmittedTestRuntimeFrameGpuRetired(TestRuntimeFrame& frame)
    -> duct::Result<void> {
    auto retired = frame.lifecycle->MarkGpuFenceRetired(frame.serial);
    if (retired.IsErr()) {
        return duct::Result<void>::Err(std::move(retired).TakeError());
    }
    return duct::Result<void>::Ok();
}

auto FindPass(const duct::frame_graph::FrameGraphCompilePlan& plan, std::string_view name)
    -> const duct::frame_graph::FrameGraphPassRecord* {
    for (const auto& pass : plan.passes) {
        if (pass.name == name) {
            return &pass;
        }
    }
    return nullptr;
}

auto FindResource(const duct::frame_graph::FrameGraphCompilePlan& plan,
                  duct::frame_graph::ResourceHandle handle)
    -> const duct::frame_graph::FrameGraphResourceRecord* {
    for (const auto& resource : plan.resources) {
        if (resource.handle == handle) {
            return &resource;
        }
    }
    return nullptr;
}

auto ValidateScenePreviewCompilePlan(const duct::frame_graph::FrameGraphCompilePlan& plan,
                                     duct::rhi::PresentationTargetHandle expectedPresentationTarget)
    -> duct::Result<void> {
    const auto* sceneColor = FindPass(plan, "scene_color");
    if (sceneColor == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "compile plan missing scene_color pass",
                                       duct::ErrorSubsystem::Rendering);
    }
    const auto* tonemap = FindPass(plan, "tonemap");
    if (tonemap == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "compile plan missing tonemap pass",
                                       duct::ErrorSubsystem::Rendering);
    }
    const auto sceneColorAttachments = duct::frame_graph::GetColorAttachments(*sceneColor);
    const auto sceneDepthAttachments = duct::frame_graph::GetDepthAttachments(*sceneColor);
    if (sceneColorAttachments.empty() || sceneDepthAttachments.empty()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "scene_color pass must declare color and depth attachments",
                                       duct::ErrorSubsystem::Rendering);
    }

    const auto sceneColorResource = sceneColorAttachments[0].resource;
    bool tonemapReadsSceneColor = false;
    for (const auto& read : duct::frame_graph::GetReads(*tonemap)) {
        tonemapReadsSceneColor = tonemapReadsSceneColor ||
                                 (read.resource == sceneColorResource &&
                                  read.state == duct::frame_graph::FrameResourceState::ShaderRead);
    }
    if (!tonemapReadsSceneColor) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "tonemap pass must declare ShaderRead access to SceneColor",
                                       duct::ErrorSubsystem::Rendering);
    }
    const auto tonemapColorAttachments = duct::frame_graph::GetColorAttachments(*tonemap);
    if (tonemapColorAttachments.empty()) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "tonemap pass must declare a presentation-target color attachment",
            duct::ErrorSubsystem::Rendering);
    }
    const auto* presentationOutput = FindResource(plan, tonemapColorAttachments[0].resource);
    if (presentationOutput == nullptr ||
        presentationOutput->kind !=
            duct::frame_graph::FrameGraphResourceKind::ImportedPresentationTarget ||
        presentationOutput->presentationTarget != expectedPresentationTarget ||
        presentationOutput->importedOwnership !=
            duct::frame_graph::ImportedResourceOwnership::PresentationTarget ||
        presentationOutput->outputKind != duct::frame_graph::FrameOutputKind::PresentationTarget ||
        presentationOutput->outputPolicy != duct::frame_graph::FrameOutputPolicy::DirectPresent ||
        presentationOutput->finalState != duct::frame_graph::FrameResourceState::Present) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "tonemap pass must target the acquired primary presentation output",
            duct::ErrorSubsystem::Rendering);
    }

    const auto* sceneColorRecord = FindResource(plan, sceneColorResource);
    if (sceneColorRecord == nullptr ||
        sceneColorRecord->firstWriterPassIndex != sceneColor->passIndex ||
        sceneColorRecord->lastReaderPassIndex != tonemap->passIndex) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "SceneColor resource must record scene_color producer and tonemap consumer",
            duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto BindAndBeginSceneFrame(duct::render_runtime::RenderRuntimeInstance& runtime,
                                          TestRuntimeFrame& frame) -> duct::Result<void> {
    return runtime.BeginFrame(frame.snapshot, frame.token);
}

auto CountVisibleRenderableEntities(duct::ecs::World& world) -> std::uint32_t {
    std::uint32_t visibleCount = 0;
    world.ForEachEntityWith<duct::scene::MeshRenderer>(
        [&](duct::ecs::EntityHandle, const duct::scene::MeshRenderer& meshRenderer) {
            if (meshRenderer.visible) {
                ++visibleCount;
            }
        });
    return visibleCount;
}

auto ValidateScenePreviewHasNoDefaultEnvironment(duct::ecs::World& world) -> duct::Result<void> {
    std::uint32_t environmentComponentCount = 0;
    std::uint32_t activeEnvironmentComponentCount = 0;
    world.ForEachEntityWith<duct::scene::EnvironmentComponent>(
        [&](duct::ecs::EntityHandle, const duct::scene::EnvironmentComponent& environment) {
            ++environmentComponentCount;
            if (environment.isActive) {
                ++activeEnvironmentComponentCount;
            }
        });

    if (environmentComponentCount != 0) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "scene preview bootstrap must not create EnvironmentComponent instances",
            duct::ErrorSubsystem::Rendering);
    }
    if (activeEnvironmentComponentCount != 0) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "scene preview bootstrap must not create active EnvironmentComponent instances",
            duct::ErrorSubsystem::Rendering);
    }

    auto environmentDataResult = world.GetSingleton<duct::scene_renderer::RenderEnvironmentData>();
    if (environmentDataResult.IsErr()) {
        return duct::PropagateError(std::move(environmentDataResult).TakeError(),
                                    "scene preview missing RenderEnvironmentData after Tick");
    }

    const auto& environmentData = environmentDataResult.Unwrap().get();
    if (environmentData.hasEnvironment ||
        environmentData.status != duct::scene_renderer::RenderEnvironmentStatus::NoEnvironment ||
        environmentData.activeEnvironmentCount != 0 || !environmentData.environment.IsNull()) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "scene preview default sample must keep RenderEnvironmentData in no-environment state",
            duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<void>::Ok();
}

auto MakeExternalCameraView() -> duct::Result<duct::scene::SceneCameraView> {
    auto viewMatrix = duct::math::float4x4::TryLookAt(duct::math::float3{0.0F, 2.0F, -6.0F},
                                                      duct::math::float3{0.0F, 0.0F, 0.0F},
                                                      duct::math::float3{0.0F, 1.0F, 0.0F});
    if (viewMatrix.IsErr()) {
        return duct::Result<duct::scene::SceneCameraView>::Err(std::move(viewMatrix).TakeError());
    }

    auto projectionMatrix =
        duct::math::float4x4::TryPerspective(duct::math::kPi / 3.0F, 16.0F / 9.0F, 0.1F, 100.0F);
    if (projectionMatrix.IsErr()) {
        return duct::Result<duct::scene::SceneCameraView>::Err(
            std::move(projectionMatrix).TakeError());
    }

    duct::scene::SceneCameraView view;
    view.hasActiveCamera = true;
    view.viewMatrix = viewMatrix.Unwrap();
    view.projectionMatrix = projectionMatrix.Unwrap();
    view.viewProjectionMatrix = view.projectionMatrix * view.viewMatrix;
    view.cameraPosition = duct::math::float3{0.0F, 2.0F, -6.0F};
    return duct::Result<duct::scene::SceneCameraView>::Ok(view);
}

auto RunExternalCameraModeChecks(duct::app::EngineContext baseContext, const std::string& shaderDir)
    -> int {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms computeTransforms(world);

    duct::app::EngineContext context = baseContext;
    context.world = &world;
    context.sceneWorld = &sceneWorld;
    context.computeWorldTransforms = &computeTransforms;
    context.cameraSystem = nullptr;

    duct::render_runtime::RenderRuntimeCreateOptions options;
    options.output = duct::render_runtime::RuntimeViewportOutput::Swapchain;
    options.cameraSource = duct::render_runtime::RuntimeCameraSource::ExternalSceneCameraView;
    options.environmentPolicy = duct::render_runtime::RuntimeEnvironmentPolicy::AllowNoEnvironment;

    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(shaderDir);
    if (shaderLibrary.IsErr()) {
        PrintResultError("ShaderLibrary::LoadFromPackageRoot external", shaderLibrary);
        return IsShaderConfigError(shaderLibrary.GetError().Code()) ? 2 : 1;
    }
    auto shaderService = std::move(shaderLibrary).Unwrap();
    auto pipelineRegistrationResult = CreateForwardPipelineRegistration();
    if (pipelineRegistrationResult.IsErr()) {
        PrintResultError("CreateForwardPipelineRegistration external", pipelineRegistrationResult);
        return 1;
    }
    auto pipelineRegistration = std::move(pipelineRegistrationResult).Unwrap();

    auto runtimeContext = ToRenderRuntimeContext(context);
    auto scenePathResult = duct::render_runtime::RenderRuntimeInstance::Create(
        duct::render_runtime::RenderRuntimeCreateDesc{
            .context = runtimeContext,
            .shaderLibrary = shaderService,
            .options = options,
            .pipelineId = duct::render_pipeline_forward::kForwardRenderPipelineId,
            .pipelineRegistry = &pipelineRegistration.registry,
        });
    if (scenePathResult.IsErr()) {
        PrintResultError("RenderRuntimeInstance::Create external", scenePathResult);
        return IsShaderConfigError(scenePathResult.GetError().Code()) ? 2 : 1;
    }
    auto scenePath = std::move(scenePathResult).Unwrap();
    auto lifecycleResult = CreateTestRuntimeLifecycle();
    if (lifecycleResult.IsErr()) {
        PrintResultError("CreateTestRuntimeLifecycle external", lifecycleResult);
        scenePath->Shutdown();
        return 1;
    }
    auto lifecycle = std::move(lifecycleResult).Unwrap();
    auto bindLifecycle = scenePath->BindFrameLifecycle(lifecycle);
    if (bindLifecycle.IsErr()) {
        PrintResultError("BindFrameLifecycle external", bindLifecycle);
        scenePath->Shutdown();
        return 1;
    }

    if (world.GetEntityCount() != 0) {
        std::printf("[FAIL] ExternalSceneCameraView mode must not bootstrap scene entities\n");
        scenePath->Shutdown();
        return 1;
    }

    auto view = MakeExternalCameraView();
    if (view.IsErr()) {
        PrintResultError("MakeExternalCameraView", view);
        scenePath->Shutdown();
        return 1;
    }
    auto activeFrameResult = BeginTestRuntimeFrame(lifecycle, duct::render::RenderFrameKind::Scene);
    if (activeFrameResult.IsErr()) {
        PrintResultError("BeginTestRuntimeFrame external active", activeFrameResult);
        scenePath->Shutdown();
        return 1;
    }
    auto activeFrame = std::move(activeFrameResult).Unwrap();
    auto beginFrame = BindAndBeginSceneFrame(*scenePath, activeFrame);
    if (beginFrame.IsErr()) {
        PrintResultError("RenderRuntimeInstance::BeginFrame external active", beginFrame);
        scenePath->Shutdown();
        return 1;
    }
    auto activeRequest = MakeSceneViewRequest(
        duct::render_runtime::RenderViewExternalCamera{.view = view.Unwrap()});
    auto activeTick =
        scenePath->Extract(activeFrame.snapshot, activeFrame.frameContext, activeRequest);
    if (activeTick.IsErr()) {
        PrintResultError("RenderRuntimeInstance::Extract external active", activeTick);
        scenePath->Shutdown();
        return 1;
    }
    if (scenePath->GetFrameDiagnostics().allowedNoEnvironmentUseCount != 1U) {
        std::printf("[FAIL] AllowNoEnvironment must record the inert environment policy use\n");
        scenePath->Shutdown();
        return 1;
    }
    auto published = scenePath->ReadPublishedFrame(activeFrame.serial);
    if (published.IsErr() || !published.Unwrap().get().view.camera.hasActiveCamera) {
        std::printf("[FAIL] External camera view was not published on the captured frame\n");
        scenePath->Shutdown();
        return 1;
    }
    auto worldCamera = world.GetSingleton<duct::scene::SceneCameraView>();
    if (worldCamera.IsOk() && worldCamera.Unwrap().get().hasActiveCamera) {
        std::printf("[FAIL] External camera must not be written into World SceneCameraView\n");
        scenePath->Shutdown();
        return 1;
    }
    auto activeEnd = AbortTestRuntimeFrame(*scenePath, activeFrame);
    if (activeEnd.IsErr()) {
        PrintResultError("AbortTestRuntimeFrame external active", activeEnd);
        scenePath->Shutdown();
        return 1;
    }

    auto missingFrameResult = BeginTestRuntimeFrame(lifecycle, duct::render::RenderFrameKind::Scene);
    if (missingFrameResult.IsErr()) {
        PrintResultError("BeginTestRuntimeFrame external missing input", missingFrameResult);
        scenePath->Shutdown();
        return 1;
    }
    auto missingFrame = std::move(missingFrameResult).Unwrap();
    beginFrame = BindAndBeginSceneFrame(*scenePath, missingFrame);
    if (beginFrame.IsErr()) {
        PrintResultError("RenderRuntimeInstance::BeginFrame external missing input", beginFrame);
        scenePath->Shutdown();
        return 1;
    }
    auto missingTick = scenePath->Extract(missingFrame.snapshot, missingFrame.frameContext,
                                          MakeSceneViewRequest(duct::render_runtime::RenderViewEcsCamera{}));
    if (missingTick.IsOk()) {
        std::printf("[FAIL] Missing external camera input must fail Extract\n");
        scenePath->Shutdown();
        return 1;
    }
    auto missingEnd = AbortTestRuntimeFrame(*scenePath, missingFrame);
    if (missingEnd.IsErr()) {
        PrintResultError("AbortTestRuntimeFrame external missing input", missingEnd);
        scenePath->Shutdown();
        return 1;
    }
    scenePath->Shutdown();
    return 0;
}

} // namespace

auto RunSceneRendererIntegration() -> duct::tests::rendering::GpuTestOutcome {
    duct::tests::rendering::InstallGpuTestCrashHandler();

    std::printf("[INFO] test_scene_renderer starting.\n");

    if (!duct::tests::rendering::HasVulkanCapableGPU("Duct Test - Scene Renderer GPU Probe")) {
        std::printf("[SKIP] No Vulkan-capable GPU found. Integration test skipped.\n");
        return duct::tests::rendering::GpuTestOutcome::Skipped("No Vulkan-capable GPU found");
    }

    auto logInitResult = duct::log::Init();
    if (logInitResult.IsErr()) {
        PrintResultError("log::Init", logInitResult);
        return duct::tests::rendering::GpuTestOutcome::Failed("log::Init failed");
    }
    duct::log::SetLevel(duct::log::Level::Info);

    duct::tests::rendering::GpuWindowTestContextDesc gpuDesc;
    gpuDesc.appName = "Duct Test - Scene Renderer";
    gpuDesc.probeAppName = "Duct Test - Scene Renderer GPU Probe";
    gpuDesc.windowTitle = "Scene Renderer Test";
    auto gpuSetup = duct::tests::rendering::CreateGpuWindowTestContext(gpuDesc);
    if (gpuSetup.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        std::printf("[SKIP] GPU window setup skipped at %s: %s\n", gpuSetup.step,
                    gpuSetup.message.c_str());
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Skipped(std::string(gpuSetup.step) + ": " +
                                                               gpuSetup.message);
    }
    if (gpuSetup.status == duct::tests::rendering::GpuWindowSetupStatus::Fail) {
        std::printf("[FAIL] GPU window setup failed at %s: ErrorCode=%u message=%s\n",
                    gpuSetup.step, static_cast<unsigned>(gpuSetup.error), gpuSetup.message.c_str());
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(std::string(gpuSetup.step) + ": " +
                                                              gpuSetup.message);
    }

    auto& platform = *gpuSetup.context.platform;
    auto& window = *gpuSetup.context.window;
    auto& device = gpuSetup.context.device;
    auto& gpuRuntime = gpuSetup.context.gpuRuntime;

    duct::io::VFS vfs;
    duct::resource::AssetRegistry assetRegistry;
    duct::resource::ResourceRegistry resourceRegistry(vfs);
    auto engineResourceResult = MountEngineResources(vfs, assetRegistry);
    if (engineResourceResult.IsErr()) {
        PrintResultError("MountEngineResources", engineResourceResult);
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed("Engine resource mount failed");
    }
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms computeTransforms(world);
    duct::camera::CameraSystem cameraSystem(world);

    duct::jobs::JobSystem jobSystem;
    auto jobInitResult = jobSystem.Initialize(duct::jobs::JobSystemDesc{});
    if (jobInitResult.IsErr()) {
        PrintResultError("JobSystem::Initialize", jobInitResult);
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed("JobSystem::Initialize failed");
    }

    duct::app::EngineContext context{
        .window = &window,
        .rhiDevice = device.get(),
        .primaryPresentationTarget = gpuSetup.context.primaryPresentationTarget,
        .vfs = &vfs,
        .assetRegistry = &assetRegistry,
        .resourceRegistry = &resourceRegistry,
        .world = &world,
        .sceneWorld = &sceneWorld,
        .computeWorldTransforms = &computeTransforms,
        .cameraSystem = &cameraSystem,
        .gpuRuntime = gpuRuntime.get(),
        .jobSystem = &jobSystem,
    };

    const int externalCameraResult = RunExternalCameraModeChecks(context, DUCT_SHADER_DIR);
    if (externalCameraResult != 0) {
        auto jobShutdownResult = jobSystem.Shutdown();
        if (jobShutdownResult.IsErr()) {
            PrintResultError("JobSystem::Shutdown", jobShutdownResult);
        }
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed("External camera mode checks failed");
    }

    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_DIR);
    if (shaderLibrary.IsErr()) {
        PrintResultError("ShaderLibrary::LoadFromPackageRoot", shaderLibrary);
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(
            IsShaderConfigError(shaderLibrary.GetError().Code())
                ? "Shader package is missing or invalid"
                : "Shader library creation failed");
    }
    auto shaderService = std::move(shaderLibrary).Unwrap();
    auto pipelineRegistrationResult = CreateForwardPipelineRegistration();
    if (pipelineRegistrationResult.IsErr()) {
        PrintResultError("CreateForwardPipelineRegistration", pipelineRegistrationResult);
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(
            IsShaderConfigError(pipelineRegistrationResult.GetError().Code())
                ? "Forward pipeline shader configuration is missing or invalid"
                : "Forward pipeline registration failed");
    }
    auto pipelineRegistration = std::move(pipelineRegistrationResult).Unwrap();

    duct::render_runtime::RenderRuntimeCreateOptions sampleOptions;
    sampleOptions.environmentPolicy =
        duct::render_runtime::RuntimeEnvironmentPolicy::AllowNoEnvironment;

    auto runtimeContext = ToRenderRuntimeContext(context);
    auto scenePathResult = duct::render_runtime::RenderRuntimeInstance::Create(
        duct::render_runtime::RenderRuntimeCreateDesc{
            .context = runtimeContext,
            .shaderLibrary = shaderService,
            .options = sampleOptions,
            .pipelineId = duct::render_pipeline_forward::kForwardRenderPipelineId,
            .pipelineRegistry = &pipelineRegistration.registry,
        });
    if (scenePathResult.IsErr()) {
        PrintResultError("RenderRuntimeInstance::Create", scenePathResult);
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(
            IsShaderConfigError(scenePathResult.GetError().Code())
                ? "Render runtime shader configuration is missing or invalid"
                : "RenderRuntimeInstance::Create failed");
    }
    auto scenePath = std::move(scenePathResult).Unwrap();
    auto lifecycleResult = CreateTestRuntimeLifecycle();
    if (lifecycleResult.IsErr()) {
        PrintResultError("CreateTestRuntimeLifecycle", lifecycleResult);
        scenePath.reset();
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(
            "Render frame lifecycle could not be created");
    }
    auto lifecycle = std::move(lifecycleResult).Unwrap();
    auto bindLifecycle = scenePath->BindFrameLifecycle(lifecycle);
    if (bindLifecycle.IsErr()) {
        PrintResultError("BindFrameLifecycle", bindLifecycle);
        scenePath.reset();
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(
            "Render runtime could not bind the frame lifecycle");
    }
    auto sampleScene = duct::tests::rendering::BootstrapPreviewSampleScene(
        world, sceneWorld, assetRegistry, resourceRegistry);
    if (sampleScene.IsErr()) {
        PrintResultError("BootstrapPreviewSampleScene", sampleScene);
        scenePath.reset();
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(
            "Preview sample scene fixture failed");
    }

    auto sizeFrameResult = BeginTestRuntimeFrame(lifecycle, duct::render::RenderFrameKind::Scene);
    if (sizeFrameResult.IsErr()) {
        PrintResultError("BeginTestRuntimeFrame extent contract", sizeFrameResult);
        scenePath.reset();
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(
            "Render frame lifecycle could not begin for extent checks");
    }
    auto sizeFrame = std::move(sizeFrameResult).Unwrap();
    auto sizeBegin = BindAndBeginSceneFrame(*scenePath, sizeFrame);
    if (sizeBegin.IsErr()) {
        PrintResultError("RenderRuntimeInstance::BeginFrame extent contract", sizeBegin);
        scenePath.reset();
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(
            "Render runtime frame could not begin for extent checks");
    }
    auto zeroExtent = scenePath->Extract(sizeFrame.snapshot, sizeFrame.frameContext,
                                         MakeSceneViewRequest(duct::render_runtime::RenderViewEcsCamera{},
                                                              0, 0));
    if (zeroExtent.IsOk()) {
        std::printf("[FAIL] Extract with a zero extent must be rejected\n");
        scenePath.reset();
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(
            "Render runtime accepted a zero viewport size");
    }
    auto mismatchedSwapchainSize = scenePath->Extract(
        sizeFrame.snapshot, sizeFrame.frameContext,
        MakeSceneViewRequest(duct::render_runtime::RenderViewEcsCamera{}, 640, 360));
    if (mismatchedSwapchainSize.IsOk()) {
        std::printf(
            "[FAIL] Extract(640,360) must be rejected for swapchain output\n");
        scenePath.reset();
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(
            "Swapchain output accepted a mismatched viewport size");
    }
    const std::string mismatchMessage{mismatchedSwapchainSize.GetError().Message()};
    if (mismatchMessage.find("extent") == std::string::npos) {
        PrintResultError("Extract(640,360)", mismatchedSwapchainSize);
        scenePath.reset();
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(
            "Swapchain viewport-size failure reported the wrong contract");
    }
    auto sizeEnd = AbortTestRuntimeFrame(*scenePath, sizeFrame);
    if (sizeEnd.IsErr()) {
        PrintResultError("AbortTestRuntimeFrame extent contract", sizeEnd);
        scenePath.reset();
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(
            "Extent-contract frame could not abort");
    }

    std::vector<TestRuntimeFrame> submittedFrames;
    submittedFrames.reserve(2);
    for (int frame = 0; frame < 2; ++frame) {
        (void)platform.PollEvents(); // errors are non-fatal in smoke tests

        if (!submittedFrames.empty()) {
            device->WaitIdle();
            for (auto& submittedFrame : submittedFrames) {
                auto retired = MarkSubmittedTestRuntimeFrameGpuRetired(submittedFrame);
                if (retired.IsErr()) {
                    PrintResultError("MarkSubmittedTestRuntimeFrameGpuRetired", retired);
                    scenePath.reset();
                    (void)duct::log::Shutdown();
                    return duct::tests::rendering::GpuTestOutcome::Failed(
                        "Submitted render frame retirement failed");
                }
            }
            submittedFrames.clear();
        }

        duct::frame_graph::FrameGraph graph;
        runtimeContext = ToRenderRuntimeContext(context);
        auto runtimeFrameResult = BeginTestRuntimeFrame(lifecycle, duct::render::RenderFrameKind::Scene);
        if (runtimeFrameResult.IsErr()) {
            PrintResultError("BeginTestRuntimeFrame", runtimeFrameResult);
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Render frame lifecycle could not begin");
        }
        auto runtimeFrame = std::move(runtimeFrameResult).Unwrap();
        auto pipelineBegin = BindAndBeginSceneFrame(*scenePath, runtimeFrame);
        if (pipelineBegin.IsErr()) {
            PrintResultError("RenderRuntimeInstance::BeginFrame", pipelineBegin);
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Render runtime frame could not begin");
        }
        auto tickResult = scenePath->Extract(
            runtimeFrame.snapshot, runtimeFrame.frameContext,
            MakeSceneViewRequest(duct::render_runtime::RenderViewEcsCamera{}));
        if (tickResult.IsErr()) {
            PrintResultError("RenderRuntimeInstance::Extract", tickResult);
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Render runtime extraction failed");
        }
        const auto visibleRenderableCount = CountVisibleRenderableEntities(world);
        if (visibleRenderableCount != 1) {
            std::printf("[FAIL] Scene preview expected 1 visible renderable after Tick, got %u\n",
                        visibleRenderableCount);
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Scene preview visible-renderable count mismatch");
        }

        auto noDefaultEnvironmentResult = ValidateScenePreviewHasNoDefaultEnvironment(world);
        if (noDefaultEnvironmentResult.IsErr()) {
            PrintResultError("Scene preview default environment validation",
                             noDefaultEnvironmentResult);
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Scene preview default-environment validation failed");
        }
        if (scenePath->GetFrameDiagnostics().allowedNoEnvironmentUseCount != 1U) {
            std::printf("[FAIL] AllowNoEnvironment must record the inert environment policy use\n");
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "AllowNoEnvironment policy use was not recorded");
        }

        auto rollbackToken =
            device->IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
                duct::rhi::GpuQueueClass::Graphics, "scene_renderer_physicalization_rollback");
        if (rollbackToken.IsErr()) {
            PrintResultError("IssueAlreadyCompletedGpuRetirementToken", rollbackToken);
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Transient physicalization rollback token creation failed");
        }

        auto beginResult = duct::tests::rendering::BeginPresentationFrame(
            *device, gpuSetup.context.primaryPresentationTarget);
        if (beginResult.IsErr()) {
            PrintResultError("BeginPresentationFrame", beginResult);
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Presentation frame could not begin after GPU setup");
        }
        auto active = std::move(beginResult).Unwrap();
        std::optional<duct::frame_graph::FrameGraphPhysicalization> physicalization;

        auto commandListResult = device->BeginCommandList();
        if (commandListResult.IsErr()) {
            PrintResultError("RHIDevice::BeginCommandList", commandListResult);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed("Command list creation failed");
        }
        auto* commandList = commandListResult.Unwrap();

        auto recordBegin = commandList->Begin();
        if (recordBegin.IsErr()) {
            PrintResultError("RHICommandList::Begin", recordBegin);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Command list recording could not begin");
        }

        duct::render_runtime::RenderRuntimeFrameGraphContext frameContext{
            .frameGraph = graph,
            .frameResource = active.frame,
            .acquiredPresentationTargets = active.acquired,
            .unavailablePresentationTargets = active.unavailable,
            .failedPresentationTargets = active.failed,
        };
        auto graphLifecycleBegin = BeginTestRuntimeFrameGraph(runtimeFrame);
        if (graphLifecycleBegin.IsErr()) {
            PrintResultError("BeginTestRuntimeFrameGraph", graphLifecycleBegin);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Render frame graph lifecycle could not begin");
        }
        auto buildGraphResult = scenePath->BuildFrameGraph(runtimeFrame.snapshot,
                                                           runtimeFrame.frameContext, frameContext);
        if (buildGraphResult.IsErr()) {
            PrintResultError("RenderRuntimeInstance::BuildFrameGraph", buildGraphResult);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Render runtime frame-graph construction failed");
        }

        auto compileResult = graph.Compile();
        if (compileResult.IsErr()) {
            PrintResultError("FrameGraph::Compile", compileResult);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed("FrameGraph compilation failed");
        }
        auto planResult = graph.GetCompilePlan();
        if (planResult.IsErr()) {
            PrintResultError("FrameGraph::GetCompilePlan", planResult);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "FrameGraph compile plan query failed");
        }
        auto planValidation = ValidateScenePreviewCompilePlan(
            planResult.Unwrap().get(), gpuSetup.context.primaryPresentationTarget);
        if (planValidation.IsErr()) {
            PrintResultError("ScenePreview compile plan validation", planValidation);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Scene preview compile plan validation failed");
        }

        auto physicalize =
            scenePath->PhysicalizeFrameGraph(graph, active.frame, rollbackToken.Unwrap());
        if (physicalize.IsErr()) {
            PrintResultError("RenderRuntimeInstance::PhysicalizeFrameGraph", physicalize);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Scene preview transient physicalization failed");
        }
        physicalization = std::move(physicalize).Unwrap();
        if (physicalization->IsEmpty()) {
            (void)device->AbortPresentationBatch(std::move(active.batch));
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Scene preview product graph returned an empty physicalization");
        }

        auto executeResult = graph.Execute(*device, *commandList, *physicalization);
        if (executeResult.IsErr()) {
            PrintResultError("FrameGraph::Execute", executeResult);
            (void)scenePath->AbortPhysicalizedFrame(active.frame, rollbackToken.Unwrap());
            physicalization.reset();
            (void)device->AbortPresentationBatch(std::move(active.batch));
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed("FrameGraph execution failed");
        }

        auto recordEnd = commandList->End();
        if (recordEnd.IsErr()) {
            PrintResultError("RHICommandList::End", recordEnd);
            (void)scenePath->AbortPhysicalizedFrame(active.frame, rollbackToken.Unwrap());
            physicalization.reset();
            (void)device->AbortPresentationBatch(std::move(active.batch));
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Command list recording could not end");
        }

        auto pipelineSubmit = SubmitTestRuntimeFrame(*scenePath, runtimeFrame);
        if (pipelineSubmit.IsErr()) {
            PrintResultError("SubmitTestRuntimeFrame", pipelineSubmit);
            (void)scenePath->AbortPhysicalizedFrame(active.frame, rollbackToken.Unwrap());
            physicalization.reset();
            (void)device->AbortPresentationBatch(std::move(active.batch));
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Render runtime frame submission failed");
        }

        auto submitResult = device->SubmitAndPresent(std::move(active.batch), *commandList);
        if (submitResult.IsErr()) {
            PrintResultError("RHIDevice::SubmitAndPresent", submitResult);
            (void)scenePath->AbortPhysicalizedFrame(active.frame, rollbackToken.Unwrap());
            physicalization.reset();
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed("RHI submit and present failed");
        }
        auto& submitOutcome = submitResult.Unwrap();
        const auto* submitted = std::get_if<duct::rhi::SubmittedPresentationBatch>(&submitOutcome);
        if (submitted == nullptr) {
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "RHI submission became untrackable");
        }
        auto physicalizedSubmit = scenePath->SubmitPhysicalizedFrame(
            active.frame, duct::rhi::GpuRetirementToken{
                              .queue = duct::rhi::GpuQueueClass::Graphics,
                              .progress = submitted->Progress(),
                              .frameSerial = active.frame.frameSerial,
                          });
        if (physicalizedSubmit.IsErr()) {
            PrintResultError("RenderRuntimeInstance::SubmitPhysicalizedFrame", physicalizedSubmit);
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Physicalized frame submission tracking failed");
        }
        physicalization.reset();
        auto consumedSubmit =
            duct::tests::rendering::ConsumeSubmitAndPresentOutcome(std::move(submitResult));
        if (consumedSubmit.IsErr()) {
            PrintResultError("ConsumeSubmitAndPresentOutcome", consumedSubmit);
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "RHI submit outcome validation failed");
        }

        auto lifecyclePresented = PresentAndRetireSubmittedTestRuntimeFrame(runtimeFrame);
        if (lifecyclePresented.IsErr()) {
            PrintResultError("PresentAndRetireSubmittedTestRuntimeFrame", lifecyclePresented);
            scenePath.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Render frame present/retire lifecycle failed");
        }
        submittedFrames.push_back(std::move(runtimeFrame));
    }

    device->WaitIdle();
    for (auto& submittedFrame : submittedFrames) {
        auto retired = MarkSubmittedTestRuntimeFrameGpuRetired(submittedFrame);
        if (retired.IsErr()) {
            PrintResultError("MarkSubmittedTestRuntimeFrameGpuRetired", retired);
            scenePath.reset();
            gpuRuntime.reset();
            device.reset();
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Submitted render frame retirement failed");
        }
    }
    runtimeContext = ToRenderRuntimeContext(context);
    scenePath->Shutdown();
    scenePath.reset();
    gpuRuntime.reset();
    device.reset();

    auto jobShutdownResult = jobSystem.Shutdown();
    if (jobShutdownResult.IsErr()) {
        PrintResultError("JobSystem::Shutdown", jobShutdownResult);
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed("JobSystem::Shutdown failed");
    }

    (void)duct::log::Shutdown();

    std::printf("[OK] Scene renderer integration rendered 2 frame(s).\n");
    return duct::tests::rendering::GpuTestOutcome::Passed();
}

TEST(SceneRendererIntegration, RendersScenePreviewFrames) {
    const auto outcome = RunSceneRendererIntegration();
    if (outcome.Status() == duct::tests::rendering::GpuTestOutcomeStatus::Skipped) {
        GTEST_SKIP() << outcome.Reason();
    }
    EXPECT_EQ(outcome.Status(), duct::tests::rendering::GpuTestOutcomeStatus::Passed)
        << outcome.Reason();
}
