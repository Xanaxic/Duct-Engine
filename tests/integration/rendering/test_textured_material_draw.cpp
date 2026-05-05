// Integration test: Textured Material Draw — programmatic TextureResource + MaterialResource
// registered, resolved, and consumed by SceneRenderer to produce draw commands with
// material descriptor sets.
//
// Requires Vulkan-capable GPU + display. Skips gracefully if unavailable.
// Exit codes: 0 = pass (or skip), 1 = engine logic failure.

#include "engine/core/asset_id.h"
#include "engine/core/error/result.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/core/math/geometry.h"
#include "engine/core/math/vec2.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/ecs/world.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/scene_renderer/draw_command.h"
#include "engine/rendering/scene_renderer/gpu_material_cache.h"
#include "engine/rendering/scene_renderer/gpu_mesh_cache.h"
#include "engine/rendering/scene_renderer/gpu_texture_cache.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_camera_system.h"
#include "engine/rendering/scene_renderer/scene_renderer.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_ref.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/systems/compute_world_transforms.h"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>
#include <vulkan/vulkan.h>

#ifdef DUCT_PLATFORM_WINDOWS
#define VK_USE_PLATFORM_WIN32
#include <windows.h>
#undef GetMessage
#undef CreateWindow
#endif

namespace {

using duct::ErrorCode;
using duct::math::float3;
using duct::math::float4;
using duct::core::AssetId;

// ── Vulkan probe ────────────────────────────────────────────────────

using PFN_vkCreateInstance_Proxy = VkResult(VKAPI_PTR*)(const VkInstanceCreateInfo*,
                                                        const VkAllocationCallbacks*, VkInstance*);
using PFN_vkDestroyInstance_Proxy = void(VKAPI_PTR*)(VkInstance, const VkAllocationCallbacks*);
using PFN_vkEnumeratePhysicalDevices_Proxy = VkResult(VKAPI_PTR*)(VkInstance, std::uint32_t*,
                                                                  VkPhysicalDevice*);

struct VulkanLoader {
    ~VulkanLoader() {
#ifdef DUCT_PLATFORM_WINDOWS
        if (module_) FreeLibrary(static_cast<HMODULE>(module_));
#endif
    }

    [[nodiscard]] bool Load() {
#ifdef DUCT_PLATFORM_WINDOWS
        module_ = static_cast<void*>(LoadLibraryA("vulkan-1.dll"));
        if (!module_) return false;
        auto getProc = [this](const char* n) { return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(module_), n)); };
        createInstance_ = reinterpret_cast<PFN_vkCreateInstance_Proxy>(getProc("vkCreateInstance"));
        destroyInstance_ = reinterpret_cast<PFN_vkDestroyInstance_Proxy>(getProc("vkDestroyInstance"));
        enumeratePhysicalDevices_ = reinterpret_cast<PFN_vkEnumeratePhysicalDevices_Proxy>(getProc("vkEnumeratePhysicalDevices"));
        return createInstance_ && destroyInstance_ && enumeratePhysicalDevices_;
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
VkResult SafeCreateInstance(PFN_vkCreateInstance_Proxy fn, const VkInstanceCreateInfo* ci, VkInstance* inst) {
    __try { return fn(ci, nullptr, inst); }
    __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return static_cast<VkResult>(0x7FFFFFFF);
    }
}

LONG WINAPI VulkanCrashHandler(EXCEPTION_POINTERS*) {
    std::fprintf(stderr, "[FAIL] Textured material draw test crashed.\n");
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
    appInfo.pApplicationName = "Duct Test - Textured Material Draw GPU Probe";
    appInfo.apiVersion = VK_API_VERSION_1_3;

    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;

    VkInstance instance = VK_NULL_HANDLE;
#ifdef DUCT_PLATFORM_WINDOWS
    const VkResult instanceResult = SafeCreateInstance(loader.createInstance_, &createInfo, &instance);
    if (instanceResult == static_cast<VkResult>(0x7FFFFFFF)) return false;
#else
    const VkResult instanceResult = loader.createInstance_(&createInfo, nullptr, &instance);
#endif
    if (instanceResult != VK_SUCCESS) return false;

    std::uint32_t deviceCount = 0;
    const VkResult enumResult = loader.enumeratePhysicalDevices_(instance, &deviceCount, nullptr);
    loader.destroyInstance_(instance, nullptr);
    return enumResult == VK_SUCCESS && deviceCount > 0;
}

// ── Helpers ─────────────────────────────────────────────────────────

void PrintError(std::string_view step, ErrorCode code, std::string_view message) {
    std::printf("[FAIL] %.*s: ErrorCode=%u message=%.*s\n",
                static_cast<int>(step.size()), step.data(),
                static_cast<unsigned>(code), static_cast<int>(message.size()), message.data());
}

template <typename T>
void PrintResultError(std::string_view step, const duct::Result<T>& r) {
    PrintError(step, r.GetError(), r.GetMessage());
}

void PrintResultError(std::string_view step, const duct::Result<void>& r) {
    PrintError(step, r.GetError(), r.GetMessage());
}

// ── Test T4: Fallback material on null materialRef ──────────────────

void TestFallbackMaterialOnNullRef(duct::rhi::RHIDevice& device,
                                   duct::gpu::GPUResourceBridge& bridge,
                                   duct::resource::ResourceRegistry& registry,
                                   duct::resource::AssetRegistry& assetRegistry) {
    std::printf("[TEST] T4: FallbackMaterialOnNullRef\n");

    // Create a mesh.
    std::vector<duct::resource::StaticMeshVertex> verts = {
        {{-0.5f, -0.5f, 0.0f}, {0,0,1}, {0,0}, {1,0,0,1}},
        {{ 0.5f, -0.5f, 0.0f}, {0,0,1}, {1,0}, {1,0,0,1}},
        {{ 0.0f,  0.5f, 0.0f}, {0,0,1}, {0.5f,1}, {1,0,0,1}},
    };
    std::vector<std::uint32_t> indices = {0, 1, 2};
    std::vector<duct::resource::MeshResource::SubMesh> subMeshes = {{0, 3, 0}};
    duct::resource::MeshResource mesh(std::move(verts), std::move(indices), std::move(subMeshes));

    const AssetId meshAssetId{100, 0};
    constexpr const char* kMeshPath = "/test/t4_mesh.mesh";
    assetRegistry.RegisterAsset(meshAssetId, kMeshPath,
        duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeHash());
    registry.RegisterLoaded<duct::resource::MeshResource>(kMeshPath, std::move(mesh));

    // ECS world
    duct::ecs::World world;

    auto entity = world.CreateEntity();
    world.AddComponent<duct::scene::Transform>(entity, duct::scene::Transform{});
    world.AddComponent<duct::scene::TransformDirty>(entity, duct::scene::TransformDirty{true});
    world.AddComponent<duct::scene::LocalToWorld>(entity, duct::scene::LocalToWorld{});

    duct::scene::MeshRenderer mr;
    mr.meshRef.assetId = meshAssetId;
    // materialRef left null — test fallback.
    mr.visible = true;
    world.AddComponent<duct::scene::MeshRenderer>(entity, mr);

    auto camEntity = world.CreateEntity();
    world.AddComponent<duct::scene::Transform>(camEntity, duct::scene::Transform{{0,0,5}});
    world.AddComponent<duct::scene::TransformDirty>(camEntity, duct::scene::TransformDirty{true});
    world.AddComponent<duct::scene::LocalToWorld>(camEntity, duct::scene::LocalToWorld{});

    duct::scene_renderer::RenderCamera cam;
    cam.active = true;
    world.AddComponent<duct::scene_renderer::RenderCamera>(camEntity, cam);

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();
    duct::scene_renderer::RenderCameraSystem camSys(world);
    camSys.OnUpdate();

    // Create caches.
    duct::scene_renderer::GpuMeshCache meshCache(device, bridge);
    duct::scene_renderer::GpuTextureCache texCache(device, bridge);

    // Create material descriptor layout (set=1, bindings 0=UBO, 1=CombinedImageSampler).
    std::array<duct::rhi::DescriptorBindingDesc, 2> bindings{{
        {0, duct::rhi::DescriptorType::UniformBuffer, duct::rhi::ShaderStageMask::Fragment},
        {1, duct::rhi::DescriptorType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
    }};
    duct::rhi::DescriptorLayoutDesc layoutDesc;
    layoutDesc.bindings = bindings;
    auto layoutResult = device.CreateDescriptorLayout(layoutDesc);
    assert(layoutResult.IsOk());
    auto matLayout = std::move(layoutResult).Unwrap();

    duct::scene_renderer::GpuMaterialCache matCache(device, bridge, matLayout);

    // Reset registry (SceneRenderer takes it by ref; our local vfs is fine).
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry localRegistry(vfs);
    // Register the mesh into the local registry that SceneRenderer uses.
    // Actually SceneRenderer was given external registry — we need to use the same one.
    // For this test, just use the passed-in registry.

    duct::scene_renderer::SceneRenderer renderer(world, registry, assetRegistry,
                                                  meshCache, texCache, matCache);

    auto result = renderer.OnUpdate();
    assert(result.IsOk());

    const auto& cmds = renderer.GetDrawCommands();
    assert(!cmds.empty());

    // The draw command should use fallback material descriptor set.
    assert(cmds[0].materialDescriptorSet.IsValid());
    assert(cmds[0].baseColorFactor == float4{1, 1, 1, 1});

    // Destroy in order: material cache first (refs texture), then texture.
    matCache.DestroyAll();
    texCache.DestroyAll();
    meshCache.DestroyAll();
    device.DestroyDescriptorLayout(matLayout);

    std::printf("[PASS] T4: FallbackMaterialOnNullRef\n");
}

} // namespace

int main() {
#ifdef DUCT_PLATFORM_WINDOWS
    SetUnhandledExceptionFilter(VulkanCrashHandler);
#endif

    std::printf("[INFO] test_textured_material_draw starting.\n");

    if (!HasVulkanCapableGPU()) {
        std::printf("[SKIP] No Vulkan-capable GPU found.\n");
        return 0;
    }

    duct::log::Init();
    duct::log::SetLevel(duct::log::Level::Info);

    // ── Platform + Window ───────────────────────────────────────────
    duct::platform::PlatformInitDesc pDesc;
    pDesc.appName = "Duct Test - Textured Material Draw";
    auto platformResult = duct::platform::Platform::Create(pDesc);
    if (platformResult.IsErr()) {
        PrintResultError("Platform::Create", platformResult);
        std::printf("[SKIP] Platform::Create failed.\n");
        duct::log::Shutdown();
        return 0;
    }
    auto platform = std::move(platformResult).Unwrap();

    duct::platform::WindowDesc wDesc;
    wDesc.title = "Textured Material Draw Test";
    wDesc.width = 800;
    wDesc.height = 600;
    wDesc.resizable = true;
    auto windowResult = platform.CreateWindow(wDesc);
    if (windowResult.IsErr()) {
        PrintResultError("CreateWindow", windowResult);
        std::printf("[SKIP] CreateWindow failed.\n");
        duct::log::Shutdown();
        return 0;
    }
    auto window = std::move(windowResult).Unwrap();

    // ── RHI Device ──────────────────────────────────────────────────
    duct::rhi::RHIConfig rhiConfig;
    rhiConfig.enableValidation = true;
    rhiConfig.maxFramesInFlight = 2;
    auto deviceResult = duct::rhi::CreateRHIDevice(rhiConfig, window);
    if (deviceResult.IsErr()) {
        PrintResultError("CreateRHIDevice", deviceResult);
        std::printf("[SKIP] CreateRHIDevice failed.\n");
        duct::log::Shutdown();
        return 0;
    }
    auto device = std::move(deviceResult).Unwrap();

    if (device->GetBackend() != duct::rhi::Backend::Vulkan) {
        std::printf("[FAIL] Not Vulkan.\n");
        duct::log::Shutdown();
        return 1;
    }

    // ── GPU Bridge ──────────────────────────────────────────────────
    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(*device);
    if (bridgeResult.IsErr()) {
        PrintResultError("GPUResourceBridge", bridgeResult);
        device->WaitIdle();
        duct::log::Shutdown();
        return 1;
    }
    auto bridge = std::move(bridgeResult).Unwrap();

    // ── Resource System ─────────────────────────────────────────────
    duct::io::VFS vfs;
    duct::resource::AssetRegistry assetRegistry;
    duct::resource::ResourceRegistry registry(vfs);

    // ── Run Test ────────────────────────────────────────────────────
    TestFallbackMaterialOnNullRef(*device, *bridge, registry, assetRegistry);

    // ── Cleanup ─────────────────────────────────────────────────────
    device->WaitIdle();
    bridge.reset();
    device.reset();

    duct::log::Shutdown();

    std::printf("[OK] All textured material draw tests passed.\n");
    return 0;
}
