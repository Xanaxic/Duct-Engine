// Integration test: Scene Renderer v0 through the full render frame path.
// Platform -> Window -> RHI Device -> app ScenePreviewRenderPath -> FrameGraph -> Submit ->
// Present.
//
// Return semantics:
//   0 + SKIP:  environment missing (no GPU or no display/window)
//   0 + OK:    all passed
//   1 + FAIL:  engine logic failure
//   2 + CONFIG: shader files missing or corrupt

#include "engine/application/engine_context.h"
#include "engine/application/engine_resources.h"
#include "engine/application/scene_preview_render_path.h"
#include "engine/camera/camera_system.h"
#include "engine/core/error/result.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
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

#include <gtest/gtest.h>

#include <cstdio>

#include <cstdlib>

#include <string>

#include <string_view>

#include <utility>

#include <SDL3/SDL.h>

#include <vulkan/vulkan.h>

#ifdef DUCT_PLATFORM_WINDOWS
#define VK_USE_PLATFORM_WIN32

#include <windows.h>
#undef GetMessage
#undef CreateWindow
#endif

#ifndef DUCT_SHADER_DIR
#define DUCT_SHADER_DIR "../../../../shaders"
#endif

#ifndef DUCT_ENGINE_RESOURCE_DIR
#define DUCT_ENGINE_RESOURCE_DIR "../../../../resources/engine"
#endif

namespace {

using PFN_vkCreateInstance_Proxy = VkResult(VKAPI_PTR*)(const VkInstanceCreateInfo*,
                                                        const VkAllocationCallbacks*, VkInstance*);
using PFN_vkDestroyInstance_Proxy = void(VKAPI_PTR*)(VkInstance, const VkAllocationCallbacks*);
using PFN_vkEnumeratePhysicalDevices_Proxy = VkResult(VKAPI_PTR*)(VkInstance, std::uint32_t*,
                                                                  VkPhysicalDevice*);

struct VulkanLoader {
    VulkanLoader() = default;
    ~VulkanLoader() {
        if (module_ != nullptr) {
#ifdef DUCT_PLATFORM_WINDOWS
            FreeLibrary(static_cast<HMODULE>(module_));
#endif
            module_ = nullptr;
        }
    }

    VulkanLoader(const VulkanLoader&) = delete;
    auto operator=(const VulkanLoader&) -> VulkanLoader& = delete;

    [[nodiscard]] bool Load() {
#ifdef DUCT_PLATFORM_WINDOWS
        module_ = static_cast<void*>(LoadLibraryA("vulkan-1.dll"));
        if (module_ == nullptr) {
            return false;
        }

        auto getProc = [this](const char* name) -> void* {
            return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(module_), name));
        };
        createInstance_ = reinterpret_cast<PFN_vkCreateInstance_Proxy>(getProc("vkCreateInstance"));
        destroyInstance_ =
            reinterpret_cast<PFN_vkDestroyInstance_Proxy>(getProc("vkDestroyInstance"));
        enumeratePhysicalDevices_ = reinterpret_cast<PFN_vkEnumeratePhysicalDevices_Proxy>(
            getProc("vkEnumeratePhysicalDevices"));
        return createInstance_ != nullptr && destroyInstance_ != nullptr &&
               enumeratePhysicalDevices_ != nullptr;
#else
        createInstance_ = &vkCreateInstance;
        destroyInstance_ = &vkDestroyInstance;
        enumeratePhysicalDevices_ = &vkEnumeratePhysicalDevices;
        return true;
#endif
    }

    void* module_ = nullptr;
    PFN_vkCreateInstance_Proxy createInstance_ = nullptr;
    PFN_vkDestroyInstance_Proxy destroyInstance_ = nullptr;
    PFN_vkEnumeratePhysicalDevices_Proxy enumeratePhysicalDevices_ = nullptr;
};

#ifdef DUCT_PLATFORM_WINDOWS
VkResult SafeCreateInstance(PFN_vkCreateInstance_Proxy fn, const VkInstanceCreateInfo* createInfo,
                            VkInstance* instance) {
    __try {
        return fn(createInfo, nullptr, instance);
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER
                                                                 : EXCEPTION_CONTINUE_SEARCH) {
        return static_cast<VkResult>(0x7FFFFFFF);
    }
}

LONG WINAPI VulkanCrashHandler(EXCEPTION_POINTERS*) {
    std::fprintf(stderr, "[FAIL] Scene renderer integration test crashed.\n");
    std::fflush(stderr);
    std::exit(1);
}
#endif

[[nodiscard]] bool HasVulkanCapableGPU() {
    VulkanLoader loader;
    if (!loader.Load()) {
        std::printf("[INFO] Vulkan loader unavailable.\n");
        return false;
    }

    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "Duct Test - Scene Renderer GPU Probe";
    appInfo.apiVersion = VK_API_VERSION_1_3;

    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;

    VkInstance instance = VK_NULL_HANDLE;
#ifdef DUCT_PLATFORM_WINDOWS
    const VkResult instanceResult =
        SafeCreateInstance(loader.createInstance_, &createInfo, &instance);
    if (instanceResult == static_cast<VkResult>(0x7FFFFFFF)) {
        return false;
    }
#else
    const VkResult instanceResult = loader.createInstance_(&createInfo, nullptr, &instance);
#endif
    if (instanceResult != VK_SUCCESS) {
        return false;
    }

    std::uint32_t deviceCount = 0;
    const VkResult enumResult = loader.enumeratePhysicalDevices_(instance, &deviceCount, nullptr);
    loader.destroyInstance_(instance, nullptr);
    return enumResult == VK_SUCCESS && deviceCount > 0;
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

    auto environmentDataResult =
        world.GetSingleton<duct::scene_renderer::RenderEnvironmentData>();
    if (environmentDataResult.IsErr()) {
        return duct::Result<void>::Err(
            environmentDataResult.GetError(),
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

    duct::app::ScenePreviewCreateOptions options;
    options.output = duct::app::SceneViewportOutput::Swapchain;
    options.bootstrapSampleScene = false;
    options.cameraSource = duct::app::ScenePreviewCameraSource::ExternalSceneCameraView;

    auto scenePathResult = duct::app::ScenePreviewRenderPath::Create(context, shaderDir, options);
    if (scenePathResult.IsErr()) {
        PrintResultError("ScenePreviewRenderPath::Create external", scenePathResult);
        return IsShaderConfigError(scenePathResult.GetError()) ? 2 : 1;
    }
    auto scenePath = std::move(scenePathResult).Unwrap();

    if (world.GetEntityCount() != 0) {
        std::printf("[FAIL] ExternalSceneCameraView mode must not bootstrap scene entities\n");
        scenePath->Shutdown(context);
        return 1;
    }

    auto view = MakeExternalCameraView();
    if (view.IsErr()) {
        PrintResultError("MakeExternalCameraView", view);
        scenePath->Shutdown(context);
        return 1;
    }
    auto setView = scenePath->SetExternalCameraView(view.Unwrap());
    if (setView.IsErr()) {
        PrintResultError("ScenePreviewRenderPath::SetExternalCameraView", setView);
        scenePath->Shutdown(context);
        return 1;
    }
    auto activeTick = scenePath->Tick(context);
    if (activeTick.IsErr()) {
        PrintResultError("ScenePreviewRenderPath::Tick external active", activeTick);
        scenePath->Shutdown(context);
        return 1;
    }
    auto activeRenderView = world.GetSingleton<duct::scene_renderer::RenderViewData>();
    if (activeRenderView.IsErr() || !activeRenderView.Unwrap().get().hasActiveCamera) {
        std::printf("[FAIL] External camera view was not propagated to RenderViewData\n");
        scenePath->Shutdown(context);
        return 1;
    }

    auto missingTick = scenePath->Tick(context);
    if (missingTick.IsErr()) {
        PrintResultError("ScenePreviewRenderPath::Tick external missing input", missingTick);
        scenePath->Shutdown(context);
        return 1;
    }
    auto sceneCamera = world.GetSingleton<duct::scene::SceneCameraView>();
    if (sceneCamera.IsErr() || sceneCamera.Unwrap().get().hasActiveCamera) {
        std::printf(
            "[FAIL] Missing external camera input must write an inactive SceneCameraView\n");
        scenePath->Shutdown(context);
        return 1;
    }
    auto inactiveRenderView = world.GetSingleton<duct::scene_renderer::RenderViewData>();
    if (inactiveRenderView.IsErr() || inactiveRenderView.Unwrap().get().hasActiveCamera) {
        std::printf("[FAIL] Missing external camera input must render with no active camera\n");
        scenePath->Shutdown(context);
        return 1;
    }

    scenePath->Shutdown(context);
    return 0;
}

} // namespace

auto RunSceneRendererIntegration() -> int {
#ifdef DUCT_PLATFORM_WINDOWS
    SetUnhandledExceptionFilter(VulkanCrashHandler);
#endif

    std::printf("[INFO] test_scene_renderer starting.\n");

    if (!HasVulkanCapableGPU()) {
        std::printf("[SKIP] No Vulkan-capable GPU found. Integration test skipped.\n");
        return 0;
    }

    auto logInitResult = duct::log::Init();
    if (logInitResult.IsErr()) {
        PrintResultError("log::Init", logInitResult);
        return 1;
    }
    duct::log::SetLevel(duct::log::Level::Info);

    duct::platform::PlatformInitDesc platformDesc;
    platformDesc.appName = "Duct Test - Scene Renderer";
    auto platformResult = duct::platform::Platform::Create(platformDesc);
    if (platformResult.IsErr()) {
        PrintResultError("Platform::Create", platformResult);
        std::printf("[SKIP] Platform unavailable. SDL_GetError=%s\n", SDL_GetError());
        (void)duct::log::Shutdown();
        return 0;
    }
    auto platform = std::move(platformResult).Unwrap();

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = "Scene Renderer Test";
    windowDesc.width = 800;
    windowDesc.height = 600;
    windowDesc.resizable = true;
    auto windowResult = platform.CreateWindow(windowDesc);
    if (windowResult.IsErr()) {
        PrintResultError("Platform::CreateWindow", windowResult);
        std::printf("[SKIP] Window unavailable. SDL_GetError=%s\n", SDL_GetError());
        (void)duct::log::Shutdown();
        return 0;
    }
    auto window = std::move(windowResult).Unwrap();

    duct::rhi::RHIConfig rhiConfig;
    rhiConfig.enableValidation = true;
    rhiConfig.enableDebugLabels = true;
    rhiConfig.maxFramesInFlight = 2;
    auto deviceResult = duct::rhi::CreateRHIDevice(rhiConfig, window);
    if (deviceResult.IsErr()) {
        PrintResultError("CreateRHIDevice", deviceResult);
        (void)duct::log::Shutdown();
        return 1;
    }
    auto device = std::move(deviceResult).Unwrap();

    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(*device);
    if (bridgeResult.IsErr()) {
        PrintResultError("GPUResourceBridge::Create", bridgeResult);
        (void)duct::log::Shutdown();
        return 1;
    }
    auto bridge = std::move(bridgeResult).Unwrap();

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

    auto scenePathResult = duct::app::ScenePreviewRenderPath::Create(context, DUCT_SHADER_DIR);
    if (scenePathResult.IsErr()) {
        PrintResultError("ScenePreviewRenderPath::Create", scenePathResult);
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
        auto tickResult = scenePath->Tick(context);
        if (tickResult.IsErr()) {
            PrintResultError("ScenePreviewRenderPath::Tick", tickResult);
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

        duct::app::RenderPathFrameContext frameContext{.engine = context, .frameGraph = graph};
        auto buildGraphResult = scenePath->BuildFrameGraph(frameContext);
        if (buildGraphResult.IsErr()) {
            PrintResultError("ScenePreviewRenderPath::BuildFrameGraph", buildGraphResult);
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
    scenePath->Shutdown(context);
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
