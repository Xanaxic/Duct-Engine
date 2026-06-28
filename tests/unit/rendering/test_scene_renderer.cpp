#include "engine/rendering/scene_renderer/gpu_material_cache.h"
#include "engine/rendering/scene_renderer/gpu_mesh_cache.h"
#include "engine/rendering/scene_renderer/gpu_texture_cache.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/scene_renderer.h"

#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/core/math/mat4.h"
#include "engine/ecs/world.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/gpu_upload/mesh_upload.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/mock_rhi_device.h"
#include "tests/shared/scene/transform_dirty_test_helpers.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using duct::ErrorCode;
using duct::math::float3;
using duct::math::float4x4;
using duct::math::Quat;
using duct::resource::MeshResource;
using duct::resource::ResourceHandle;
using duct::resource::ResourceTraits;
using duct::resource::StaticMeshVertex;
using duct::rhi::BufferDesc;
using duct::rhi::BufferHandle;
using duct::rhi::BufferInfo;
using duct::rhi::BufferUsage;
using duct::rhi::MemoryUsage;
using duct::tests::rendering::CreateMockMaterialBindGroupLayout;
using duct::tests::rendering::MockDevice;
using duct::tests::scene::AddTransformDirty;

struct MaterialUniformsForTest {
    duct::math::float4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
    duct::math::float4 emissiveAndNormalScale{0.0f, 0.0f, 0.0f, 1.0f};
    duct::math::float4 metallicRoughnessPadding{0.0f, 0.5f, 0.0f, 0.0f};
};

static_assert(sizeof(MaterialUniformsForTest) == 48);
static_assert(alignof(MaterialUniformsForTest) == 16);

// ===========================================================================
// Helper: create a triangle mesh with submeshes
// ===========================================================================

// Note: meshes must have explicit submeshes because SceneRenderer iterates
// mesh.GetSubMeshes() (not the synthesized submeshes in GpuMeshBuffers).
[[nodiscard]] auto MakeSingleSubmeshMesh() -> MeshResource {
    return MeshResource(
        std::vector<StaticMeshVertex>{
            {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        },
        std::vector<std::uint32_t>{0, 1, 2}, std::vector<MeshResource::SubMesh>{{0, 3, 0}});
}

[[nodiscard]] auto MakeZeroIndexSubmeshMesh() -> MeshResource {
    return MeshResource(
        std::vector<StaticMeshVertex>{
            {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        },
        std::vector<std::uint32_t>{0, 1, 2}, std::vector<MeshResource::SubMesh>{{0, 0, 0}});
}

[[nodiscard]] auto MakeMultiSubmeshMesh() -> MeshResource {
    // Two triangles forming a quad (two submeshes)
    std::vector<StaticMeshVertex> verts = {
        {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{1.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
    };
    std::vector<std::uint32_t> idx = {0, 1, 2, 2, 1, 3};
    std::vector<MeshResource::SubMesh> sm = {{0, 3, 0}, {3, 3, 1}};
    return MeshResource(std::move(verts), std::move(idx), std::move(sm));
}

[[nodiscard]] auto MakeWhiteTexture() -> duct::resource::TextureResource {
    std::vector<std::byte> pixels(4);
    pixels[0] = static_cast<std::byte>(255);
    pixels[1] = static_cast<std::byte>(255);
    pixels[2] = static_cast<std::byte>(255);
    pixels[3] = static_cast<std::byte>(255);
    return duct::resource::TextureResource(1, 1, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                                           std::move(pixels));
}

void ExpectLastMaterialUniforms(MockDevice& device, const duct::math::float4& baseColorFactor,
                                const duct::math::float3& emissiveFactor, float normalScale,
                                float metallicFactor, float roughnessFactor) {
    const auto bindGroup = device.GetLastAllocatedBindGroup();
    ASSERT_TRUE(bindGroup.IsValid());
    const auto& writes = device.GetBindGroupWrites(bindGroup);
    const duct::rhi::BindGroupWrite* uniformWrite = nullptr;
    for (const auto& write : writes) {
        if (write.binding == 0 && write.type == duct::rhi::BindingType::UniformBuffer) {
            uniformWrite = &write;
            break;
        }
    }
    ASSERT_TRUE(uniformWrite != nullptr);

    const auto& buffer = device.GetMockBuffer(uniformWrite->buffer.buffer);
    ASSERT_EQ(buffer.storage.size(), sizeof(MaterialUniformsForTest));
    MaterialUniformsForTest uniforms;
    std::memcpy(&uniforms, buffer.storage.data(), sizeof(uniforms));

    EXPECT_TRUE(uniforms.baseColorFactor == baseColorFactor);
    EXPECT_EQ(uniforms.emissiveAndNormalScale.x, emissiveFactor.x);
    EXPECT_EQ(uniforms.emissiveAndNormalScale.y, emissiveFactor.y);
    EXPECT_EQ(uniforms.emissiveAndNormalScale.z, emissiveFactor.z);
    EXPECT_EQ(uniforms.emissiveAndNormalScale.w, normalScale);
    EXPECT_EQ(uniforms.metallicRoughnessPadding.x, metallicFactor);
    EXPECT_EQ(uniforms.metallicRoughnessPadding.y, roughnessFactor);
}

void RegisterDefaultMaterial(duct::resource::ResourceRegistry& resources,
                             duct::resource::AssetRegistry& assets,
                             const std::string& path,
                             const duct::core::AssetId& assetId) {
    duct::resource::MaterialTextureSlots slots;
    duct::resource::MaterialResource material(
        duct::math::float4{1.0F, 1.0F, 1.0F, 1.0F}, 0.0F, 0.5F, 1.0F,
        duct::math::float3{0.0F, 0.0F, 0.0F}, slots);
    auto materialRegResult =
        resources.RegisterLoaded<duct::resource::MaterialResource>(path, std::move(material));
    EXPECT_TRUE(materialRegResult.IsOk());
    auto materialAssetResult =
        assets.RegisterAsset(assetId, path,
                             ResourceTraits<duct::resource::MaterialResource>::GetTypeHash());
    EXPECT_TRUE(materialAssetResult.IsOk());
}

[[nodiscard]] auto CreateTempDir() -> std::filesystem::path {
    static std::uint32_t counter = 0;
    auto dir = std::filesystem::temp_directory_path() /
               ("duct_test_scene_renderer_assets_" +
                std::to_string(reinterpret_cast<std::uintptr_t>(&counter)) + "_" +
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

void WriteBinaryFile(const std::filesystem::path& path, std::span<const std::byte> bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    EXPECT_TRUE(file);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    EXPECT_TRUE(file.good());
}

// ===========================================================================
// Visible mesh entity with MeshRenderer + LocalToWorld emits render items
// ===========================================================================

TEST(SceneRenderer, VisibleMeshEmitsRenderItems) {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto mesh = MakeSingleSubmeshMesh();
    const auto path = std::string{"/meshes/test"};
    auto regResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    EXPECT_TRUE(regResult.IsOk());

    auto assetId = duct::core::AssetId{1, 0};
    auto assetRegResult =
        assets.RegisterAsset(assetId, path, ResourceTraits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(assetRegResult.IsOk());
    const auto materialAssetId = duct::core::AssetId{2, 0};
    RegisterDefaultMaterial(resources, assets, "/materials/default", materialAssetId);

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());

    auto tResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(tResult.IsOk());
    tResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));

    auto mrResult = world.AddComponent<duct::scene::MeshRenderer>(entity);
    ASSERT_TRUE(mrResult.IsOk());
    auto& mr = mrResult.Unwrap().get();
    mr.visible = true;
    mr.meshRef.assetId = assetId;
    mr.materialRef.assetId = materialAssetId;

    // Compute world transforms to get LocalToWorld
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    // Set RenderViewData singleton
    (void)world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    // Mock device + bridge + cache
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache meshCache(device, *bridge);
    duct::scene_renderer::GpuTextureCache textureCache(device, *bridge);
    duct::scene_renderer::GpuMaterialCache materialCache(device, *bridge,
                                                         CreateMockMaterialBindGroupLayout(device));

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, meshCache, textureCache,
                                                 materialCache);
    auto result = renderer.OnUpdate();
    EXPECT_TRUE(result.IsOk());

    const auto& renderItems = renderer.GetRenderItemBatch().GetItems();
    EXPECT_EQ(renderer.GetRenderItemBatch().GetFrameSerial(), 1U);
    EXPECT_EQ(renderItems.size(), 1U);
    EXPECT_EQ(renderItems[0].indexCount, 3U);
    EXPECT_EQ(renderItems[0].meshAssetId, assetId);

    const auto& metrics = renderer.GetFrameMetrics();
    EXPECT_EQ(metrics.matchedEntityCount, 1U);
    EXPECT_EQ(metrics.visibleEntityCount, 1U);
    EXPECT_EQ(metrics.culledEntityCount, 0U);
    EXPECT_EQ(metrics.skippedNullMeshCount, 0U);
    EXPECT_EQ(metrics.generatedRenderItemCount, 1U);
    EXPECT_EQ(metrics.hardResourceErrorCount, 0U);
    EXPECT_EQ(metrics.hardGpuErrorCount, 0U);
    EXPECT_EQ(metrics.materialEntryCount, 1U);
    EXPECT_EQ(metrics.materialBindGroupCount, 1U);
}

// ===========================================================================
// Invisible entity (visible=false) is skipped
// ===========================================================================

TEST(SceneRenderer, InvisibleEntitySkipped) {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto mesh = MakeSingleSubmeshMesh();
    const auto path = std::string{"/meshes/test"};
    auto regResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    EXPECT_TRUE(regResult.IsOk());

    auto assetId = duct::core::AssetId{1, 0};
    auto assetRegResult =
        assets.RegisterAsset(assetId, path, ResourceTraits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(assetRegResult.IsOk());
    const auto materialAssetId = duct::core::AssetId{2, 0};
    RegisterDefaultMaterial(resources, assets, "/materials/default_multi", materialAssetId);

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());

    auto tResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(tResult.IsOk());
    tResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));

    auto mrResult = world.AddComponent<duct::scene::MeshRenderer>(entity);
    ASSERT_TRUE(mrResult.IsOk());
    auto& mr = mrResult.Unwrap().get();
    mr.visible = false; // Invisible!
    mr.meshRef.assetId = assetId;

    // Compute world transforms
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache meshCache(device, *bridge);
    duct::scene_renderer::GpuTextureCache textureCache(device, *bridge);
    duct::scene_renderer::GpuMaterialCache materialCache(device, *bridge,
                                                         CreateMockMaterialBindGroupLayout(device));

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, meshCache, textureCache,
                                                 materialCache);
    auto result = renderer.OnUpdate();
    EXPECT_TRUE(result.IsOk());

    const auto& renderItems = renderer.GetRenderItemBatch().GetItems();
    EXPECT_TRUE(renderItems.size() == 0);
}

// ===========================================================================
// Entity missing LocalToWorld is not iterated (ForEachEntityWith won't match)
// ===========================================================================

TEST(SceneRenderer, EntityMissingLocalToWorldNotIterated) {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto mesh = MakeSingleSubmeshMesh();
    const auto path = std::string{"/meshes/test"};
    auto regResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    EXPECT_TRUE(regResult.IsOk());

    auto assetId = duct::core::AssetId{1, 0};
    auto assetRegResult =
        assets.RegisterAsset(assetId, path, ResourceTraits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(assetRegResult.IsOk());

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());

    // Add Transform and MeshRenderer but no LocalToWorld, so renderer queries do not match.
    auto tResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(tResult.IsOk());
    tResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

    auto mrResult = world.AddComponent<duct::scene::MeshRenderer>(entity);
    ASSERT_TRUE(mrResult.IsOk());
    auto& mr = mrResult.Unwrap().get();
    mr.visible = true;
    mr.meshRef.assetId = assetId;

    // Do NOT run ComputeWorldTransforms — entity won't have LocalToWorld

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache meshCache(device, *bridge);
    duct::scene_renderer::GpuTextureCache textureCache(device, *bridge);
    duct::scene_renderer::GpuMaterialCache materialCache(device, *bridge,
                                                         CreateMockMaterialBindGroupLayout(device));

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, meshCache, textureCache,
                                                 materialCache);
    auto result = renderer.OnUpdate();
    EXPECT_TRUE(result.IsOk());

    // No entity matched ForEachEntityWith<MeshRenderer, LocalToWorld>
    const auto& renderItems = renderer.GetRenderItemBatch().GetItems();
    EXPECT_TRUE(renderItems.size() == 0);
}

// ===========================================================================
// Entity with null meshRef is skipped
// ===========================================================================

TEST(SceneRenderer, NullMeshRefSkipped) {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());

    auto tResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(tResult.IsOk());
    tResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));

    auto mrResult = world.AddComponent<duct::scene::MeshRenderer>(entity);
    ASSERT_TRUE(mrResult.IsOk());
    auto& mr = mrResult.Unwrap().get();
    mr.visible = true;
    // Leave meshRef as default null (assetId = {0, 0})

    // Compute world transforms
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache meshCache(device, *bridge);
    duct::scene_renderer::GpuTextureCache textureCache(device, *bridge);
    duct::scene_renderer::GpuMaterialCache materialCache(device, *bridge,
                                                         CreateMockMaterialBindGroupLayout(device));

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, meshCache, textureCache,
                                                 materialCache);
    auto result = renderer.OnUpdate();
    EXPECT_TRUE(result.IsOk());

    // Null meshRef is a valid state; entity skipped, zero draw commands
    const auto& renderItems = renderer.GetRenderItemBatch().GetItems();
    EXPECT_EQ(renderItems.size(), 0U);

    const auto& metrics = renderer.GetFrameMetrics();
    EXPECT_EQ(metrics.matchedEntityCount, 1U);
    EXPECT_EQ(metrics.visibleEntityCount, 1U);
    EXPECT_EQ(metrics.skippedNullMeshCount, 1U);
    EXPECT_EQ(metrics.skippedInvalidResourceCount, 0U);
    EXPECT_EQ(metrics.generatedRenderItemCount, 0U);
    ASSERT_EQ(renderer.GetVisibilitySet().GetEntries().size(), 1U);
    EXPECT_EQ(renderer.GetVisibilitySet().GetEntries()[0].classification,
              duct::scene_renderer::VisibilityClassification::SkippedNullResource);
}

TEST(SceneRenderer, ZeroIndexSubmeshUploadFailsHard) {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto mesh = MakeZeroIndexSubmeshMesh();
    const auto path = std::string{"/meshes/zero_submesh"};
    auto regResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    EXPECT_TRUE(regResult.IsOk());

    auto assetId = duct::core::AssetId{7, 0};
    auto assetRegResult =
        assets.RegisterAsset(assetId, path, ResourceTraits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(assetRegResult.IsOk());

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());

    auto tResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(tResult.IsOk());
    tResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));

    auto mrResult = world.AddComponent<duct::scene::MeshRenderer>(entity);
    ASSERT_TRUE(mrResult.IsOk());
    auto& mr = mrResult.Unwrap().get();
    mr.visible = true;
    mr.meshRef.assetId = assetId;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache meshCache(device, *bridge);
    duct::scene_renderer::GpuTextureCache textureCache(device, *bridge);
    duct::scene_renderer::GpuMaterialCache materialCache(device, *bridge,
                                                         CreateMockMaterialBindGroupLayout(device));

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, meshCache, textureCache,
                                                 materialCache);
    auto result = renderer.OnUpdate();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
    EXPECT_EQ(std::string(result.GetMessage()), "MeshUpload: SubMesh 0 has zero index count");

    EXPECT_TRUE(renderer.GetRenderItemBatch().GetItems().empty());

    const auto& metrics = renderer.GetFrameMetrics();
    EXPECT_EQ(metrics.visibleEntityCount, 1U);
    EXPECT_EQ(metrics.hardGpuErrorCount, 1U);
    EXPECT_EQ(metrics.skippedInvalidResourceCount, 0U);
    EXPECT_EQ(metrics.generatedRenderItemCount, 0U);
    EXPECT_TRUE(renderer.GetVisibilitySet().GetEntries().empty());
}

// ===========================================================================
// Missing RenderViewData singleton produces zero render items, no crash
// ===========================================================================

TEST(SceneRenderer, MissingRenderViewDataNoRenderItems) {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto mesh = MakeSingleSubmeshMesh();
    const auto path = std::string{"/meshes/test"};
    auto regResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    EXPECT_TRUE(regResult.IsOk());

    auto assetId = duct::core::AssetId{1, 0};
    auto assetRegResult =
        assets.RegisterAsset(assetId, path, ResourceTraits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(assetRegResult.IsOk());

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());

    auto tResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(tResult.IsOk());
    tResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));

    auto mrResult = world.AddComponent<duct::scene::MeshRenderer>(entity);
    ASSERT_TRUE(mrResult.IsOk());
    auto& mr = mrResult.Unwrap().get();
    mr.visible = true;
    mr.meshRef.assetId = assetId;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    // Deliberately do NOT set RenderViewData singleton

    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache meshCache(device, *bridge);
    duct::scene_renderer::GpuTextureCache textureCache(device, *bridge);
    duct::scene_renderer::GpuMaterialCache materialCache(device, *bridge,
                                                         CreateMockMaterialBindGroupLayout(device));

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, meshCache, textureCache,
                                                 materialCache);
    auto result = renderer.OnUpdate();
    // Should return Ok() even without RenderViewData
    EXPECT_TRUE(result.IsOk());

    const auto& renderItems = renderer.GetRenderItemBatch().GetItems();
    EXPECT_TRUE(renderItems.size() == 0);
}

// ===========================================================================
// Multiple submeshes produce multiple draw commands
// ===========================================================================

TEST(SceneRenderer, MultipleSubmeshesProduceMultipleRenderItems) {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto mesh = MakeMultiSubmeshMesh();
    const auto path = std::string{"/meshes/test"};
    auto regResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    EXPECT_TRUE(regResult.IsOk());

    auto assetId = duct::core::AssetId{1, 0};
    auto assetRegResult =
        assets.RegisterAsset(assetId, path, ResourceTraits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(assetRegResult.IsOk());
    const auto materialAssetId = duct::core::AssetId{2, 0};
    RegisterDefaultMaterial(resources, assets, "/materials/multi_submesh", materialAssetId);

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());

    auto tResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(tResult.IsOk());
    tResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));

    auto mrResult = world.AddComponent<duct::scene::MeshRenderer>(entity);
    ASSERT_TRUE(mrResult.IsOk());
    auto& mr = mrResult.Unwrap().get();
    mr.visible = true;
    mr.meshRef.assetId = assetId;
    mr.materialRef.assetId = materialAssetId;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache meshCache(device, *bridge);
    duct::scene_renderer::GpuTextureCache textureCache(device, *bridge);
    duct::scene_renderer::GpuMaterialCache materialCache(device, *bridge,
                                                         CreateMockMaterialBindGroupLayout(device));

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, meshCache, textureCache,
                                                 materialCache);
    auto result = renderer.OnUpdate();
    EXPECT_TRUE(result.IsOk());

    const auto& renderItems = renderer.GetRenderItemBatch().GetItems();
    // Two submeshes should produce two render items
    EXPECT_TRUE(renderItems.size() == 2);
    EXPECT_TRUE(renderItems[0].indexCount == 3);
    EXPECT_TRUE(renderItems[0].materialSlot == 0);
    EXPECT_TRUE(renderItems[1].indexCount == 3);
    EXPECT_TRUE(renderItems[1].materialSlot == 1);
}

// ===========================================================================
// Registered material and albedo texture populate draw material fields
// ===========================================================================

TEST(SceneRenderer, RegisteredMaterialAndAlbedoProduceDrawMaterialData) {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    const auto meshPath = std::string{"/meshes/material_test"};
    auto meshRegResult = resources.RegisterLoaded<MeshResource>(meshPath, MakeSingleSubmeshMesh());
    EXPECT_TRUE(meshRegResult.IsOk());
    const auto meshAssetId = duct::core::AssetId{1, 0};
    auto meshAssetResult =
        assets.RegisterAsset(meshAssetId, meshPath, ResourceTraits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(meshAssetResult.IsOk());

    const auto texturePath = std::string{"/textures/white"};
    auto textureRegResult =
        resources.RegisterLoaded<duct::resource::TextureResource>(texturePath, MakeWhiteTexture());
    EXPECT_TRUE(textureRegResult.IsOk());
    const auto textureAssetId = duct::core::AssetId{2, 0};
    auto textureAssetResult =
        assets.RegisterAsset(textureAssetId, texturePath,
                             ResourceTraits<duct::resource::TextureResource>::GetTypeHash());
    EXPECT_TRUE(textureAssetResult.IsOk());

    duct::resource::MaterialTextureSlots slots;
    slots.albedoMap.assetId = textureAssetId;
    duct::resource::MaterialResource material(duct::math::float4{0.25f, 0.5f, 0.75f, 1.0f}, 0.2f,
                                              0.8f, 1.25f, duct::math::float3{0.1f, 0.2f, 0.3f},
                                              slots);

    const auto materialPath = std::string{"/materials/blue"};
    auto materialRegResult = resources.RegisterLoaded<duct::resource::MaterialResource>(
        materialPath, std::move(material));
    EXPECT_TRUE(materialRegResult.IsOk());
    const auto materialAssetId = duct::core::AssetId{3, 0};
    auto materialAssetResult =
        assets.RegisterAsset(materialAssetId, materialPath,
                             ResourceTraits<duct::resource::MaterialResource>::GetTypeHash());
    EXPECT_TRUE(materialAssetResult.IsOk());

    auto entity = world.CreateEntity();
    world.AddComponent<duct::scene::Transform>(entity).Unwrap().get().position =
        float3{0.0f, 0.0f, 0.0f};
    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto& meshRenderer = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
    meshRenderer.visible = true;
    meshRenderer.meshRef.assetId = meshAssetId;
    meshRenderer.materialRef.assetId = materialAssetId;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache meshCache(device, *bridge);
    duct::scene_renderer::GpuTextureCache textureCache(device, *bridge);
    duct::scene_renderer::GpuMaterialCache materialCache(device, *bridge,
                                                         CreateMockMaterialBindGroupLayout(device));

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, meshCache, textureCache,
                                                 materialCache);
    auto result = renderer.OnUpdate();
    EXPECT_TRUE(result.IsOk());

    const auto& renderItems = renderer.GetRenderItemBatch().GetItems();
    EXPECT_TRUE(renderItems.size() == 1);
    EXPECT_EQ(renderItems[0].materialAssetId, materialAssetId);

    ExpectLastMaterialUniforms(device, duct::math::float4{0.25f, 0.5f, 0.75f, 1.0f},
                               duct::math::float3{0.1f, 0.2f, 0.3f}, 1.25f, 0.2f, 0.8f);

    const auto& metrics = renderer.GetFrameMetrics();
    EXPECT_EQ(metrics.generatedRenderItemCount, 1U);
    EXPECT_EQ(metrics.materialEntryCount, 1U);
    EXPECT_EQ(metrics.materialBindGroupCount, 1U);
}

// ===========================================================================
// Registered but not loaded material refs fail visibly.
// ===========================================================================

TEST(SceneRenderer, MissingMaterialRefReturnsError) {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    const auto meshPath = std::string{"/meshes/missing_material_test"};
    auto meshRegResult = resources.RegisterLoaded<MeshResource>(meshPath, MakeSingleSubmeshMesh());
    EXPECT_TRUE(meshRegResult.IsOk());
    const auto meshAssetId = duct::core::AssetId{1, 0};
    auto meshAssetResult =
        assets.RegisterAsset(meshAssetId, meshPath, ResourceTraits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(meshAssetResult.IsOk());

    const auto materialAssetId = duct::core::AssetId{5, 0};
    auto materialAssetResult =
        assets.RegisterAsset(materialAssetId, "/materials/not_loaded",
                             ResourceTraits<duct::resource::MaterialResource>::GetTypeHash());
    EXPECT_TRUE(materialAssetResult.IsOk());

    auto entity = world.CreateEntity();
    world.AddComponent<duct::scene::Transform>(entity).Unwrap().get().position =
        float3{0.0f, 0.0f, 0.0f};
    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto& meshRenderer = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
    meshRenderer.visible = true;
    meshRenderer.meshRef.assetId = meshAssetId;
    meshRenderer.materialRef.assetId = materialAssetId;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache meshCache(device, *bridge);
    duct::scene_renderer::GpuTextureCache textureCache(device, *bridge);
    duct::scene_renderer::GpuMaterialCache materialCache(device, *bridge,
                                                         CreateMockMaterialBindGroupLayout(device));

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, meshCache, textureCache,
                                                 materialCache);
    auto result = renderer.OnUpdate();
    ASSERT_TRUE(result.IsErr());

    const auto& metrics = renderer.GetFrameMetrics();
    EXPECT_EQ(metrics.visibleEntityCount, 1U);
    EXPECT_EQ(metrics.generatedRenderItemCount, 0U);
    EXPECT_EQ(metrics.hardResourceErrorCount, 1U);
}

// ===========================================================================
// Corrupted non-null material refs surface errors instead of fallback
// ===========================================================================

TEST(SceneRenderer, MaterialTypeMismatchReturnsError) {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    const auto meshPath = std::string{"/meshes/type_mismatch_test"};
    auto meshRegResult = resources.RegisterLoaded<MeshResource>(meshPath, MakeSingleSubmeshMesh());
    EXPECT_TRUE(meshRegResult.IsOk());
    const auto meshAssetId = duct::core::AssetId{1, 0};
    auto meshAssetResult =
        assets.RegisterAsset(meshAssetId, meshPath, ResourceTraits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(meshAssetResult.IsOk());

    const auto materialAssetId = duct::core::AssetId{4, 0};
    auto badMaterialAssetResult =
        assets.RegisterAsset(materialAssetId, "/materials/wrong_type",
                             ResourceTraits<duct::resource::TextureResource>::GetTypeHash());
    EXPECT_TRUE(badMaterialAssetResult.IsOk());

    auto entity = world.CreateEntity();
    world.AddComponent<duct::scene::Transform>(entity).Unwrap().get().position =
        float3{0.0f, 0.0f, 0.0f};
    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto& meshRenderer = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
    meshRenderer.visible = true;
    meshRenderer.meshRef.assetId = meshAssetId;
    meshRenderer.materialRef.assetId = materialAssetId;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache meshCache(device, *bridge);
    duct::scene_renderer::GpuTextureCache textureCache(device, *bridge);
    duct::scene_renderer::GpuMaterialCache materialCache(device, *bridge,
                                                         CreateMockMaterialBindGroupLayout(device));

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, meshCache, textureCache,
                                                 materialCache);
    auto result = renderer.OnUpdate();
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == ErrorCode::ResourceTypeMismatch);

    const auto& metrics = renderer.GetFrameMetrics();
    EXPECT_EQ(metrics.hardResourceErrorCount, 1U);
    EXPECT_EQ(metrics.hardGpuErrorCount, 0U);
    EXPECT_EQ(metrics.generatedRenderItemCount, 0U);
}

// ===========================================================================
// GPU/cache failures are counted separately from resource resolution failures
// ===========================================================================

TEST(SceneRenderer, FallbackTextureUploadFailureCountsHardGpuError) {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    const auto meshPath = std::string{"/meshes/fallback_texture_upload"};
    auto meshRegResult = resources.RegisterLoaded<MeshResource>(meshPath, MakeSingleSubmeshMesh());
    EXPECT_TRUE(meshRegResult.IsOk());
    const auto meshAssetId = duct::core::AssetId{20, 0};
    auto meshAssetResult =
        assets.RegisterAsset(meshAssetId, meshPath, ResourceTraits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(meshAssetResult.IsOk());
    const auto materialAssetId = duct::core::AssetId{21, 0};
    RegisterDefaultMaterial(resources, assets, "/materials/fallback_texture_upload",
                            materialAssetId);

    auto entity = world.CreateEntity();
    world.AddComponent<duct::scene::Transform>(entity).Unwrap().get().position =
        float3{0.0f, 0.0f, 0.0f};
    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto& meshRenderer = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
    meshRenderer.visible = true;
    meshRenderer.meshRef.assetId = meshAssetId;
    meshRenderer.materialRef.assetId = materialAssetId;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    MockDevice device;
    device.SetFailNextCreateTexture(true);
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache meshCache(device, *bridge);
    duct::scene_renderer::GpuTextureCache textureCache(device, *bridge);
    duct::scene_renderer::GpuMaterialCache materialCache(device, *bridge,
                                                         CreateMockMaterialBindGroupLayout(device));

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, meshCache, textureCache,
                                                 materialCache);
    auto result = renderer.OnUpdate();
    ASSERT_TRUE(result.IsErr());

    const auto& metrics = renderer.GetFrameMetrics();
    EXPECT_EQ(metrics.hardGpuErrorCount, 1U);
    EXPECT_EQ(metrics.hardResourceErrorCount, 0U);
    EXPECT_EQ(metrics.generatedRenderItemCount, 0U);
}

// ===========================================================================
// Serialized texture/material sidecars load through VFS and reach SceneRenderer
// ===========================================================================

TEST(SceneRenderer, SerializedAssetPipelineResourcesProduceDrawMaterialData) {
    const auto tempDir = CreateTempDir();

    const auto meshAssetId = duct::core::AssetId{100, 10};
    const auto textureAssetId = duct::core::AssetId{100, 20};
    const auto materialAssetId = duct::core::AssetId{100, 30};

    {
        auto meshBytesResult = duct::resource::WriteMeshToBytes(MakeSingleSubmeshMesh());
        ASSERT_TRUE(meshBytesResult.IsOk());
        auto meshBytes = std::move(meshBytesResult).Unwrap();
        WriteBinaryFile(tempDir / "model.ductmesh", meshBytes);
    }

    {
        std::vector<std::byte> pixels(16);
        for (std::size_t i = 0; i < 4; ++i) {
            pixels[i * 4 + 0] = std::byte{0x80};
            pixels[i * 4 + 1] = std::byte{0x40};
            pixels[i * 4 + 2] = std::byte{0x20};
            pixels[i * 4 + 3] = std::byte{0xFF};
        }
        duct::resource::TextureResource texture(2, 2, duct::resource::TextureFormat::R8G8B8A8_SRGB,
                                                std::move(pixels));
        auto textureBytesResult = duct::resource::WriteTextureToBytes(texture);
        ASSERT_TRUE(textureBytesResult.IsOk());
        auto textureBytes = std::move(textureBytesResult).Unwrap();
        WriteBinaryFile(tempDir / "model_0.ducttexture", textureBytes);
    }

    {
        duct::resource::MaterialTextureSlots slots;
        slots.albedoMap.assetId = textureAssetId;
        duct::resource::MaterialResource material(duct::math::float4{0.8f, 0.2f, 0.1f, 1.0f}, 0.4f,
                                                  0.6f, 1.5f, duct::math::float3{0.2f, 0.1f, 0.0f},
                                                  slots);
        auto materialBytesResult = duct::resource::WriteMaterialToBytes(material);
        ASSERT_TRUE(materialBytesResult.IsOk());
        auto materialBytes = std::move(materialBytesResult).Unwrap();
        WriteBinaryFile(tempDir / "model_0.ductmaterial", materialBytes);
    }

    duct::io::VFS vfs;
    duct::io::MountDesc mount;
    mount.virtualRoot = "/imported/";
    mount.physicalRoot = tempDir;
    auto mountResult = vfs.Mount(mount);
    EXPECT_TRUE(mountResult.IsOk());

    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;
    auto meshAssetResult = assets.RegisterAsset(meshAssetId, "/imported/model.ductmesh",
                                                ResourceTraits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(meshAssetResult.IsOk());
    auto textureAssetResult =
        assets.RegisterAsset(textureAssetId, "/imported/model_0.ducttexture",
                             ResourceTraits<duct::resource::TextureResource>::GetTypeHash());
    EXPECT_TRUE(textureAssetResult.IsOk());
    auto materialAssetResult =
        assets.RegisterAsset(materialAssetId, "/imported/model_0.ductmaterial",
                             ResourceTraits<duct::resource::MaterialResource>::GetTypeHash());
    EXPECT_TRUE(materialAssetResult.IsOk());

    auto meshLoadResult = resources.Load<MeshResource>("/imported/model.ductmesh");
    EXPECT_TRUE(meshLoadResult.IsOk());
    auto textureLoadResult =
        resources.Load<duct::resource::TextureResource>("/imported/model_0.ducttexture");
    EXPECT_TRUE(textureLoadResult.IsOk());
    auto materialLoadResult =
        resources.Load<duct::resource::MaterialResource>("/imported/model_0.ductmaterial");
    EXPECT_TRUE(materialLoadResult.IsOk());

    duct::ecs::World world;
    auto entity = world.CreateEntity();
    world.AddComponent<duct::scene::Transform>(entity).Unwrap().get().position =
        float3{0.0f, 0.0f, 0.0f};
    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto& meshRenderer = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
    meshRenderer.visible = true;
    meshRenderer.meshRef.assetId = meshAssetId;
    meshRenderer.materialRef.assetId = materialAssetId;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache meshCache(device, *bridge);
    duct::scene_renderer::GpuTextureCache textureCache(device, *bridge);
    duct::scene_renderer::GpuMaterialCache materialCache(device, *bridge,
                                                         CreateMockMaterialBindGroupLayout(device));

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, meshCache, textureCache,
                                                 materialCache);
    auto result = renderer.OnUpdate();
    EXPECT_TRUE(result.IsOk());

    const auto& renderItems = renderer.GetRenderItemBatch().GetItems();
    EXPECT_TRUE(renderItems.size() == 1);
    EXPECT_EQ(renderItems[0].materialAssetId, materialAssetId);

    ExpectLastMaterialUniforms(device, duct::math::float4{0.8f, 0.2f, 0.1f, 1.0f},
                               duct::math::float3{0.2f, 0.1f, 0.0f}, 1.5f, 0.4f, 0.6f);

    RemoveTempDir(tempDir);
}

// ===========================================================================
// SceneRenderer is constructible and RenderItemBatch returns empty on fresh
// ===========================================================================

TEST(SceneRenderer, SceneRendererFreshRenderItems) {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache meshCache(device, *bridge);
    duct::scene_renderer::GpuTextureCache textureCache(device, *bridge);
    duct::scene_renderer::GpuMaterialCache materialCache(device, *bridge,
                                                         CreateMockMaterialBindGroupLayout(device));

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, meshCache, textureCache,
                                                 materialCache);
    const auto& renderItems = renderer.GetRenderItemBatch().GetItems();
    EXPECT_TRUE(renderItems.size() == 0);
}

} // namespace
