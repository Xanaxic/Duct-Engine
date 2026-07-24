// Integration test: Textured Material Draw — programmatic TextureResource + MaterialResource
// registered, resolved, and consumed by SceneRenderer into render items with
// resident material bind groups.
//
// Requires Vulkan-capable GPU + display. Skips gracefully if unavailable.
// Returns a structured GPU test outcome so GTest XML distinguishes environment skips from passes.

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
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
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
#include "engine/scene/components/camera_view.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/gpu_test_helpers.h"

#include <gtest/gtest.h>

#include <array>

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
using duct::core::AssetId;
using duct::math::float3;
using duct::math::float4;

// ── Vulkan probe ────────────────────────────────────────────────────

using PFN_vkCreateInstance_Proxy = VkResult(VKAPI_PTR*)(const VkInstanceCreateInfo*,
                                                        const VkAllocationCallbacks*, VkInstance*);
using PFN_vkDestroyInstance_Proxy = void(VKAPI_PTR*)(VkInstance, const VkAllocationCallbacks*);
using PFN_vkEnumeratePhysicalDevices_Proxy = VkResult(VKAPI_PTR*)(VkInstance, std::uint32_t*,
                                                                  VkPhysicalDevice*);

struct VulkanLoader {
    ~VulkanLoader() {
#ifdef DUCT_PLATFORM_WINDOWS
        if (module_)
            FreeLibrary(static_cast<HMODULE>(module_));
#endif
    }

    [[nodiscard]] bool Load() {
#ifdef DUCT_PLATFORM_WINDOWS
        module_ = static_cast<void*>(LoadLibraryA("vulkan-1.dll"));
        if (!module_)
            return false;
        auto getProc = [this](const char* n) {
            return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(module_), n));
        };
        createInstance_ = reinterpret_cast<PFN_vkCreateInstance_Proxy>(getProc("vkCreateInstance"));
        destroyInstance_ =
            reinterpret_cast<PFN_vkDestroyInstance_Proxy>(getProc("vkDestroyInstance"));
        enumeratePhysicalDevices_ = reinterpret_cast<PFN_vkEnumeratePhysicalDevices_Proxy>(
            getProc("vkEnumeratePhysicalDevices"));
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
VkResult SafeCreateInstance(PFN_vkCreateInstance_Proxy fn, const VkInstanceCreateInfo* ci,
                            VkInstance* inst) {
    __try {
        return fn(ci, nullptr, inst);
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER
                                                                 : EXCEPTION_CONTINUE_SEARCH) {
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
    const VkResult instanceResult =
        SafeCreateInstance(loader.createInstance_, &createInfo, &instance);
    if (instanceResult == static_cast<VkResult>(0x7FFFFFFF))
        return false;
#else
    const VkResult instanceResult = loader.createInstance_(&createInfo, nullptr, &instance);
#endif
    if (instanceResult != VK_SUCCESS)
        return false;

    std::uint32_t deviceCount = 0;
    const VkResult enumResult = loader.enumeratePhysicalDevices_(instance, &deviceCount, nullptr);
    loader.destroyInstance_(instance, nullptr);
    return enumResult == VK_SUCCESS && deviceCount > 0;
}

// ── Helpers ─────────────────────────────────────────────────────────

void PrintError(std::string_view step, ErrorCode code, std::string_view message) {
    std::printf("[FAIL] %.*s: ErrorCode=%u message=%.*s\n", static_cast<int>(step.size()),
                step.data(), static_cast<unsigned>(code), static_cast<int>(message.size()),
                message.data());
}

template <typename T> void PrintResultError(std::string_view step, const duct::Result<T>& r) {
    PrintError(step, r.GetError().Code(), r.GetError().Message());
}

[[maybe_unused]] void PrintResultError(std::string_view step, const duct::Result<void>& r) {
    PrintError(step, r.GetError().Code(), r.GetError().Message());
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

auto CreateMaterialBindGroupLayout(duct::rhi::RHIDevice& device)
    -> duct::Result<duct::rhi::BindGroupLayoutHandle> {
    std::array<duct::rhi::BindGroupLayoutEntry, 5> bindings{{
        {0, duct::rhi::BindingType::UniformBuffer, duct::rhi::ShaderStageMask::Fragment},
        {1, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
        {2, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
        {3, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
        {4, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
    }};
    duct::rhi::BindGroupLayoutDesc layoutDesc;
    layoutDesc.bindings = bindings;
    return device.CreateBindGroupLayout(layoutDesc);
}

// ── Test T4: Null materialRef is a hard renderer error ──────────────

void TestNullMaterialRefReturnsError(duct::rhi::RHIDevice& device,
                                     duct::gpu_runtime::GpuRuntime& gpuRuntime,
                                     duct::resource::ResourceRegistry& registry,
                                     duct::resource::AssetRegistry& assetRegistry) {
    std::printf("[TEST] T4: NullMaterialRefReturnsError\n");

    // Create a mesh.
    std::vector<duct::resource::StaticMeshVertex> verts = {
        {{-0.5f, -0.5f, 0.0f}, {0, 0, 1}, {0, 0}, {1, 0, 0, 1}},
        {{0.5f, -0.5f, 0.0f}, {0, 0, 1}, {1, 0}, {1, 0, 0, 1}},
        {{0.0f, 0.5f, 0.0f}, {0, 0, 1}, {0.5f, 1}, {1, 0, 0, 1}},
    };
    std::vector<std::uint32_t> indices = {0, 1, 2};
    std::vector<duct::resource::MeshResource::SubMesh> subMeshes = {{0, 3, 0}};
    duct::resource::MeshResource mesh(std::move(verts), std::move(indices), std::move(subMeshes));

    const AssetId meshAssetId{100, 0};
    constexpr const char* kMeshPath = "/test/t4_mesh.mesh";
    auto registerMeshAssetResult = assetRegistry.RegisterAsset(
        meshAssetId, kMeshPath,
        duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeHash());
    EXPECT_TRUE(registerMeshAssetResult.IsOk());
    auto registerMeshResult =
        registry.RegisterLoaded<duct::resource::MeshResource>(kMeshPath, std::move(mesh));
    EXPECT_TRUE(registerMeshResult.IsOk());

    // ECS world
    duct::ecs::World world;

    auto entity = world.CreateEntity();
    auto transformResult =
        world.AddComponent<duct::scene::Transform>(entity, duct::scene::Transform{});
    EXPECT_TRUE(transformResult.IsOk());
    auto dirtyResult =
        world.AddComponent<duct::scene::TransformDirty>(entity, duct::scene::TransformDirty{true});
    EXPECT_TRUE(dirtyResult.IsOk());
    QueueTransformDirty(world, entity);
    auto localToWorldResult =
        world.AddComponent<duct::scene::LocalToWorld>(entity, duct::scene::LocalToWorld{});
    EXPECT_TRUE(localToWorldResult.IsOk());

    duct::scene::MeshRenderer mr;
    mr.meshRef.assetId = meshAssetId;
    // materialRef left null — product renderer must surface this as a hard error.
    mr.visible = true;
    auto meshRendererResult = world.AddComponent<duct::scene::MeshRenderer>(entity, mr);
    EXPECT_TRUE(meshRendererResult.IsOk());

    auto camEntity = world.CreateEntity();
    auto cameraTransformResult =
        world.AddComponent<duct::scene::Transform>(camEntity, duct::scene::Transform{{0, 0, 5}});
    EXPECT_TRUE(cameraTransformResult.IsOk());
    auto cameraDirtyResult = world.AddComponent<duct::scene::TransformDirty>(
        camEntity, duct::scene::TransformDirty{true});
    EXPECT_TRUE(cameraDirtyResult.IsOk());
    QueueTransformDirty(world, camEntity);
    auto cameraLocalToWorldResult =
        world.AddComponent<duct::scene::LocalToWorld>(camEntity, duct::scene::LocalToWorld{});
    EXPECT_TRUE(cameraLocalToWorldResult.IsOk());

    duct::camera::CameraComponent cam;
    cam.active = true;
    auto cameraResult = world.AddComponent<duct::camera::CameraComponent>(camEntity, cam);
    EXPECT_TRUE(cameraResult.IsOk());

    // Write SceneViewport before camera update.
    world.SetSingleton<duct::scene::SceneViewport>(duct::scene::SceneViewport{16.0f / 9.0f});

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem camSys(world);
    camSys.OnUpdate();
    duct::scene_renderer::RenderCameraSystem renderCamSys(world);
    renderCamSys.OnUpdate();

    auto layoutResult = CreateMaterialBindGroupLayout(device);
    ASSERT_TRUE(layoutResult.IsOk());
    auto matLayout = std::move(layoutResult).Unwrap();
    auto environmentLayoutResult =
        duct::render_residency::RenderResidencyManager::CreateEnvironmentBindGroupLayout(device);
    ASSERT_TRUE(environmentLayoutResult.IsOk()) << environmentLayoutResult.GetError().Message();
    auto environmentLayout = environmentLayoutResult.Unwrap();

    duct::render_residency::RenderResidencyManager residency(device, gpuRuntime, matLayout,
                                                             environmentLayout);
    duct::scene_renderer::SceneRenderer renderer(world, registry, assetRegistry, residency);

    auto result = renderer.OnUpdate();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    const auto& metrics = renderer.GetFrameMetrics();
    EXPECT_EQ(metrics.hardResourceErrorCount, 1u);
    EXPECT_EQ(metrics.generatedRenderItemCount, 0u);

    const auto& renderItems = renderer.GetRenderItemBatch().GetItems();
    EXPECT_TRUE(renderItems.empty());

    residency.Shutdown();
    device.DestroyBindGroupLayout(matLayout);
    device.DestroyBindGroupLayout(environmentLayout);

    std::printf("[PASS] T4: NullMaterialRefReturnsError\n");
}

// ── Test T5: Registered material + albedo texture reaches material cache ───

void TestAlbedoTextureInMaterialCache(duct::rhi::RHIDevice& device,
                                      duct::gpu_runtime::GpuRuntime& gpuRuntime,
                                      duct::resource::ResourceRegistry& registry,
                                      duct::resource::AssetRegistry& assetRegistry) {
    std::printf("[TEST] T5: AlbedoTextureInMaterialCache\n");

    std::vector<duct::resource::StaticMeshVertex> verts = {
        {{-0.5f, -0.5f, 0.0f}, {0, 0, 1}, {0, 0}, {1, 0, 0, 1}},
        {{0.5f, -0.5f, 0.0f}, {0, 0, 1}, {1, 0}, {1, 0, 0, 1}},
        {{0.0f, 0.5f, 0.0f}, {0, 0, 1}, {0.5f, 1}, {1, 0, 0, 1}},
    };
    std::vector<std::uint32_t> indices = {0, 1, 2};
    std::vector<duct::resource::MeshResource::SubMesh> subMeshes = {{0, 3, 0}};
    duct::resource::MeshResource mesh(std::move(verts), std::move(indices), std::move(subMeshes));

    const AssetId meshAssetId{200, 0};
    constexpr const char* kMeshPath = "/test/t5_mesh.mesh";
    auto registerMeshAssetResult = assetRegistry.RegisterAsset(
        meshAssetId, kMeshPath,
        duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeHash());
    EXPECT_TRUE(registerMeshAssetResult.IsOk());
    auto registerMeshResult =
        registry.RegisterLoaded<duct::resource::MeshResource>(kMeshPath, std::move(mesh));
    EXPECT_TRUE(registerMeshResult.IsOk());

    std::vector<std::byte> pixels(4 * 4);
    for (std::size_t i = 0; i < 4; ++i) {
        pixels[i * 4 + 0] = static_cast<std::byte>(255);
        pixels[i * 4 + 1] = static_cast<std::byte>(32);
        pixels[i * 4 + 2] = static_cast<std::byte>(16);
        pixels[i * 4 + 3] = static_cast<std::byte>(255);
    }
    duct::resource::TextureResource texture(2, 2, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                                            std::move(pixels));

    const AssetId textureAssetId{201, 0};
    constexpr const char* kTexturePath = "/test/t5_albedo.texture";
    auto registerTextureAssetResult = assetRegistry.RegisterAsset(
        textureAssetId, kTexturePath,
        duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeHash());
    EXPECT_TRUE(registerTextureAssetResult.IsOk());
    auto registerTextureResult =
        registry.RegisterLoaded<duct::resource::TextureResource>(kTexturePath, std::move(texture));
    EXPECT_TRUE(registerTextureResult.IsOk());

    duct::resource::MaterialTextureSlots slots;
    slots.albedoMap.assetId = textureAssetId;
    duct::resource::MaterialResource material(
        float4{0.25f, 0.5f, 0.75f, 1.0f}, 0.0f, 0.5f, 1.0f, float3{0.0f, 0.0f, 0.0f}, slots,
        duct::resource::MaterialAlphaMode::Opaque, 0.5f, false);

    const AssetId materialAssetId{202, 0};
    constexpr const char* kMaterialPath = "/test/t5_material.material";
    auto registerMaterialAssetResult = assetRegistry.RegisterAsset(
        materialAssetId, kMaterialPath,
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeHash());
    EXPECT_TRUE(registerMaterialAssetResult.IsOk());
    auto registerMaterialResult = registry.RegisterLoaded<duct::resource::MaterialResource>(
        kMaterialPath, std::move(material));
    EXPECT_TRUE(registerMaterialResult.IsOk());

    duct::ecs::World world;

    auto entity = world.CreateEntity();
    auto transformResult =
        world.AddComponent<duct::scene::Transform>(entity, duct::scene::Transform{});
    EXPECT_TRUE(transformResult.IsOk());
    auto dirtyResult =
        world.AddComponent<duct::scene::TransformDirty>(entity, duct::scene::TransformDirty{true});
    EXPECT_TRUE(dirtyResult.IsOk());
    QueueTransformDirty(world, entity);
    auto localToWorldResult =
        world.AddComponent<duct::scene::LocalToWorld>(entity, duct::scene::LocalToWorld{});
    EXPECT_TRUE(localToWorldResult.IsOk());

    duct::scene::MeshRenderer mr;
    mr.meshRef.assetId = meshAssetId;
    mr.materialRef.assetId = materialAssetId;
    mr.visible = true;
    auto meshRendererResult = world.AddComponent<duct::scene::MeshRenderer>(entity, mr);
    EXPECT_TRUE(meshRendererResult.IsOk());

    auto camEntity = world.CreateEntity();
    auto cameraTransformResult =
        world.AddComponent<duct::scene::Transform>(camEntity, duct::scene::Transform{{0, 0, 5}});
    EXPECT_TRUE(cameraTransformResult.IsOk());
    auto cameraDirtyResult = world.AddComponent<duct::scene::TransformDirty>(
        camEntity, duct::scene::TransformDirty{true});
    EXPECT_TRUE(cameraDirtyResult.IsOk());
    QueueTransformDirty(world, camEntity);
    auto cameraLocalToWorldResult =
        world.AddComponent<duct::scene::LocalToWorld>(camEntity, duct::scene::LocalToWorld{});
    EXPECT_TRUE(cameraLocalToWorldResult.IsOk());

    duct::camera::CameraComponent cam;
    cam.active = true;
    auto cameraResult = world.AddComponent<duct::camera::CameraComponent>(camEntity, cam);
    EXPECT_TRUE(cameraResult.IsOk());

    // Write SceneViewport before camera update.
    world.SetSingleton<duct::scene::SceneViewport>(duct::scene::SceneViewport{16.0f / 9.0f});

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem camSys(world);
    camSys.OnUpdate();
    duct::scene_renderer::RenderCameraSystem renderCamSys(world);
    renderCamSys.OnUpdate();

    auto layoutResult = CreateMaterialBindGroupLayout(device);
    ASSERT_TRUE(layoutResult.IsOk());
    auto matLayout = std::move(layoutResult).Unwrap();
    auto environmentLayoutResult =
        duct::render_residency::RenderResidencyManager::CreateEnvironmentBindGroupLayout(device);
    ASSERT_TRUE(environmentLayoutResult.IsOk()) << environmentLayoutResult.GetError().Message();
    auto environmentLayout = environmentLayoutResult.Unwrap();

    duct::render_residency::RenderResidencyManager residency(device, gpuRuntime, matLayout,
                                                             environmentLayout);
    duct::scene_renderer::SceneRenderer renderer(world, registry, assetRegistry, residency);

    auto result = renderer.OnUpdate();
    EXPECT_TRUE(result.IsOk());

    const auto& renderItems = renderer.GetRenderItemBatch().GetItems();
    EXPECT_TRUE(renderItems.size() == 1);
    EXPECT_TRUE(!renderItems[0].resolvedMaterial.IsNull());
    EXPECT_TRUE(renderItems[0].materialAssetId == materialAssetId);
    EXPECT_EQ(renderItems[0].indexCount, 3u);
    EXPECT_GE(residency.Metrics().residentMaterialCount, 1u);
    EXPECT_GT(residency.Metrics().residentMaterialBytes, 0u);

    residency.Shutdown();
    device.DestroyBindGroupLayout(matLayout);
    device.DestroyBindGroupLayout(environmentLayout);

    std::printf("[PASS] T5: AlbedoTextureInMaterialCache\n");
}

// ── Test T6: Multiple materials produce distinct draw material data ─────────

void TestMultiMaterialDraw(duct::rhi::RHIDevice& device, duct::gpu_runtime::GpuRuntime& gpuRuntime,
                           duct::resource::ResourceRegistry& registry,
                           duct::resource::AssetRegistry& assetRegistry) {
    std::printf("[TEST] T6: MultiMaterialDraw\n");

    std::vector<duct::resource::StaticMeshVertex> verts = {
        {{-0.5f, -0.5f, 0.0f}, {0, 0, 1}, {0, 0}, {1, 0, 0, 1}},
        {{0.5f, -0.5f, 0.0f}, {0, 0, 1}, {1, 0}, {1, 0, 0, 1}},
        {{0.0f, 0.5f, 0.0f}, {0, 0, 1}, {0.5f, 1}, {1, 0, 0, 1}},
    };
    std::vector<std::uint32_t> indices = {0, 1, 2};
    std::vector<duct::resource::MeshResource::SubMesh> subMeshes = {{0, 3, 0}};
    duct::resource::MeshResource mesh(std::move(verts), std::move(indices), std::move(subMeshes));

    const AssetId meshAssetId{300, 0};
    constexpr const char* kMeshPath = "/test/t6_mesh.mesh";
    auto registerMeshAssetResult = assetRegistry.RegisterAsset(
        meshAssetId, kMeshPath,
        duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeHash());
    EXPECT_TRUE(registerMeshAssetResult.IsOk());
    auto registerMeshResult =
        registry.RegisterLoaded<duct::resource::MeshResource>(kMeshPath, std::move(mesh));
    EXPECT_TRUE(registerMeshResult.IsOk());

    const AssetId redMaterialAssetId{301, 0};
    constexpr const char* kRedMaterialPath = "/test/t6_red.material";
    duct::resource::MaterialResource redMaterial(
        float4{1.0f, 0.0f, 0.0f, 1.0f}, 0.0f, 0.5f, 1.0f, float3{0.0f, 0.0f, 0.0f},
        duct::resource::MaterialTextureSlots{}, duct::resource::MaterialAlphaMode::Opaque, 0.5f,
        false);
    auto registerRedAssetResult = assetRegistry.RegisterAsset(
        redMaterialAssetId, kRedMaterialPath,
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeHash());
    EXPECT_TRUE(registerRedAssetResult.IsOk());
    auto registerRedResult = registry.RegisterLoaded<duct::resource::MaterialResource>(
        kRedMaterialPath, std::move(redMaterial));
    EXPECT_TRUE(registerRedResult.IsOk());

    const AssetId greenMaterialAssetId{302, 0};
    constexpr const char* kGreenMaterialPath = "/test/t6_green.material";
    duct::resource::MaterialResource greenMaterial(
        float4{0.0f, 1.0f, 0.0f, 1.0f}, 0.0f, 0.5f, 1.0f, float3{0.0f, 0.0f, 0.0f},
        duct::resource::MaterialTextureSlots{}, duct::resource::MaterialAlphaMode::Opaque, 0.5f,
        false);
    auto registerGreenAssetResult = assetRegistry.RegisterAsset(
        greenMaterialAssetId, kGreenMaterialPath,
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeHash());
    EXPECT_TRUE(registerGreenAssetResult.IsOk());
    auto registerGreenResult = registry.RegisterLoaded<duct::resource::MaterialResource>(
        kGreenMaterialPath, std::move(greenMaterial));
    EXPECT_TRUE(registerGreenResult.IsOk());

    duct::ecs::World world;

    auto addRenderable = [&world, meshAssetId](AssetId materialAssetId, float x) {
        auto entity = world.CreateEntity();
        duct::scene::Transform transform;
        transform.position = float3{x, 0.0f, 0.0f};
        auto transformResult = world.AddComponent<duct::scene::Transform>(entity, transform);
        EXPECT_TRUE(transformResult.IsOk());
        auto dirtyResult = world.AddComponent<duct::scene::TransformDirty>(
            entity, duct::scene::TransformDirty{true});
        EXPECT_TRUE(dirtyResult.IsOk());
        QueueTransformDirty(world, entity);
        auto localToWorldResult =
            world.AddComponent<duct::scene::LocalToWorld>(entity, duct::scene::LocalToWorld{});
        EXPECT_TRUE(localToWorldResult.IsOk());

        duct::scene::MeshRenderer mr;
        mr.meshRef.assetId = meshAssetId;
        mr.materialRef.assetId = materialAssetId;
        mr.visible = true;
        auto meshRendererResult = world.AddComponent<duct::scene::MeshRenderer>(entity, mr);
        EXPECT_TRUE(meshRendererResult.IsOk());
    };

    addRenderable(redMaterialAssetId, -1.0f);
    addRenderable(greenMaterialAssetId, 1.0f);

    auto camEntity = world.CreateEntity();
    auto cameraTransformResult =
        world.AddComponent<duct::scene::Transform>(camEntity, duct::scene::Transform{{0, 0, 5}});
    EXPECT_TRUE(cameraTransformResult.IsOk());
    auto cameraDirtyResult = world.AddComponent<duct::scene::TransformDirty>(
        camEntity, duct::scene::TransformDirty{true});
    EXPECT_TRUE(cameraDirtyResult.IsOk());
    QueueTransformDirty(world, camEntity);
    auto cameraLocalToWorldResult =
        world.AddComponent<duct::scene::LocalToWorld>(camEntity, duct::scene::LocalToWorld{});
    EXPECT_TRUE(cameraLocalToWorldResult.IsOk());

    duct::camera::CameraComponent cam;
    cam.active = true;
    auto cameraResult = world.AddComponent<duct::camera::CameraComponent>(camEntity, cam);
    EXPECT_TRUE(cameraResult.IsOk());

    // Write SceneViewport before camera update.
    world.SetSingleton<duct::scene::SceneViewport>(duct::scene::SceneViewport{16.0f / 9.0f});

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem camSys(world);
    camSys.OnUpdate();
    duct::scene_renderer::RenderCameraSystem renderCamSys(world);
    renderCamSys.OnUpdate();

    auto layoutResult = CreateMaterialBindGroupLayout(device);
    ASSERT_TRUE(layoutResult.IsOk());
    auto matLayout = std::move(layoutResult).Unwrap();
    auto environmentLayoutResult =
        duct::render_residency::RenderResidencyManager::CreateEnvironmentBindGroupLayout(device);
    ASSERT_TRUE(environmentLayoutResult.IsOk()) << environmentLayoutResult.GetError().Message();
    auto environmentLayout = environmentLayoutResult.Unwrap();

    duct::render_residency::RenderResidencyManager residency(device, gpuRuntime, matLayout,
                                                             environmentLayout);
    duct::scene_renderer::SceneRenderer renderer(world, registry, assetRegistry, residency);

    auto result = renderer.OnUpdate();
    EXPECT_TRUE(result.IsOk());

    const auto& renderItems = renderer.GetRenderItemBatch().GetItems();
    EXPECT_TRUE(renderItems.size() == 2);
    EXPECT_GE(residency.Metrics().residentMaterialCount, 2u);
    EXPECT_GT(residency.Metrics().residentMaterialBytes, 0u);

    bool sawRed = false;
    bool sawGreen = false;
    for (const auto& item : renderItems) {
        EXPECT_TRUE(!item.resolvedMesh.IsNull());
        EXPECT_TRUE(!item.resolvedMaterial.IsNull());
        EXPECT_EQ(item.indexCount, 3u);
        sawRed = sawRed || (item.materialAssetId == redMaterialAssetId);
        sawGreen = sawGreen || (item.materialAssetId == greenMaterialAssetId);
    }
    EXPECT_TRUE(sawRed);
    EXPECT_TRUE(sawGreen);

    residency.Shutdown();
    device.DestroyBindGroupLayout(matLayout);
    device.DestroyBindGroupLayout(environmentLayout);

    std::printf("[PASS] T6: MultiMaterialDraw\n");
}

} // namespace

auto RunTexturedMaterialDrawIntegration() -> duct::tests::rendering::GpuTestOutcome {
#ifdef DUCT_PLATFORM_WINDOWS
    SetUnhandledExceptionFilter(VulkanCrashHandler);
#endif

    std::printf("[INFO] test_textured_material_draw starting.\n");

    if (!HasVulkanCapableGPU()) {
        std::printf("[SKIP] No Vulkan-capable GPU found.\n");
        return duct::tests::rendering::GpuTestOutcome::Skipped("No Vulkan-capable GPU found");
    }

    auto logInitResult = duct::log::Init();
    if (logInitResult.IsErr()) {
        PrintResultError("log::Init", logInitResult);
        return duct::tests::rendering::GpuTestOutcome::Failed("log::Init failed");
    }
    duct::log::SetLevel(duct::log::Level::Info);

    // ── Platform + Window ───────────────────────────────────────────
    duct::platform::PlatformInitDesc pDesc;
    pDesc.appName = "Duct Test - Textured Material Draw";
    auto platformResult = duct::platform::Platform::Create(pDesc);
    if (platformResult.IsErr()) {
        PrintResultError("Platform::Create", platformResult);
        std::printf("[SKIP] Platform::Create failed.\n");
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Skipped("Platform::Create failed");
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
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Skipped("CreateWindow failed");
    }
    auto window = std::move(windowResult).Unwrap();

    // ── RHI Device ──────────────────────────────────────────────────
    duct::rhi::RHIConfig rhiConfig;
    rhiConfig.validationPolicy = duct::rhi::RHIValidationPolicy::Optional;
    rhiConfig.maxFramesInFlight = 2;
    auto adapterSelection = duct::tests::rendering::SelectGpuTestAdapter(rhiConfig, window);
    if (adapterSelection.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Skipped(std::string(adapterSelection.step) +
                                                               ": " + adapterSelection.message);
    }
    if (adapterSelection.status != duct::tests::rendering::GpuWindowSetupStatus::Ready) {
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(std::string(adapterSelection.step) +
                                                              ": " + adapterSelection.message);
    }

    auto deviceResult = duct::rhi::CreateRHIDevice(rhiConfig, *adapterSelection.adapter, window);
    if (deviceResult.IsErr()) {
        PrintResultError("CreateRHIDevice", deviceResult);
        std::printf("[FAIL] CreateRHIDevice failed after GPU/window preflight.\n");
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed("CreateRHIDevice failed");
    }
    auto created = std::move(deviceResult).Unwrap();
    auto device = std::move(created.device);

    if (device->GetBackend() != duct::rhi::Backend::Vulkan) {
        std::printf("[FAIL] Not Vulkan.\n");
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed("RHI device backend is not Vulkan");
    }

    // ── GPU Runtime ─────────────────────────────────────────────────
    auto gpuRuntimeResult = duct::gpu_runtime::GpuRuntime::Create({.device = device.get()});
    if (gpuRuntimeResult.IsErr()) {
        PrintResultError("GpuRuntime", gpuRuntimeResult);
        device->WaitIdle();
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed("GpuRuntime::Create failed");
    }
    auto gpuRuntime = std::move(gpuRuntimeResult).Unwrap();

    // ── Resource System ─────────────────────────────────────────────
    duct::io::VFS vfs;
    duct::resource::AssetRegistry assetRegistry;
    duct::resource::ResourceRegistry registry(vfs);

    // ── Run Test ────────────────────────────────────────────────────
    TestNullMaterialRefReturnsError(*device, gpuRuntime, registry, assetRegistry);
    TestAlbedoTextureInMaterialCache(*device, gpuRuntime, registry, assetRegistry);
    TestMultiMaterialDraw(*device, gpuRuntime, registry, assetRegistry);

    // ── Cleanup ─────────────────────────────────────────────────────
    device->WaitIdle();
    device.reset();

    (void)duct::log::Shutdown();

    std::printf("[OK] All textured material draw tests passed.\n");
    return duct::tests::rendering::GpuTestOutcome::Passed();
}

TEST(TexturedMaterialDrawIntegration, EmitsMaterialDescriptorDraws) {
    const auto outcome = RunTexturedMaterialDrawIntegration();
    if (outcome.Status() == duct::tests::rendering::GpuTestOutcomeStatus::Skipped) {
        GTEST_SKIP() << outcome.Reason();
    }
    EXPECT_EQ(outcome.Status(), duct::tests::rendering::GpuTestOutcomeStatus::Passed)
        << outcome.Reason();
}
