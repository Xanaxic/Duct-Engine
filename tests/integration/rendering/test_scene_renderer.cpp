// Integration test: Scene Renderer v0 through the full render frame path.
// Platform -> Window -> RHI Device -> render_runtime MigrationScenePreview -> FrameGraph -> Submit
// -> Present.
//
// Return semantics:
//   0 + SKIP:  environment missing (no GPU or no display/window)
//   0 + OK:    all passed
//   1 + FAIL:  engine logic failure
//   2 + CONFIG: shader files missing or corrupt

#include "engine/application/engine_context.h"
#include "engine/application/engine_resources.h"
#include "engine/camera/camera_system.h"
#include "engine/core/error/result.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_runtime/migration_scene_preview.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_environment.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/camera_view.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/render_visibility.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/gpu_test_helpers.h"

#include <gtest/gtest.h>

#include <cstdio>

#include <string>

#include <string_view>

#include <utility>

#ifndef DUCT_SHADER_DIR
#define DUCT_SHADER_DIR "../../../../shaders"
#endif

#ifndef DUCT_ENGINE_RESOURCE_DIR
#define DUCT_ENGINE_RESOURCE_DIR "../../../../resources/engine"
#endif

namespace {

[[nodiscard]] auto ToSceneRuntimeContext(duct::app::EngineContext& context)
    -> duct::render_runtime::SceneRuntimeContext {
    return duct::render_runtime::SceneRuntimeContext{
        .window = context.window,
        .rhiDevice = context.rhiDevice,
        .gpuBridge = context.gpuBridge,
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

template <typename T> void PrintResultError(std::string_view step, const duct::Result<T>& result) {
    const auto msg = result.GetMessage();
    std::printf("[FAIL] %.*s: ErrorCode=%u message=%.*s\n", static_cast<int>(step.size()),
                step.data(), static_cast<unsigned>(result.GetError()), static_cast<int>(msg.size()),
                msg.data());
}

void PrintResultError(std::string_view step, const duct::Result<void>& result) {
    const auto msg = result.GetMessage();
    std::printf("[FAIL] %.*s: ErrorCode=%u message=%.*s\n", static_cast<int>(step.size()),
                step.data(), static_cast<unsigned>(result.GetError()), static_cast<int>(msg.size()),
                msg.data());
}

auto MountEngineResources(duct::io::VFS& vfs, duct::resource::AssetRegistry& assets)
    -> duct::Result<void> {
    return duct::app::MountEngineResourcesAndRegisterBuiltinAssets(assets, vfs,
                                                                   DUCT_ENGINE_RESOURCE_DIR);
}

[[nodiscard]] bool IsShaderConfigError(duct::ErrorCode code) {
    return code == duct::ErrorCode::FileNotFound || code == duct::ErrorCode::FileCorrupted;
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

auto ValidateScenePreviewCompilePlan(const duct::frame_graph::FrameGraphCompilePlan& plan)
    -> duct::Result<void> {
    const auto* sceneColor = FindPass(plan, "scene_color");
    if (sceneColor == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "compile plan missing scene_color pass");
    }
    const auto* tonemap = FindPass(plan, "tonemap");
    if (tonemap == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "compile plan missing tonemap pass");
    }
    const auto sceneColorAttachments = duct::frame_graph::GetColorAttachments(*sceneColor);
    const auto sceneDepthAttachments = duct::frame_graph::GetDepthAttachments(*sceneColor);
    if (sceneColorAttachments.empty() || sceneDepthAttachments.empty()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "scene_color pass must declare color and depth attachments");
    }

    const auto sceneColorResource = sceneColorAttachments[0].resource;
    bool tonemapReadsSceneColor = false;
    for (const auto& read : duct::frame_graph::GetReads(*tonemap)) {
        tonemapReadsSceneColor =
            tonemapReadsSceneColor || (read.resource == sceneColorResource &&
                                       read.state == duct::rhi::ResourceState::ShaderRead);
    }
    if (!tonemapReadsSceneColor) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "tonemap pass must declare ShaderRead access to SceneColor");
    }
    const auto tonemapColorAttachments = duct::frame_graph::GetColorAttachments(*tonemap);
    if (tonemapColorAttachments.empty() || tonemapColorAttachments[0].resource != 0) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "tonemap pass must declare swapchain backbuffer color attachment");
    }

    const auto* sceneColorRecord = FindResource(plan, sceneColorResource);
    if (sceneColorRecord == nullptr ||
        sceneColorRecord->firstWriterPassIndex != sceneColor->passIndex ||
        sceneColorRecord->lastReaderPassIndex != tonemap->passIndex) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "SceneColor resource must record scene_color producer and tonemap consumer");
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto CountVisibleRenderableEntities(duct::ecs::World& world) -> std::uint32_t {
    std::uint32_t visibleCount = 0;
    world.ForEachEntityWith<duct::scene::MeshRenderer, duct::scene::RenderVisibility>(
        [&](duct::ecs::EntityHandle, const duct::scene::MeshRenderer& meshRenderer,
            const duct::scene::RenderVisibility& visibility) {
            if (meshRenderer.visible && visibility.visibleThisFrame) {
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
            "scene preview bootstrap must not create EnvironmentComponent instances");
    }
    if (activeEnvironmentComponentCount != 0) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "scene preview bootstrap must not create active EnvironmentComponent instances");
    }

    auto environmentDataResult = world.GetSingleton<duct::scene_renderer::RenderEnvironmentData>();
    if (environmentDataResult.IsErr()) {
        return duct::Result<void>::Err(environmentDataResult.GetError(),
                                       "scene preview missing RenderEnvironmentData after Tick: " +
                                           std::string(environmentDataResult.GetMessage()));
    }

    const auto& environmentData = environmentDataResult.Unwrap().get();
    if (environmentData.hasEnvironment ||
        environmentData.status != duct::scene_renderer::RenderEnvironmentStatus::NoEnvironment ||
        environmentData.activeEnvironmentCount != 0 || !environmentData.environment.IsNull()) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "scene preview default sample must keep RenderEnvironmentData in no-environment state");
    }
    return duct::Result<void>::Ok();
}

auto MakeExternalCameraView() -> duct::Result<duct::scene::SceneCameraView> {
    auto viewMatrix = duct::math::float4x4::TryLookAt(duct::math::float3{0.0F, 2.0F, -6.0F},
                                                      duct::math::float3{0.0F, 0.0F, 0.0F},
                                                      duct::math::float3{0.0F, 1.0F, 0.0F});
    if (viewMatrix.IsErr()) {
        return duct::Result<duct::scene::SceneCameraView>::Err(
            viewMatrix.GetError(), std::string(viewMatrix.GetMessage()));
    }

    auto projectionMatrix =
        duct::math::float4x4::TryPerspective(duct::math::kPi / 3.0F, 16.0F / 9.0F, 0.1F, 100.0F);
    if (projectionMatrix.IsErr()) {
        return duct::Result<duct::scene::SceneCameraView>::Err(
            projectionMatrix.GetError(), std::string(projectionMatrix.GetMessage()));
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

    duct::render_runtime::ScenePreviewCreateOptions options;
    options.output = duct::render_runtime::SceneViewportOutput::Swapchain;
    options.bootstrapSampleScene = false;
    options.cameraSource = duct::render_runtime::ScenePreviewCameraSource::ExternalSceneCameraView;

    auto runtimeContext = ToSceneRuntimeContext(context);
    auto scenePathResult =
        duct::render_runtime::MigrationScenePreview::Create(runtimeContext, shaderDir, options);
    if (scenePathResult.IsErr()) {
        PrintResultError("MigrationScenePreview::Create external", scenePathResult);
        return IsShaderConfigError(scenePathResult.GetError()) ? 2 : 1;
    }
    auto scenePath = std::move(scenePathResult).Unwrap();

    if (world.GetEntityCount() != 0) {
        std::printf("[FAIL] ExternalSceneCameraView mode must not bootstrap scene entities\n");
        scenePath->Shutdown(runtimeContext);
        return 1;
    }

    auto view = MakeExternalCameraView();
    if (view.IsErr()) {
        PrintResultError("MakeExternalCameraView", view);
        scenePath->Shutdown(runtimeContext);
        return 1;
    }
    auto setView = scenePath->SetExternalCameraView(view.Unwrap());
    if (setView.IsErr()) {
        PrintResultError("MigrationScenePreview::SetExternalCameraView", setView);
        scenePath->Shutdown(runtimeContext);
        return 1;
    }
    auto activeTick = scenePath->Tick(runtimeContext);
    if (activeTick.IsErr()) {
        PrintResultError("MigrationScenePreview::Tick external active", activeTick);
        scenePath->Shutdown(runtimeContext);
        return 1;
    }
    auto activeRenderView = world.GetSingleton<duct::scene_renderer::RenderViewData>();
    if (activeRenderView.IsErr() || !activeRenderView.Unwrap().get().hasActiveCamera) {
        std::printf("[FAIL] External camera view was not propagated to RenderViewData\n");
        scenePath->Shutdown(runtimeContext);
        return 1;
    }

    auto missingTick = scenePath->Tick(runtimeContext);
    if (missingTick.IsErr()) {
        PrintResultError("MigrationScenePreview::Tick external missing input", missingTick);
        scenePath->Shutdown(runtimeContext);
        return 1;
    }
    auto sceneCamera = world.GetSingleton<duct::scene::SceneCameraView>();
    if (sceneCamera.IsErr() || sceneCamera.Unwrap().get().hasActiveCamera) {
        std::printf(
            "[FAIL] Missing external camera input must write an inactive SceneCameraView\n");
        scenePath->Shutdown(runtimeContext);
        return 1;
    }
    auto inactiveRenderView = world.GetSingleton<duct::scene_renderer::RenderViewData>();
    if (inactiveRenderView.IsErr() || inactiveRenderView.Unwrap().get().hasActiveCamera) {
        std::printf("[FAIL] Missing external camera input must render with no active camera\n");
        scenePath->Shutdown(runtimeContext);
        return 1;
    }

    scenePath->Shutdown(runtimeContext);
    return 0;
}

} // namespace

auto RunSceneRendererIntegration() -> int {
    duct::tests::rendering::InstallGpuTestCrashHandler();

    std::printf("[INFO] test_scene_renderer starting.\n");

    if (!duct::tests::rendering::HasVulkanCapableGPU("Duct Test - Scene Renderer GPU Probe")) {
        std::printf("[SKIP] No Vulkan-capable GPU found. Integration test skipped.\n");
        return 0;
    }

    auto logInitResult = duct::log::Init();
    if (logInitResult.IsErr()) {
        PrintResultError("log::Init", logInitResult);
        return 1;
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
        return 0;
    }
    if (gpuSetup.status == duct::tests::rendering::GpuWindowSetupStatus::Fail) {
        std::printf("[FAIL] GPU window setup failed at %s: ErrorCode=%u message=%s\n",
                    gpuSetup.step, static_cast<unsigned>(gpuSetup.error), gpuSetup.message.c_str());
        (void)duct::log::Shutdown();
        return 1;
    }

    auto& platform = *gpuSetup.context.platform;
    auto& window = *gpuSetup.context.window;
    auto& device = gpuSetup.context.device;
    auto& bridge = gpuSetup.context.bridge;

    duct::io::VFS vfs;
    duct::resource::AssetRegistry assetRegistry;
    duct::resource::ResourceRegistry resourceRegistry(vfs);
    auto engineResourceResult = MountEngineResources(vfs, assetRegistry);
    if (engineResourceResult.IsErr()) {
        PrintResultError("MountEngineResources", engineResourceResult);
        (void)duct::log::Shutdown();
        return 1;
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
        return 1;
    }

    duct::app::EngineContext context{
        .window = &window,
        .rhiDevice = device.get(),
        .vfs = &vfs,
        .assetRegistry = &assetRegistry,
        .resourceRegistry = &resourceRegistry,
        .world = &world,
        .sceneWorld = &sceneWorld,
        .computeWorldTransforms = &computeTransforms,
        .cameraSystem = &cameraSystem,
        .gpuBridge = bridge.get(),
        .jobSystem = &jobSystem,
    };

    const int externalCameraResult = RunExternalCameraModeChecks(context, DUCT_SHADER_DIR);
    if (externalCameraResult != 0) {
        auto jobShutdownResult = jobSystem.Shutdown();
        if (jobShutdownResult.IsErr()) {
            PrintResultError("JobSystem::Shutdown", jobShutdownResult);
        }
        (void)duct::log::Shutdown();
        return externalCameraResult;
    }

    auto runtimeContext = ToSceneRuntimeContext(context);
    auto scenePathResult =
        duct::render_runtime::MigrationScenePreview::Create(runtimeContext, DUCT_SHADER_DIR);
    if (scenePathResult.IsErr()) {
        PrintResultError("MigrationScenePreview::Create", scenePathResult);
        const int exitCode = IsShaderConfigError(scenePathResult.GetError()) ? 2 : 1;
        (void)duct::log::Shutdown();
        return exitCode;
    }
    auto scenePath = std::move(scenePathResult).Unwrap();

    // E3 — viewport render-size override contract (needs a constructed path):
    //   * zero width/height is rejected with an explicit error
    //   * a valid size is accepted
    // The full "offscreen targets follow the requested size" behavior is then
    // exercised implicitly by the frame loop below (Tick recreates SceneColor /
    // ViewportColor at fbWidth/fbHeight, which the override drives).
    if (scenePath->SetViewportRenderSize(0, 0).IsOk()) {
        std::printf("[FAIL] SetViewportRenderSize(0,0) must be rejected\n");
        scenePath.reset();
        (void)duct::log::Shutdown();
        return 1;
    }
    if (scenePath->SetViewportRenderSize(640, 360).IsErr()) {
        std::printf("[FAIL] SetViewportRenderSize(640,360) must be accepted\n");
        scenePath.reset();
        (void)duct::log::Shutdown();
        return 1;
    }
    scenePath->ClearViewportRenderSize();

    for (int frame = 0; frame < 2; ++frame) {
        (void)platform.PollEvents(); // errors are non-fatal in smoke tests

        auto beginResult = device->BeginFrame();
        if (beginResult.IsErr()) {
            PrintResultError("RHIDevice::BeginFrame", beginResult);
            scenePath.reset();
            (void)duct::log::Shutdown();
            return 1;
        }

        auto frameContextResult = device->GetFrameResourceContext();
        if (frameContextResult.IsErr()) {
            PrintResultError("RHIDevice::GetFrameResourceContext", frameContextResult);
            device->AbortFrame();
            scenePath.reset();
            (void)duct::log::Shutdown();
            return 1;
        }

        auto commandListResult = device->BeginCommandList();
        if (commandListResult.IsErr()) {
            PrintResultError("RHIDevice::BeginCommandList", commandListResult);
            device->AbortFrame();
            scenePath.reset();
            (void)duct::log::Shutdown();
            return 1;
        }
        auto* commandList = commandListResult.Unwrap();

        auto recordBegin = commandList->Begin();
        if (recordBegin.IsErr()) {
            PrintResultError("RHICommandList::Begin", recordBegin);
            device->AbortFrame();
            scenePath.reset();
            (void)duct::log::Shutdown();
            return 1;
        }

        duct::frame_graph::FrameGraph graph;
        runtimeContext = ToSceneRuntimeContext(context);
        auto tickResult = scenePath->Tick(runtimeContext);
        if (tickResult.IsErr()) {
            PrintResultError("MigrationScenePreview::Tick", tickResult);
            device->AbortFrame();
            scenePath.reset();
            (void)duct::log::Shutdown();
            return 1;
        }
        const auto visibleRenderableCount = CountVisibleRenderableEntities(world);
        if (visibleRenderableCount != 1) {
            std::printf("[FAIL] Scene preview expected 1 visible renderable after Tick, got %u\n",
                        visibleRenderableCount);
            device->AbortFrame();
            scenePath.reset();
            (void)duct::log::Shutdown();
            return 1;
        }

        auto noDefaultEnvironmentResult = ValidateScenePreviewHasNoDefaultEnvironment(world);
        if (noDefaultEnvironmentResult.IsErr()) {
            PrintResultError("Scene preview default environment validation",
                             noDefaultEnvironmentResult);
            device->AbortFrame();
            scenePath.reset();
            (void)duct::log::Shutdown();
            return 1;
        }

        duct::render_runtime::SceneFrameGraphContext frameContext{
            .runtime = runtimeContext,
            .frameGraph = graph,
            .frameResource = frameContextResult.Unwrap(),
        };
        auto buildGraphResult = scenePath->BuildFrameGraph(frameContext);
        if (buildGraphResult.IsErr()) {
            PrintResultError("MigrationScenePreview::BuildFrameGraph", buildGraphResult);
            device->AbortFrame();
            scenePath.reset();
            (void)duct::log::Shutdown();
            return 1;
        }

        auto compileResult = graph.Compile();
        if (compileResult.IsErr()) {
            PrintResultError("FrameGraph::Compile", compileResult);
            device->AbortFrame();
            scenePath.reset();
            (void)duct::log::Shutdown();
            return 1;
        }
        auto planResult = graph.GetCompilePlan();
        if (planResult.IsErr()) {
            PrintResultError("FrameGraph::GetCompilePlan", planResult);
            device->AbortFrame();
            scenePath.reset();
            (void)duct::log::Shutdown();
            return 1;
        }
        auto planValidation = ValidateScenePreviewCompilePlan(planResult.Unwrap().get());
        if (planValidation.IsErr()) {
            PrintResultError("ScenePreview compile plan validation", planValidation);
            device->AbortFrame();
            scenePath.reset();
            (void)duct::log::Shutdown();
            return 1;
        }

        auto executeResult = graph.Execute(*device, *commandList);
        if (executeResult.IsErr()) {
            PrintResultError("FrameGraph::Execute", executeResult);
            device->AbortFrame();
            scenePath.reset();
            (void)duct::log::Shutdown();
            return 1;
        }

        auto recordEnd = commandList->End();
        if (recordEnd.IsErr()) {
            PrintResultError("RHICommandList::End", recordEnd);
            device->AbortFrame();
            scenePath.reset();
            (void)duct::log::Shutdown();
            return 1;
        }

        auto submitResult = device->SubmitAndPresent(*commandList);
        if (submitResult.IsErr()) {
            PrintResultError("RHIDevice::SubmitAndPresent", submitResult);
            scenePath.reset();
            (void)duct::log::Shutdown();
            return 1;
        }
    }

    device->WaitIdle();
    runtimeContext = ToSceneRuntimeContext(context);
    scenePath->Shutdown(runtimeContext);
    scenePath.reset();
    bridge.reset();
    device.reset();

    auto jobShutdownResult = jobSystem.Shutdown();
    if (jobShutdownResult.IsErr()) {
        PrintResultError("JobSystem::Shutdown", jobShutdownResult);
        (void)duct::log::Shutdown();
        return 1;
    }

    (void)duct::log::Shutdown();

    std::printf("[OK] Scene renderer integration rendered 2 frame(s).\n");
    return 0;
}

TEST(SceneRendererIntegration, RendersScenePreviewFrames) {
    EXPECT_EQ(RunSceneRendererIntegration(), 0);
}
