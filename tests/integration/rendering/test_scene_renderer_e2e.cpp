// Integration test: Scene Renderer E2E — load .ductmesh from VFS through ResourceRegistry,
// upload to GPU, feed into SceneRenderer, verify draw commands.
//
// Requires a Vulkan-capable GPU and a display. Skips gracefully if none is available.
//
// Return semantics:
//   0 + SKIP:  environment missing (no GPU, no display)
//   0 + OK:    all passed
//   1 + FAIL:  engine logic failure

#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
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
#include "engine/rendering/gpu_upload/mesh_upload.h"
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
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/components/camera_view.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/systems/compute_world_transforms.h"

#include <gtest/gtest.h>

#include <array>

#include <cstdint>

#include <cstdio>

#include <cstdlib>

#include <filesystem>

#include <fstream>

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

#ifdef _WIN32

#include <process.h>
#else

#include <unistd.h>
#endif

namespace {

using duct::ErrorCode;
using duct::math::float2;
using duct::math::float3;
using duct::math::float4;
using duct::math::float4x4;
using duct::math::Quat;
using duct::resource::MeshResource;
using duct::resource::StaticMeshVertex;
using duct::rhi::BufferUsage;
using duct::rhi::MemoryUsage;

// ── Vulkan loader / GPU probe ──────────────────────────────────────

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
    std::fprintf(stderr, "[FAIL] Scene renderer E2E test crashed.\n");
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
    appInfo.pApplicationName = "Duct Test - Scene Renderer E2E GPU Probe";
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

// ── Error printing helpers ─────────────────────────────────────────

void PrintError(std::string_view step, ErrorCode code, std::string_view message) {
    std::printf("[FAIL] %.*s: ErrorCode=%u message=%.*s\n", static_cast<int>(step.size()),
                step.data(), static_cast<unsigned>(code), static_cast<int>(message.size()),
                message.data());
}

template <typename T> void PrintResultError(std::string_view step, const duct::Result<T>& result) {
    PrintError(step, result.GetError(), result.GetMessage());
}

[[maybe_unused]] void PrintResultError(std::string_view step, const duct::Result<void>& result) {
    PrintError(step, result.GetError(), result.GetMessage());
}

auto EnsureTransformDirtyQueue(duct::ecs::World& world) -> duct::scene::TransformDirtyQueue& {
    auto queueResult = world.GetSingleton<duct::scene::TransformDirtyQueue>();
    if (queueResult.IsOk()) {
        return queueResult.Unwrap().get();
    }
    return world.SetSingleton<duct::scene::TransformDirtyQueue>();
}

void QueueTransformDirty(duct::ecs::World& world, duct::ecs::EntityHandle entity) {
    auto& queue = EnsureTransformDirtyQueue(world);
    if (queue.queued.insert(entity).second) {
        queue.entities.push_back(entity);
    }
}

// ── Temp dir / VFS helpers ─────────────────────────────────────────

auto GetProcessIdForTempDir() -> int {
#ifdef _WIN32
    return _getpid();
#else
    return getpid();
#endif
}

auto CreateTempDir() -> std::filesystem::path {
    static std::uint32_t counter = 0;
    auto dir = std::filesystem::temp_directory_path() /
               ("duct_test_scene_renderer_e2e_" + std::to_string(GetProcessIdForTempDir()) + "_" +
                std::to_string(counter++));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    return dir;
}

void RemoveTempDir(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

void WriteBinaryFile(const std::filesystem::path& path, const std::vector<std::byte>& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    EXPECT_TRUE(file);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    EXPECT_TRUE(file.good());
}

// ── Mesh construction helpers ──────────────────────────────────────

auto MakeMeshWithSubmesh() -> MeshResource {
    std::vector<StaticMeshVertex> vertices = {
        {{-0.5f, -0.5f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{0.5f, -0.5f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{0.0f, 0.5f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
    };
    std::vector<std::uint32_t> indices = {0, 1, 2};
    std::vector<MeshResource::SubMesh> subMeshes = {{0, 3, 0}};
    return MeshResource(std::move(vertices), std::move(indices), std::move(subMeshes));
}

auto MakeTwoSubMeshMesh() -> MeshResource {
    std::vector<StaticMeshVertex> vertices = {
        // First triangle
        {{-1.0f, -0.5f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{-0.2f, -0.5f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.3f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{-0.6f, 0.5f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.15f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        // Second triangle
        {{0.2f, -0.5f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.7f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{1.0f, -0.5f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{0.6f, 0.5f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.85f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
    };
    std::vector<std::uint32_t> indices = {0, 1, 2, 3, 4, 5};
    std::vector<MeshResource::SubMesh> subMeshes = {
        {0, 3, 0},
        {3, 3, 1},
    };
    return MeshResource(std::move(vertices), std::move(indices), std::move(subMeshes));
}

// ── Write mesh to temp file and load through VFS+ResourceRegistry ──

struct LoadedMesh {
    std::filesystem::path tempDir;
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry registry;
    duct::resource::ResourceHandle<duct::resource::MeshResource> handle;

    LoadedMesh(const MeshResource& mesh, const std::string& filename) : registry(vfs) {
        tempDir = CreateTempDir();

        auto writeResult = duct::resource::WriteMeshToBytes(mesh);
        if (writeResult.IsErr()) {
            ADD_FAILURE() << writeResult.GetMessage();
            return;
        }
        auto bytes = std::move(writeResult).Unwrap();
        WriteBinaryFile(tempDir / filename, bytes);

        duct::io::MountDesc mount;
        mount.virtualRoot = "/test/";
        mount.physicalRoot = tempDir;
        auto mountResult = vfs.Mount(mount);
        if (mountResult.IsErr()) {
            ADD_FAILURE() << mountResult.GetMessage();
            return;
        }

        auto loadResult = registry.Load<duct::resource::MeshResource>("/test/" + filename);
        if (loadResult.IsErr()) {
            ADD_FAILURE() << loadResult.GetMessage();
            return;
        }
        handle = std::move(loadResult).Unwrap();
    }

    ~LoadedMesh() { RemoveTempDir(tempDir); }

    LoadedMesh(const LoadedMesh&) = delete;
    auto operator=(const LoadedMesh&) -> LoadedMesh& = delete;
};

// ── Test C1: UploadFromLoadedMesh ──────────────────────────────────

void TestUploadFromLoadedMesh(duct::rhi::RHIDevice& device, duct::gpu::GPUResourceBridge& bridge) {
    std::printf("[TEST] C1: UploadFromLoadedMesh\n");

    auto mesh = MakeMeshWithSubmesh();
    const auto expectedVerts = mesh.GetVertexCount();
    const auto expectedIndices = mesh.GetIndexCount();

    LoadedMesh loaded(mesh, "c1_mesh.ductmesh");

    auto getResult = loaded.registry.Get<duct::resource::MeshResource>(loaded.handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& loadedMesh = std::move(getResult).Unwrap().get();

    // Validate first.
    auto validation = duct::gpu_upload::ValidateMeshForUpload(loadedMesh);
    EXPECT_TRUE(validation.IsOk());

    // Upload.
    auto uploadResult = duct::gpu_upload::UploadMeshBuffers(device, bridge, loadedMesh);
    ASSERT_TRUE(uploadResult.IsOk());
    auto buffers = std::move(uploadResult).Unwrap();

    // Verify handles valid.
    EXPECT_TRUE(buffers.vertexBuffer.IsValid());
    EXPECT_TRUE(buffers.indexBuffer.IsValid());

    // Verify counts match.
    EXPECT_TRUE(buffers.vertexCount == expectedVerts);
    EXPECT_TRUE(buffers.indexCount == expectedIndices);

    duct::gpu_upload::DestroyMeshBuffers(device, buffers);

    std::printf("[PASS] C1: UploadFromLoadedMesh\n");
}

// ── Test C2: SceneRendererFromLoadedMesh ───────────────────────────

void TestSceneRendererFromLoadedMesh(duct::rhi::RHIDevice& device,
                                     duct::gpu::GPUResourceBridge& bridge) {
    std::printf("[TEST] C2: SceneRendererFromLoadedMesh\n");

    auto mesh = MakeMeshWithSubmesh();
    LoadedMesh loaded(mesh, "c2_mesh.ductmesh");

    auto getResult = loaded.registry.Get<duct::resource::MeshResource>(loaded.handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& loadedMesh = std::move(getResult).Unwrap().get();

    // Verify loaded mesh properties.
    EXPECT_TRUE(loadedMesh.GetVertexCount() > 0);
    EXPECT_TRUE(loadedMesh.GetIndexCount() > 0);
    EXPECT_TRUE(loadedMesh.GetSubMeshes().size() > 0);

    // Set up AssetRegistry.
    duct::resource::AssetRegistry assetRegistry;
    const duct::core::AssetId assetId{1, 0};
    const std::string vfsPath = "/test/c2_mesh.ductmesh";
    auto regResult = assetRegistry.RegisterAsset(
        assetId, vfsPath,
        duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    // Create ECS World.
    duct::ecs::World world;

    // Create renderable entity.
    auto renderableEntity = world.CreateEntity();
    {
        duct::scene::Transform transform;
        transform.position = {0.0f, 0.0f, 0.0f};
        auto addResult = world.AddComponent<duct::scene::Transform>(renderableEntity, transform);
        EXPECT_TRUE(addResult.IsOk());
    }
    {
        duct::scene::TransformDirty dirty{true};
        auto addResult = world.AddComponent<duct::scene::TransformDirty>(renderableEntity, dirty);
        EXPECT_TRUE(addResult.IsOk());
        QueueTransformDirty(world, renderableEntity);
    }
    {
        duct::scene::LocalToWorld ltw;
        auto addResult = world.AddComponent<duct::scene::LocalToWorld>(renderableEntity, ltw);
        EXPECT_TRUE(addResult.IsOk());
    }
    {
        duct::scene::MeshRenderer meshRenderer;
        meshRenderer.meshRef.assetId = assetId;
        meshRenderer.visible = true;
        auto addResult =
            world.AddComponent<duct::scene::MeshRenderer>(renderableEntity, meshRenderer);
        EXPECT_TRUE(addResult.IsOk());
    }

    // Create camera entity.
    auto cameraEntity = world.CreateEntity();
    {
        duct::scene::Transform camTransform;
        camTransform.position = {0.0f, 0.0f, 5.0f};
        auto addResult = world.AddComponent<duct::scene::Transform>(cameraEntity, camTransform);
        EXPECT_TRUE(addResult.IsOk());
    }
    {
        duct::scene::TransformDirty dirty{true};
        auto addResult = world.AddComponent<duct::scene::TransformDirty>(cameraEntity, dirty);
        EXPECT_TRUE(addResult.IsOk());
        QueueTransformDirty(world, cameraEntity);
    }
    {
        duct::scene::LocalToWorld camLtw;
        auto addResult = world.AddComponent<duct::scene::LocalToWorld>(cameraEntity, camLtw);
        EXPECT_TRUE(addResult.IsOk());
    }
    {
        duct::camera::CameraComponent cameraComp;
        cameraComp.active = true;
        auto addResult =
            world.AddComponent<duct::camera::CameraComponent>(cameraEntity, cameraComp);
        EXPECT_TRUE(addResult.IsOk());
    }

    // Compute world transforms.
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    // Write SceneViewport before camera update.
    world.SetSingleton<duct::scene::SceneViewport>(duct::scene::SceneViewport{16.0f / 9.0f});

    // Run CameraSystem to populate SceneCameraView.
    duct::camera::CameraSystem camSys(world);
    camSys.OnUpdate();

    // Run RenderCameraSystem to convert SceneCameraView to RenderViewData.
    duct::scene_renderer::RenderCameraSystem renderCamSys(world);
    renderCamSys.OnUpdate();

    // Create GpuMeshCache and SceneRenderer.
    duct::scene_renderer::GpuMeshCache meshCache(device, bridge);
    duct::scene_renderer::GpuTextureCache textureCache(device, bridge);

    std::array<duct::rhi::BindGroupLayoutEntry, 5> bindings{{
        {0, duct::rhi::BindingType::UniformBuffer, duct::rhi::ShaderStageMask::Fragment},
        {1, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
        {2, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
        {3, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
        {4, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
    }};
    duct::rhi::BindGroupLayoutDesc layoutDesc;
    layoutDesc.bindings = bindings;
    auto layoutResult = device.CreateBindGroupLayout(layoutDesc);
    ASSERT_TRUE(layoutResult.IsOk());
    auto materialLayout = std::move(layoutResult).Unwrap();

    duct::scene_renderer::GpuMaterialCache materialCache(device, bridge, materialLayout);
    duct::scene_renderer::SceneRenderer sceneRenderer(world, loaded.registry, assetRegistry,
                                                      meshCache, textureCache, materialCache);

    auto updateResult = sceneRenderer.OnUpdate();
    EXPECT_TRUE(updateResult.IsOk());

    // Verify draw commands.
    const auto& drawCommands = sceneRenderer.GetDrawCommands();
    EXPECT_TRUE(!drawCommands.empty());

    for (const auto& cmd : drawCommands) {
        EXPECT_TRUE(cmd.vertexBuffer.IsValid());
        EXPECT_TRUE(cmd.indexBuffer.IsValid());
        EXPECT_TRUE(cmd.indexCount > 0);
        EXPECT_TRUE(cmd.indexCount % 3 == 0);
    }

    materialCache.DestroyAll();
    textureCache.DestroyAll();
    meshCache.DestroyAll();
    device.DestroyBindGroupLayout(materialLayout);

    std::printf("[PASS] C2: SceneRendererFromLoadedMesh (%zu draw command(s))\n",
                drawCommands.size());
}

// ── Test C3: DrawCommandMaterialSlot ───────────────────────────────

void TestDrawCommandMaterialSlot(duct::rhi::RHIDevice& device,
                                 duct::gpu::GPUResourceBridge& bridge) {
    std::printf("[TEST] C3: DrawCommandMaterialSlot\n");

    auto mesh = MakeTwoSubMeshMesh();
    LoadedMesh loaded(mesh, "c3_mesh.ductmesh");

    auto getResult = loaded.registry.Get<duct::resource::MeshResource>(loaded.handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& loadedMesh = std::move(getResult).Unwrap().get();

    // Verify source mesh has 2 submeshes with different material slots.
    EXPECT_TRUE(loadedMesh.GetSubMeshes().size() == 2);
    EXPECT_TRUE(loadedMesh.GetSubMeshes()[0].materialSlot == 0);
    EXPECT_TRUE(loadedMesh.GetSubMeshes()[1].materialSlot == 1);

    // Set up AssetRegistry.
    duct::resource::AssetRegistry assetRegistry;
    const duct::core::AssetId assetId{2, 0};
    const std::string vfsPath = "/test/c3_mesh.ductmesh";
    auto regResult = assetRegistry.RegisterAsset(
        assetId, vfsPath,
        duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    // Create ECS World.
    duct::ecs::World world;

    // Create renderable entity.
    auto renderableEntity = world.CreateEntity();
    {
        duct::scene::Transform transform;
        auto addResult = world.AddComponent<duct::scene::Transform>(renderableEntity, transform);
        EXPECT_TRUE(addResult.IsOk());
    }
    {
        duct::scene::TransformDirty dirty{true};
        auto addResult = world.AddComponent<duct::scene::TransformDirty>(renderableEntity, dirty);
        EXPECT_TRUE(addResult.IsOk());
        QueueTransformDirty(world, renderableEntity);
    }
    {
        duct::scene::LocalToWorld ltw;
        auto addResult = world.AddComponent<duct::scene::LocalToWorld>(renderableEntity, ltw);
        EXPECT_TRUE(addResult.IsOk());
    }
    {
        duct::scene::MeshRenderer meshRenderer;
        meshRenderer.meshRef.assetId = assetId;
        meshRenderer.visible = true;
        auto addResult =
            world.AddComponent<duct::scene::MeshRenderer>(renderableEntity, meshRenderer);
        EXPECT_TRUE(addResult.IsOk());
    }

    // Create camera entity.
    auto cameraEntity = world.CreateEntity();
    {
        duct::scene::Transform camTransform;
        camTransform.position = {0.0f, 0.0f, 5.0f};
        auto addResult = world.AddComponent<duct::scene::Transform>(cameraEntity, camTransform);
        EXPECT_TRUE(addResult.IsOk());
    }
    {
        duct::scene::TransformDirty dirty{true};
        auto addResult = world.AddComponent<duct::scene::TransformDirty>(cameraEntity, dirty);
        EXPECT_TRUE(addResult.IsOk());
        QueueTransformDirty(world, cameraEntity);
    }
    {
        duct::scene::LocalToWorld camLtw;
        auto addResult = world.AddComponent<duct::scene::LocalToWorld>(cameraEntity, camLtw);
        EXPECT_TRUE(addResult.IsOk());
    }
    {
        duct::camera::CameraComponent cameraComp;
        cameraComp.active = true;
        auto addResult =
            world.AddComponent<duct::camera::CameraComponent>(cameraEntity, cameraComp);
        EXPECT_TRUE(addResult.IsOk());
    }

    // Compute world transforms.
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    // Write SceneViewport before camera update.
    world.SetSingleton<duct::scene::SceneViewport>(duct::scene::SceneViewport{16.0f / 9.0f});

    // Run CameraSystem to populate SceneCameraView.
    duct::camera::CameraSystem camSys(world);
    camSys.OnUpdate();

    // Run RenderCameraSystem to convert SceneCameraView to RenderViewData.
    duct::scene_renderer::RenderCameraSystem renderCamSys(world);
    renderCamSys.OnUpdate();

    // Create GpuMeshCache and SceneRenderer.
    duct::scene_renderer::GpuMeshCache meshCache(device, bridge);
    duct::scene_renderer::GpuTextureCache textureCache(device, bridge);

    std::array<duct::rhi::BindGroupLayoutEntry, 5> bindings{{
        {0, duct::rhi::BindingType::UniformBuffer, duct::rhi::ShaderStageMask::Fragment},
        {1, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
        {2, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
        {3, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
        {4, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
    }};
    duct::rhi::BindGroupLayoutDesc layoutDesc;
    layoutDesc.bindings = bindings;
    auto layoutResult = device.CreateBindGroupLayout(layoutDesc);
    ASSERT_TRUE(layoutResult.IsOk());
    auto materialLayout = std::move(layoutResult).Unwrap();

    duct::scene_renderer::GpuMaterialCache materialCache(device, bridge, materialLayout);
    duct::scene_renderer::SceneRenderer sceneRenderer(world, loaded.registry, assetRegistry,
                                                      meshCache, textureCache, materialCache);

    auto updateResult = sceneRenderer.OnUpdate();
    EXPECT_TRUE(updateResult.IsOk());

    // Verify draw commands.
    const auto& drawCommands = sceneRenderer.GetDrawCommands();
    EXPECT_TRUE(drawCommands.size() == 2);

    // First draw command should have materialSlot 0.
    EXPECT_TRUE(drawCommands[0].materialSlot == 0);

    // Second draw command should have materialSlot 1.
    EXPECT_TRUE(drawCommands[1].materialSlot == 1);

    // Both draw commands should have valid buffer handles.
    for (const auto& cmd : drawCommands) {
        EXPECT_TRUE(cmd.vertexBuffer.IsValid());
        EXPECT_TRUE(cmd.indexBuffer.IsValid());
        EXPECT_TRUE(cmd.indexCount > 0);
        EXPECT_TRUE(cmd.indexCount % 3 == 0);
    }

    materialCache.DestroyAll();
    textureCache.DestroyAll();
    meshCache.DestroyAll();
    device.DestroyBindGroupLayout(materialLayout);

    std::printf("[PASS] C3: DrawCommandMaterialSlot (%zu draw commands)\n", drawCommands.size());
}

} // namespace

auto RunSceneRendererE2EIntegration() -> int {
#ifdef DUCT_PLATFORM_WINDOWS
    SetUnhandledExceptionFilter(VulkanCrashHandler);
#endif

    std::printf("[INFO] test_scene_renderer_e2e starting.\n");

    if (!HasVulkanCapableGPU()) {
        std::printf("[SKIP] No Vulkan-capable GPU found. Integration test skipped.\n");
        return 0;
    }

    // ── Initialize logging ──────────────────────────────────────────
    auto logInitResult = duct::log::Init();
    if (logInitResult.IsErr()) {
        PrintResultError("log::Init", logInitResult);
        return 1;
    }
    duct::log::SetLevel(duct::log::Level::Info);

    // ── Create platform and window ──────────────────────────────────
    duct::platform::PlatformInitDesc platformDesc;
    platformDesc.appName = "Duct Test - Scene Renderer E2E";

    auto platformResult = duct::platform::Platform::Create(platformDesc);
    if (platformResult.IsErr()) {
        PrintResultError("Platform::Create", platformResult);
        std::printf("[SKIP] Platform::Create failed (no display).\n");
        (void)duct::log::Shutdown();
        return 0;
    }
    auto platform = std::move(platformResult).Unwrap();

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = "Scene Renderer E2E Test";
    windowDesc.width = 800;
    windowDesc.height = 600;
    windowDesc.resizable = true;

    auto windowResult = platform.CreateWindow(windowDesc);
    if (windowResult.IsErr()) {
        PrintResultError("Platform::CreateWindow", windowResult);
        std::printf("[SKIP] CreateWindow failed.\n");
        (void)duct::log::Shutdown();
        return 0;
    }
    auto window = std::move(windowResult).Unwrap();

    std::printf("[INFO] Platform and window created.\n");

    // ── Create RHI device ───────────────────────────────────────────
    duct::rhi::RHIConfig rhiConfig;
    rhiConfig.enableValidation = true;
    rhiConfig.maxFramesInFlight = 2;

    auto deviceResult = duct::rhi::CreateRHIDevice(rhiConfig, window);
    if (deviceResult.IsErr()) {
        PrintResultError("CreateRHIDevice", deviceResult);
        std::printf("[SKIP] CreateRHIDevice failed (no Vulkan runtime/GPU/driver).\n");
        (void)duct::log::Shutdown();
        return 0;
    }
    auto device = std::move(deviceResult).Unwrap();

    if (device->GetBackend() != duct::rhi::Backend::Vulkan) {
        std::printf("[FAIL] RHI device backend is not Vulkan.\n");
        (void)duct::log::Shutdown();
        return 1;
    }

    std::printf("[INFO] RHI device created (backend=Vulkan).\n");

    // ── Create GPUResourceBridge ────────────────────────────────────
    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(*device);
    if (bridgeResult.IsErr()) {
        PrintResultError("GPUResourceBridge::Create", bridgeResult);
        std::printf("[FAIL] Failed to create GPUResourceBridge.\n");
        device->WaitIdle();
        (void)duct::log::Shutdown();
        return 1;
    }
    auto bridge = std::move(bridgeResult).Unwrap();

    std::printf("[INFO] GPUResourceBridge created.\n");

    // ── Run tests ───────────────────────────────────────────────────
    TestUploadFromLoadedMesh(*device, *bridge);
    TestSceneRendererFromLoadedMesh(*device, *bridge);
    TestDrawCommandMaterialSlot(*device, *bridge);

    // ── Cleanup ─────────────────────────────────────────────────────
    device->WaitIdle();
    bridge.reset();
    device.reset();
    // Window and Platform destructors handle cleanup.

    (void)duct::log::Shutdown();

    std::printf("[OK] All Scene Renderer E2E tests passed.\n");
    return 0;
}

TEST(SceneRendererE2EIntegration, BuildsSceneRendererResources) {
    EXPECT_EQ(RunSceneRendererE2EIntegration(), 0);
}
