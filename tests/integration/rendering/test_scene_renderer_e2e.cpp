// Integration test: Scene Renderer E2E — load .ductmesh from VFS through ResourceRegistry,
// upload to GPU, feed into SceneRenderer, verify render items.
//
// Requires a Vulkan-capable GPU and a display. Skips gracefully if none is available.
//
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
#include "engine/rendering/gpu_upload/mesh_upload.h"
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
#include "engine/scene/components/camera_view.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/gpu_test_helpers.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <array>

#include <cstdint>

#include <cstdio>

#include <cstdlib>

#include <filesystem>

#include <fstream>

#include <optional>

#include <string>

#include <string_view>

#include <utility>

#include <vector>

#include <SDL3/SDL.h>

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

// ── Error printing helpers ─────────────────────────────────────────

void PrintError(std::string_view step, ErrorCode code, std::string_view message) {
    std::printf("[FAIL] %.*s: ErrorCode=%u message=%.*s\n", static_cast<int>(step.size()),
                step.data(), static_cast<unsigned>(code), static_cast<int>(message.size()),
                message.data());
}

template <typename T> void PrintResultError(std::string_view step, const duct::Result<T>& result) {
    PrintError(step, result.GetError().Code(), result.GetError().Message());
}

[[maybe_unused]] void PrintResultError(std::string_view step, const duct::Result<void>& result) {
    PrintError(step, result.GetError().Code(), result.GetError().Message());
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
    std::optional<duct::tests::TempDir> tempDir;
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry registry;
    duct::resource::ResourceHandle<duct::resource::MeshResource> handle;

    LoadedMesh(const MeshResource& mesh, const std::string& filename) : registry(vfs) {
        auto tempDirResult = duct::tests::TempDir::Create("scene_renderer_e2e");
        if (tempDirResult.IsErr()) {
            ADD_FAILURE() << tempDirResult.GetError().Message();
            return;
        }
        tempDir.emplace(std::move(tempDirResult).Unwrap());

        auto writeResult = duct::resource::WriteMeshToBytes(mesh);
        if (writeResult.IsErr()) {
            ADD_FAILURE() << writeResult.GetError().Message();
            return;
        }
        auto bytes = std::move(writeResult).Unwrap();
        WriteBinaryFile(tempDir->Path() / filename, bytes);

        duct::io::MountDesc mount;
        mount.virtualRoot = "/test/";
        mount.physicalRoot = tempDir->Path();
        auto mountResult = vfs.Mount(mount);
        if (mountResult.IsErr()) {
            ADD_FAILURE() << mountResult.GetError().Message();
            return;
        }

        auto loadResult = registry.Load<duct::resource::MeshResource>("/test/" + filename);
        if (loadResult.IsErr()) {
            ADD_FAILURE() << loadResult.GetError().Message();
            return;
        }
        handle = std::move(loadResult).Unwrap();
    }

    LoadedMesh(const LoadedMesh&) = delete;
    auto operator=(const LoadedMesh&) -> LoadedMesh& = delete;
};

void RegisterDefaultMaterial(duct::resource::ResourceRegistry& registry,
                             duct::resource::AssetRegistry& assetRegistry,
                             const duct::core::AssetId& materialAssetId,
                             const std::string& materialPath) {
    duct::resource::MaterialTextureSlots slots;
    duct::resource::MaterialResource material(float4{1.0F, 1.0F, 1.0F, 1.0F}, 0.0F, 0.5F, 1.0F,
                                              float3{0.0F, 0.0F, 0.0F}, slots);
    auto materialResult = registry.RegisterLoaded<duct::resource::MaterialResource>(
        materialPath, std::move(material));
    ASSERT_TRUE(materialResult.IsOk());
    auto assetResult = assetRegistry.RegisterAsset(
        materialAssetId, materialPath,
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeHash());
    ASSERT_TRUE(assetResult.IsOk());
}

// ── Test C1: UploadFromLoadedMesh ──────────────────────────────────

void TestUploadFromLoadedMesh(duct::gpu_runtime::GpuRuntime& gpuRuntime) {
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
    auto uploadResult = duct::gpu_upload::UploadMeshBuffers(gpuRuntime, loadedMesh);
    ASSERT_TRUE(uploadResult.IsOk());
    auto buffers = std::move(uploadResult).Unwrap();

    // Verify handles valid.
    EXPECT_TRUE(buffers.vertexBuffer.IsValid());
    EXPECT_TRUE(buffers.indexBuffer.IsValid());

    // Verify counts match.
    EXPECT_TRUE(buffers.vertexCount == expectedVerts);
    EXPECT_TRUE(buffers.indexCount == expectedIndices);

    duct::gpu_upload::DestroyMeshBuffers(gpuRuntime, buffers);

    std::printf("[PASS] C1: UploadFromLoadedMesh\n");
}

// ── Test C2: SceneRendererFromLoadedMesh ───────────────────────────

void TestSceneRendererFromLoadedMesh(duct::rhi::RHIDevice& device,
                                     duct::gpu_runtime::GpuRuntime& gpuRuntime) {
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
    const duct::core::AssetId materialAssetId{101, 0};
    RegisterDefaultMaterial(loaded.registry, assetRegistry, materialAssetId,
                            "/test/c2_default.ductmaterial");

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
        meshRenderer.materialRef.assetId = materialAssetId;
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

    auto layoutResult = CreateMaterialBindGroupLayout(device);
    ASSERT_TRUE(layoutResult.IsOk());
    auto materialLayout = std::move(layoutResult).Unwrap();
    auto environmentLayoutResult =
        duct::render_residency::RenderResidencyManager::CreateEnvironmentBindGroupLayout(device);
    ASSERT_TRUE(environmentLayoutResult.IsOk()) << environmentLayoutResult.GetError().Message();
    auto environmentLayout = environmentLayoutResult.Unwrap();

    duct::render_residency::RenderResidencyManager residency(device, gpuRuntime, materialLayout,
                                                             environmentLayout);
    duct::scene_renderer::SceneRenderer sceneRenderer(world, loaded.registry, assetRegistry,
                                                      residency);

    auto updateResult = sceneRenderer.OnUpdate();
    EXPECT_TRUE(updateResult.IsOk());

    // Verify scene extraction output.
    const auto& renderItems = sceneRenderer.GetRenderItemBatch().GetItems();
    EXPECT_TRUE(!renderItems.empty());

    for (const auto& item : renderItems) {
        EXPECT_TRUE(!item.resolvedMesh.IsNull());
        EXPECT_TRUE(!item.resolvedMaterial.IsNull());
        EXPECT_TRUE(item.indexCount > 0);
        EXPECT_TRUE(item.indexCount % 3 == 0);
    }

    residency.Shutdown();
    device.DestroyBindGroupLayout(materialLayout);
    device.DestroyBindGroupLayout(environmentLayout);

    std::printf("[PASS] C2: SceneRendererFromLoadedMesh (%zu render item(s))\n",
                renderItems.size());
}

// ── Test C3: RenderItemMaterialSlot ────────────────────────────────

void TestRenderItemMaterialSlot(duct::rhi::RHIDevice& device,
                                duct::gpu_runtime::GpuRuntime& gpuRuntime) {
    std::printf("[TEST] C3: RenderItemMaterialSlot\n");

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
    const duct::core::AssetId materialAssetId{102, 0};
    RegisterDefaultMaterial(loaded.registry, assetRegistry, materialAssetId,
                            "/test/c3_default.ductmaterial");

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
        meshRenderer.materialRef.assetId = materialAssetId;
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

    auto layoutResult = CreateMaterialBindGroupLayout(device);
    ASSERT_TRUE(layoutResult.IsOk());
    auto materialLayout = std::move(layoutResult).Unwrap();
    auto environmentLayoutResult =
        duct::render_residency::RenderResidencyManager::CreateEnvironmentBindGroupLayout(device);
    ASSERT_TRUE(environmentLayoutResult.IsOk()) << environmentLayoutResult.GetError().Message();
    auto environmentLayout = environmentLayoutResult.Unwrap();

    duct::render_residency::RenderResidencyManager residency(device, gpuRuntime, materialLayout,
                                                             environmentLayout);
    duct::scene_renderer::SceneRenderer sceneRenderer(world, loaded.registry, assetRegistry,
                                                      residency);

    auto updateResult = sceneRenderer.OnUpdate();
    EXPECT_TRUE(updateResult.IsOk());

    // Verify render items.
    const auto& renderItems = sceneRenderer.GetRenderItemBatch().GetItems();
    EXPECT_TRUE(renderItems.size() == 2);

    // First render item should have materialSlot 0.
    EXPECT_TRUE(renderItems[0].materialSlot == 0);

    // Second render item should have materialSlot 1.
    EXPECT_TRUE(renderItems[1].materialSlot == 1);

    // Both render items should resolve scene resources and indexed geometry.
    for (const auto& item : renderItems) {
        EXPECT_TRUE(!item.resolvedMesh.IsNull());
        EXPECT_TRUE(!item.resolvedMaterial.IsNull());
        EXPECT_TRUE(item.indexCount > 0);
        EXPECT_TRUE(item.indexCount % 3 == 0);
    }

    residency.Shutdown();
    device.DestroyBindGroupLayout(materialLayout);
    device.DestroyBindGroupLayout(environmentLayout);

    std::printf("[PASS] C3: RenderItemMaterialSlot (%zu render item(s))\n", renderItems.size());
}

} // namespace

auto RunSceneRendererE2EIntegration() -> duct::tests::rendering::GpuTestOutcome {
    duct::tests::rendering::InstallGpuTestCrashHandler();

    std::printf("[INFO] test_scene_renderer_e2e starting.\n");

    // ── Initialize logging ──────────────────────────────────────────
    auto logInitResult = duct::log::Init();
    if (logInitResult.IsErr()) {
        PrintResultError("log::Init", logInitResult);
        return duct::tests::rendering::GpuTestOutcome::Failed("log::Init failed");
    }
    duct::log::SetLevel(duct::log::Level::Info);

    duct::tests::rendering::GpuWindowTestContextDesc gpuDesc;
    gpuDesc.appName = "Duct Test - Scene Renderer E2E";
    gpuDesc.probeAppName = "Duct Test - Scene Renderer E2E GPU Probe";
    gpuDesc.windowTitle = "Scene Renderer E2E Test";
    auto gpuSetup = duct::tests::rendering::CreateGpuWindowTestContext(gpuDesc);
    if (gpuSetup.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        PrintError(gpuSetup.step, gpuSetup.error, gpuSetup.message);
        std::printf("[SKIP] GPU window setup skipped.\n");
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Skipped(std::string(gpuSetup.step) + ": " +
                                                               gpuSetup.message);
    }
    if (gpuSetup.status == duct::tests::rendering::GpuWindowSetupStatus::Fail) {
        PrintError(gpuSetup.step, gpuSetup.error, gpuSetup.message);
        std::printf("[FAIL] GPU window setup failed.\n");
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(std::string(gpuSetup.step) + ": " +
                                                              gpuSetup.message);
    }

    auto& device = *gpuSetup.context.device;
    auto& gpuRuntime = *gpuSetup.context.gpuRuntime;
    std::printf("[INFO] GPU window, Vulkan RHI, and GpuRuntime created.\n");

    // ── Run tests ───────────────────────────────────────────────────
    TestUploadFromLoadedMesh(gpuRuntime);
    TestSceneRendererFromLoadedMesh(device, gpuRuntime);
    TestRenderItemMaterialSlot(device, gpuRuntime);

    if (::testing::Test::HasFailure()) {
        std::printf("[FAIL] Scene renderer E2E helper reported a test failure.\n");
        device.WaitIdle();
        gpuSetup.context.gpuRuntime.reset();
        gpuSetup.context.device.reset();
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(
            "Scene renderer E2E helper reported a test failure");
    }

    // ── Cleanup ─────────────────────────────────────────────────────
    device.WaitIdle();
    gpuSetup.context.gpuRuntime.reset();
    gpuSetup.context.device.reset();
    // Window and Platform destructors handle cleanup.

    (void)duct::log::Shutdown();

    std::printf("[OK] All Scene Renderer E2E tests passed.\n");
    return duct::tests::rendering::GpuTestOutcome::Passed();
}

TEST(SceneRendererE2EIntegration, BuildsSceneRendererResources) {
    const auto outcome = RunSceneRendererE2EIntegration();
    if (outcome.Status() == duct::tests::rendering::GpuTestOutcomeStatus::Skipped) {
        GTEST_SKIP() << outcome.Reason();
    }
    EXPECT_EQ(outcome.Status(), duct::tests::rendering::GpuTestOutcomeStatus::Passed)
        << outcome.Reason();
}
