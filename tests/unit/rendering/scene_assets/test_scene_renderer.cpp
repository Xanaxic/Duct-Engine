#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/scene_renderer.h"

#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/core/math/mat4.h"
#include "engine/ecs/world.h"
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
#include "tests/shared/rendering/scene_extract_test_support.h"
#include "tests/shared/scene/transform_dirty_test_helpers.h"

#include <cstdint>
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
using duct::resource::MeshResource;
using duct::resource::StaticMeshVertex;
using duct::resource::Traits;
using duct::tests::rendering::EmptyCulling;
using duct::tests::rendering::ViewFromWorld;
using duct::tests::scene::AddTransformDirty;

// Note: meshes must have explicit submeshes because SceneRenderer iterates
// mesh.GetSubMeshes().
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

void RegisterDefaultMaterial(
    duct::resource::Registry& resources, duct::resource::AssetRegistry& assets,
    const std::string& path, const duct::core::AssetId& assetId,
    duct::resource::MaterialAlphaMode alphaMode = duct::resource::MaterialAlphaMode::Opaque) {
    duct::resource::MaterialTextureSlots slots;
    duct::resource::MaterialResource material(duct::math::float4{1.0F, 1.0F, 1.0F, 1.0F}, 0.0F,
                                              0.5F, 1.0F, duct::math::float3{0.0F, 0.0F, 0.0F},
                                              slots, alphaMode);
    auto materialRegResult =
        resources.RegisterLoaded<duct::resource::MaterialResource>(path, std::move(material));
    EXPECT_TRUE(materialRegResult.IsOk());
    auto materialAssetResult = assets.RegisterAsset(
        assetId, path, Traits<duct::resource::MaterialResource>::GetTypeHash());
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
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto mesh = MakeSingleSubmeshMesh();
    const auto path = std::string{"/meshes/test"};
    auto regResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    EXPECT_TRUE(regResult.IsOk());

    auto assetId = duct::core::AssetId{1, 0};
    auto assetRegResult = assets.RegisterAsset(assetId, path, Traits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(assetRegResult.IsOk());
    const auto materialAssetId = duct::core::AssetId{2, 0};
    RegisterDefaultMaterial(resources, assets, "/materials/default", materialAssetId);

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());

    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(transformResult.IsOk());
    transformResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));

    auto mrResult = world.AddComponent<duct::scene::MeshRenderer>(entity);
    ASSERT_TRUE(mrResult.IsOk());
    auto& mr = mrResult.Unwrap().get();
    mr.visible = true;
    mr.meshRef.assetId = assetId;
    mr.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    mr.materials.back().assetId = materialAssetId;

    // Compute world transforms to get LocalToWorld
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    // Set RenderViewData singleton
    (void)world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    // Mock device + runtime + cache
    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
    auto result = renderer.OnUpdate(ViewFromWorld(world), EmptyCulling());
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
}

TEST(SceneRenderer, MaterialAlphaModeMapsToRenderQueue) {
    struct Case {
        duct::resource::MaterialAlphaMode alphaMode;
        duct::scene_renderer::RenderQueue expectedQueue;
        const char* materialPath;
        duct::core::AssetId materialAssetId;
    };

    const Case cases[] = {
        {duct::resource::MaterialAlphaMode::Opaque, duct::scene_renderer::RenderQueue::Opaque,
         "/materials/alpha_opaque", duct::core::AssetId{11, 0}},
        {duct::resource::MaterialAlphaMode::Mask, duct::scene_renderer::RenderQueue::AlphaTest,
         "/materials/alpha_mask", duct::core::AssetId{12, 0}},
        {duct::resource::MaterialAlphaMode::Blend, duct::scene_renderer::RenderQueue::Transparent,
         "/materials/alpha_blend", duct::core::AssetId{13, 0}},
    };

    for (const auto& testCase : cases) {
        duct::ecs::World world;
        duct::io::VFS vfs;
        duct::resource::Registry resources(vfs);
        duct::resource::AssetRegistry assets;

        const auto meshPath = std::string{"/meshes/alpha_queue"};
        auto meshRegResult =
            resources.RegisterLoaded<MeshResource>(meshPath, MakeSingleSubmeshMesh());
        ASSERT_TRUE(meshRegResult.IsOk());
        const auto meshAssetId = duct::core::AssetId{10, 0};
        auto meshAssetResult =
            assets.RegisterAsset(meshAssetId, meshPath, Traits<MeshResource>::GetTypeHash());
        ASSERT_TRUE(meshAssetResult.IsOk());
        RegisterDefaultMaterial(resources, assets, testCase.materialPath, testCase.materialAssetId,
                                testCase.alphaMode);

        auto entity = world.CreateEntity();
        ASSERT_TRUE(!entity.IsNull());

        auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
        ASSERT_TRUE(transformResult.IsOk());
        transformResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

        ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
        EXPECT_TRUE(AddTransformDirty(world, entity));

        auto mrResult = world.AddComponent<duct::scene::MeshRenderer>(entity);
        ASSERT_TRUE(mrResult.IsOk());
        auto& mr = mrResult.Unwrap().get();
        mr.visible = true;
        mr.meshRef.assetId = meshAssetId;
        mr.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
        mr.materials.back().assetId = testCase.materialAssetId;

        duct::scene::ComputeWorldTransforms cwt(world);
        cwt.OnUpdate();

        (void)world.SetSingleton<duct::scene_renderer::RenderViewData>(
            duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

        duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
        auto result = renderer.OnUpdate(ViewFromWorld(world), EmptyCulling());
        ASSERT_TRUE(result.IsOk()) << result.GetError().Message();

        const auto& renderItems = renderer.GetRenderItemBatch().GetItems();
        ASSERT_EQ(renderItems.size(), 1U);
        EXPECT_EQ(renderItems[0].queue, testCase.expectedQueue);
    }
}

// ===========================================================================
// Invisible entity (visible=false) is skipped
// ===========================================================================

TEST(SceneRenderer, InvisibleEntitySkipped) {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto mesh = MakeSingleSubmeshMesh();
    const auto path = std::string{"/meshes/test"};
    auto regResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    EXPECT_TRUE(regResult.IsOk());

    auto assetId = duct::core::AssetId{1, 0};
    auto assetRegResult = assets.RegisterAsset(assetId, path, Traits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(assetRegResult.IsOk());
    const auto materialAssetId = duct::core::AssetId{2, 0};
    RegisterDefaultMaterial(resources, assets, "/materials/default_multi", materialAssetId);

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());

    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(transformResult.IsOk());
    transformResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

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

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
    auto result = renderer.OnUpdate(ViewFromWorld(world), EmptyCulling());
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
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto mesh = MakeSingleSubmeshMesh();
    const auto path = std::string{"/meshes/test"};
    auto regResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    EXPECT_TRUE(regResult.IsOk());

    auto assetId = duct::core::AssetId{1, 0};
    auto assetRegResult = assets.RegisterAsset(assetId, path, Traits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(assetRegResult.IsOk());

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());

    // Add Transform and MeshRenderer but no LocalToWorld, so renderer queries do not match.
    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(transformResult.IsOk());
    transformResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

    auto mrResult = world.AddComponent<duct::scene::MeshRenderer>(entity);
    ASSERT_TRUE(mrResult.IsOk());
    auto& mr = mrResult.Unwrap().get();
    mr.visible = true;
    mr.meshRef.assetId = assetId;

    // Do NOT run ComputeWorldTransforms — entity won't have LocalToWorld

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
    auto result = renderer.OnUpdate(ViewFromWorld(world), EmptyCulling());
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
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());

    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(transformResult.IsOk());
    transformResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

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

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
    auto result = renderer.OnUpdate(ViewFromWorld(world), EmptyCulling());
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

TEST(SceneRenderer, ZeroIndexSubmeshFailsHard) {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto mesh = MakeZeroIndexSubmeshMesh();
    const auto path = std::string{"/meshes/zero_submesh"};
    auto regResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    EXPECT_TRUE(regResult.IsOk());

    auto assetId = duct::core::AssetId{7, 0};
    auto assetRegResult = assets.RegisterAsset(assetId, path, Traits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(assetRegResult.IsOk());
    const auto materialAssetId = duct::core::AssetId{8, 0};
    RegisterDefaultMaterial(resources, assets, "/materials/zero_submesh", materialAssetId);

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());

    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(transformResult.IsOk());
    transformResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));

    auto mrResult = world.AddComponent<duct::scene::MeshRenderer>(entity);
    ASSERT_TRUE(mrResult.IsOk());
    auto& mr = mrResult.Unwrap().get();
    mr.visible = true;
    mr.meshRef.assetId = assetId;
    mr.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    mr.materials.back().assetId = materialAssetId;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
    auto result = renderer.OnUpdate(ViewFromWorld(world), EmptyCulling());
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(std::string(result.GetError().Message()),
              "Mesh submesh indexCount must be non-zero for rendering");

    EXPECT_TRUE(renderer.GetRenderItemBatch().GetItems().empty());

    const auto& metrics = renderer.GetFrameMetrics();
    EXPECT_EQ(metrics.visibleEntityCount, 1U);
    EXPECT_EQ(metrics.hardResourceErrorCount, 1U);
    EXPECT_EQ(metrics.skippedInvalidResourceCount, 0U);
    EXPECT_EQ(metrics.generatedRenderItemCount, 0U);
    ASSERT_EQ(renderer.GetVisibilitySet().GetEntries().size(), 1U);
    EXPECT_EQ(renderer.GetVisibilitySet().GetEntries()[0].classification,
              duct::scene_renderer::VisibilityClassification::SkippedInvalidResource);
    EXPECT_EQ(renderer.GetVisibilitySet().GetEntries()[0].reason,
              duct::scene_renderer::VisibilityReason::InvalidResource);
}

// ===========================================================================
// Missing RenderViewData singleton produces zero render items, no crash
// ===========================================================================

TEST(SceneRenderer, MissingRenderViewDataNoRenderItems) {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto mesh = MakeSingleSubmeshMesh();
    const auto path = std::string{"/meshes/test"};
    auto regResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    EXPECT_TRUE(regResult.IsOk());

    auto assetId = duct::core::AssetId{1, 0};
    auto assetRegResult = assets.RegisterAsset(assetId, path, Traits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(assetRegResult.IsOk());

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());

    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(transformResult.IsOk());
    transformResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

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

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
    auto result = renderer.OnUpdate(ViewFromWorld(world), EmptyCulling());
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
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto mesh = MakeMultiSubmeshMesh();
    const auto path = std::string{"/meshes/test"};
    auto regResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    EXPECT_TRUE(regResult.IsOk());

    auto assetId = duct::core::AssetId{1, 0};
    auto assetRegResult = assets.RegisterAsset(assetId, path, Traits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(assetRegResult.IsOk());
    const auto materialAssetId = duct::core::AssetId{2, 0};
    RegisterDefaultMaterial(resources, assets, "/materials/multi_submesh", materialAssetId);

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());

    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(transformResult.IsOk());
    transformResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));

    auto mrResult = world.AddComponent<duct::scene::MeshRenderer>(entity);
    ASSERT_TRUE(mrResult.IsOk());
    auto& mr = mrResult.Unwrap().get();
    mr.visible = true;
    mr.meshRef.assetId = assetId;
    duct::resource::Ref<duct::resource::MaterialResource> slotMaterial;
    slotMaterial.assetId = materialAssetId;
    mr.materials = {slotMaterial, slotMaterial};

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
    auto result = renderer.OnUpdate(ViewFromWorld(world), EmptyCulling());
    EXPECT_TRUE(result.IsOk());

    const auto& renderItems = renderer.GetRenderItemBatch().GetItems();
    // Two submeshes should produce two render items
    EXPECT_TRUE(renderItems.size() == 2);
    EXPECT_TRUE(renderItems[0].indexCount == 3);
    EXPECT_TRUE(renderItems[0].materialSlot == 0);
    EXPECT_TRUE(renderItems[1].indexCount == 3);
    EXPECT_TRUE(renderItems[1].materialSlot == 1);
}

TEST(SceneRenderer, EachSubmeshUsesItsSlotMaterial) {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    auto meshReg = resources.RegisterLoaded<MeshResource>("/meshes/slots", MakeMultiSubmeshMesh());
    ASSERT_TRUE(meshReg.IsOk());
    const auto meshAssetId = duct::core::AssetId{41, 0};
    ASSERT_TRUE(
        assets.RegisterAsset(meshAssetId, "/meshes/slots", Traits<MeshResource>::GetTypeHash())
            .IsOk());
    const auto firstMaterial = duct::core::AssetId{42, 0};
    const auto secondMaterial = duct::core::AssetId{43, 0};
    RegisterDefaultMaterial(resources, assets, "/materials/slot0", firstMaterial);
    RegisterDefaultMaterial(resources, assets, "/materials/slot1", secondMaterial);

    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<duct::scene::Transform>(entity).IsOk());
    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto& rendererComponent = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
    rendererComponent.visible = true;
    rendererComponent.meshRef.assetId = meshAssetId;
    duct::resource::Ref<duct::resource::MaterialResource> first;
    first.assetId = firstMaterial;
    duct::resource::Ref<duct::resource::MaterialResource> second;
    second.assetId = secondMaterial;
    rendererComponent.materials = {first, second};
    duct::scene::ComputeWorldTransforms(world).OnUpdate();
    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
    ASSERT_TRUE(renderer.OnUpdate(ViewFromWorld(world), EmptyCulling()).IsOk());
    const auto& items = renderer.GetRenderItemBatch().GetItems();
    ASSERT_EQ(items.size(), 2U);
    EXPECT_EQ(items[0].materialAssetId, firstMaterial);
    EXPECT_EQ(items[1].materialAssetId, secondMaterial);
}

TEST(SceneRenderer, MaterialSlotOutOfRangeReturnsError) {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    ASSERT_TRUE(
        resources.RegisterLoaded<MeshResource>("/meshes/range", MakeMultiSubmeshMesh()).IsOk());
    const auto meshAssetId = duct::core::AssetId{51, 0};
    ASSERT_TRUE(
        assets.RegisterAsset(meshAssetId, "/meshes/range", Traits<MeshResource>::GetTypeHash())
            .IsOk());
    const auto materialAssetId = duct::core::AssetId{52, 0};
    RegisterDefaultMaterial(resources, assets, "/materials/only_slot0", materialAssetId);

    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<duct::scene::Transform>(entity).IsOk());
    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto& rendererComponent = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
    rendererComponent.visible = true;
    rendererComponent.meshRef.assetId = meshAssetId;
    duct::resource::Ref<duct::resource::MaterialResource> only;
    only.assetId = materialAssetId;
    rendererComponent.materials = {only};
    duct::scene::ComputeWorldTransforms(world).OnUpdate();
    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
    EXPECT_TRUE(renderer.OnUpdate(ViewFromWorld(world), EmptyCulling()).IsErr());
}

TEST(SceneRenderer, NullMaterialInSlotReturnsError) {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    ASSERT_TRUE(
        resources.RegisterLoaded<MeshResource>("/meshes/nullslot", MakeSingleSubmeshMesh()).IsOk());
    const auto meshAssetId = duct::core::AssetId{61, 0};
    ASSERT_TRUE(
        assets.RegisterAsset(meshAssetId, "/meshes/nullslot", Traits<MeshResource>::GetTypeHash())
            .IsOk());
    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<duct::scene::Transform>(entity).IsOk());
    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto& rendererComponent = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
    rendererComponent.visible = true;
    rendererComponent.meshRef.assetId = meshAssetId;
    rendererComponent.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    duct::scene::ComputeWorldTransforms(world).OnUpdate();
    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
    EXPECT_TRUE(renderer.OnUpdate(ViewFromWorld(world), EmptyCulling()).IsErr());
}

TEST(SceneRenderer, EmptyMaterialsReturnsError) {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    ASSERT_TRUE(
        resources.RegisterLoaded<MeshResource>("/meshes/empty", MakeSingleSubmeshMesh()).IsOk());
    const auto meshAssetId = duct::core::AssetId{71, 0};
    ASSERT_TRUE(
        assets.RegisterAsset(meshAssetId, "/meshes/empty", Traits<MeshResource>::GetTypeHash())
            .IsOk());
    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<duct::scene::Transform>(entity).IsOk());
    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto& rendererComponent = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
    rendererComponent.visible = true;
    rendererComponent.meshRef.assetId = meshAssetId;
    duct::scene::ComputeWorldTransforms(world).OnUpdate();
    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
    EXPECT_TRUE(renderer.OnUpdate(ViewFromWorld(world), EmptyCulling()).IsErr());
}

// ===========================================================================
// Registered material and albedo texture populate draw material fields
// ===========================================================================

TEST(SceneRenderer, RegisteredMaterialAndAlbedoProduceDrawMaterialData) {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;

    const auto meshPath = std::string{"/meshes/material_test"};
    auto meshRegResult = resources.RegisterLoaded<MeshResource>(meshPath, MakeSingleSubmeshMesh());
    EXPECT_TRUE(meshRegResult.IsOk());
    const auto meshAssetId = duct::core::AssetId{1, 0};
    auto meshAssetResult =
        assets.RegisterAsset(meshAssetId, meshPath, Traits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(meshAssetResult.IsOk());

    const auto texturePath = std::string{"/textures/white"};
    auto textureRegResult =
        resources.RegisterLoaded<duct::resource::TextureResource>(texturePath, MakeWhiteTexture());
    EXPECT_TRUE(textureRegResult.IsOk());
    const auto textureAssetId = duct::core::AssetId{2, 0};
    auto textureAssetResult = assets.RegisterAsset(
        textureAssetId, texturePath, Traits<duct::resource::TextureResource>::GetTypeHash());
    EXPECT_TRUE(textureAssetResult.IsOk());

    duct::resource::MaterialTextureSlots slots;
    slots.baseColorMap.texture.assetId = textureAssetId;
    duct::resource::MaterialResource material(duct::math::float4{0.25f, 0.5f, 0.75f, 1.0f}, 0.2f,
                                              0.8f, 1.25f, duct::math::float3{0.1f, 0.2f, 0.3f},
                                              slots);

    const auto materialPath = std::string{"/materials/blue"};
    auto materialRegResult = resources.RegisterLoaded<duct::resource::MaterialResource>(
        materialPath, std::move(material));
    EXPECT_TRUE(materialRegResult.IsOk());
    const auto materialAssetId = duct::core::AssetId{3, 0};
    auto materialAssetResult = assets.RegisterAsset(
        materialAssetId, materialPath, Traits<duct::resource::MaterialResource>::GetTypeHash());
    EXPECT_TRUE(materialAssetResult.IsOk());

    auto entity = world.CreateEntity();
    world.AddComponent<duct::scene::Transform>(entity).Unwrap().get().position =
        float3{0.0f, 0.0f, 0.0f};
    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto& meshRenderer = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
    meshRenderer.visible = true;
    meshRenderer.meshRef.assetId = meshAssetId;
    meshRenderer.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    meshRenderer.materials.back().assetId = materialAssetId;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
    auto result = renderer.OnUpdate(ViewFromWorld(world), EmptyCulling());
    EXPECT_TRUE(result.IsOk());

    const auto& renderItems = renderer.GetRenderItemBatch().GetItems();
    EXPECT_TRUE(renderItems.size() == 1);
    EXPECT_EQ(renderItems[0].materialAssetId, materialAssetId);

    const auto& metrics = renderer.GetFrameMetrics();
    EXPECT_EQ(metrics.generatedRenderItemCount, 1U);
}

// ===========================================================================
// Registered but not loaded material refs fail visibly.
// ===========================================================================

TEST(SceneRenderer, UnloadedMaterialReturnsError) {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;

    const auto meshPath = std::string{"/meshes/missing_material_test"};
    auto meshRegResult = resources.RegisterLoaded<MeshResource>(meshPath, MakeSingleSubmeshMesh());
    EXPECT_TRUE(meshRegResult.IsOk());
    const auto meshAssetId = duct::core::AssetId{1, 0};
    auto meshAssetResult =
        assets.RegisterAsset(meshAssetId, meshPath, Traits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(meshAssetResult.IsOk());

    const auto materialAssetId = duct::core::AssetId{5, 0};
    auto materialAssetResult =
        assets.RegisterAsset(materialAssetId, "/materials/not_loaded",
                             Traits<duct::resource::MaterialResource>::GetTypeHash());
    EXPECT_TRUE(materialAssetResult.IsOk());

    auto entity = world.CreateEntity();
    world.AddComponent<duct::scene::Transform>(entity).Unwrap().get().position =
        float3{0.0f, 0.0f, 0.0f};
    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto& meshRenderer = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
    meshRenderer.visible = true;
    meshRenderer.meshRef.assetId = meshAssetId;
    meshRenderer.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    meshRenderer.materials.back().assetId = materialAssetId;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
    auto result = renderer.OnUpdate(ViewFromWorld(world), EmptyCulling());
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
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;

    const auto meshPath = std::string{"/meshes/type_mismatch_test"};
    auto meshRegResult = resources.RegisterLoaded<MeshResource>(meshPath, MakeSingleSubmeshMesh());
    EXPECT_TRUE(meshRegResult.IsOk());
    const auto meshAssetId = duct::core::AssetId{1, 0};
    auto meshAssetResult =
        assets.RegisterAsset(meshAssetId, meshPath, Traits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(meshAssetResult.IsOk());

    const auto materialAssetId = duct::core::AssetId{4, 0};
    auto badMaterialAssetResult =
        assets.RegisterAsset(materialAssetId, "/materials/wrong_type",
                             Traits<duct::resource::TextureResource>::GetTypeHash());
    EXPECT_TRUE(badMaterialAssetResult.IsOk());

    auto entity = world.CreateEntity();
    world.AddComponent<duct::scene::Transform>(entity).Unwrap().get().position =
        float3{0.0f, 0.0f, 0.0f};
    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto& meshRenderer = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
    meshRenderer.visible = true;
    meshRenderer.meshRef.assetId = meshAssetId;
    meshRenderer.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    meshRenderer.materials.back().assetId = materialAssetId;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
    auto result = renderer.OnUpdate(ViewFromWorld(world), EmptyCulling());
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == ErrorCode::ResourceTypeMismatch);

    const auto& metrics = renderer.GetFrameMetrics();
    EXPECT_EQ(metrics.hardResourceErrorCount, 1U);
    EXPECT_EQ(metrics.generatedRenderItemCount, 0U);
}

// ===========================================================================
// Non-null missing texture refs fail at extract. Optional null slots do not.
// ===========================================================================

TEST(SceneRenderer, MissingRequiredTextureFailsExtract) {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;

    const auto meshPath = std::string{"/meshes/missing_required_texture"};
    auto meshRegResult = resources.RegisterLoaded<MeshResource>(meshPath, MakeSingleSubmeshMesh());
    EXPECT_TRUE(meshRegResult.IsOk());
    const auto meshAssetId = duct::core::AssetId{20, 0};
    auto meshAssetResult =
        assets.RegisterAsset(meshAssetId, meshPath, Traits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(meshAssetResult.IsOk());

    const auto missingTextureAssetId = duct::core::AssetId{22, 0};
    auto textureAssetResult =
        assets.RegisterAsset(missingTextureAssetId, "/textures/not_loaded",
                             Traits<duct::resource::TextureResource>::GetTypeHash());
    EXPECT_TRUE(textureAssetResult.IsOk());

    duct::resource::MaterialTextureSlots slots;
    slots.baseColorMap.texture.assetId = missingTextureAssetId;
    duct::resource::MaterialResource material(duct::math::float4{1.0F, 1.0F, 1.0F, 1.0F}, 0.0F,
                                              0.5F, 1.0F, duct::math::float3{0.0F, 0.0F, 0.0F},
                                              slots);
    const auto materialAssetId = duct::core::AssetId{21, 0};
    auto materialRegResult = resources.RegisterLoaded<duct::resource::MaterialResource>(
        "/materials/missing_required_texture", std::move(material));
    EXPECT_TRUE(materialRegResult.IsOk());
    auto materialAssetResult =
        assets.RegisterAsset(materialAssetId, "/materials/missing_required_texture",
                             Traits<duct::resource::MaterialResource>::GetTypeHash());
    EXPECT_TRUE(materialAssetResult.IsOk());

    auto entity = world.CreateEntity();
    world.AddComponent<duct::scene::Transform>(entity).Unwrap().get().position =
        float3{0.0f, 0.0f, 0.0f};
    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto& meshRenderer = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
    meshRenderer.visible = true;
    meshRenderer.meshRef.assetId = meshAssetId;
    meshRenderer.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    meshRenderer.materials.back().assetId = materialAssetId;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
    auto result = renderer.OnUpdate(ViewFromWorld(world), EmptyCulling());
    ASSERT_TRUE(result.IsErr());

    const auto& metrics = renderer.GetFrameMetrics();
    EXPECT_EQ(metrics.hardResourceErrorCount, 1U);
    EXPECT_EQ(metrics.generatedRenderItemCount, 0U);
}

TEST(SceneRenderer, CpuExtractDoesNotRequireGpuServices) {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto meshRegResult =
        resources.RegisterLoaded<MeshResource>("/meshes/cpu_extract", MakeSingleSubmeshMesh());
    ASSERT_TRUE(meshRegResult.IsOk());
    const auto meshAssetId = duct::core::AssetId{30, 0};
    ASSERT_TRUE(
        assets
            .RegisterAsset(meshAssetId, "/meshes/cpu_extract", Traits<MeshResource>::GetTypeHash())
            .IsOk());
    const auto materialAssetId = duct::core::AssetId{31, 0};
    RegisterDefaultMaterial(resources, assets, "/materials/cpu_extract", materialAssetId);

    auto entity = world.CreateEntity();
    world.AddComponent<duct::scene::Transform>(entity).Unwrap().get().position =
        float3{1.0f, 2.0f, 3.0f};
    ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto& meshRenderer = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
    meshRenderer.visible = true;
    meshRenderer.meshRef.assetId = meshAssetId;
    meshRenderer.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    meshRenderer.materials.back().assetId = materialAssetId;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();
    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
    auto result = renderer.OnUpdate(ViewFromWorld(world), EmptyCulling());
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();

    const auto& items = renderer.GetRenderItemBatch().GetItems();
    ASSERT_EQ(items.size(), 1U);
    EXPECT_EQ(items[0].meshAssetId, meshAssetId);
    EXPECT_EQ(items[0].materialAssetId, materialAssetId);
    EXPECT_TRUE(!items[0].resolvedMesh.IsNull());
    EXPECT_TRUE(!items[0].resolvedMaterial.IsNull());
    EXPECT_EQ(items[0].indexCount, 3U);
    EXPECT_EQ(items[0].firstIndex, 0U);
    EXPECT_EQ(items[0].submeshIndex, 0U);
    EXPECT_EQ(items[0].queue, duct::scene_renderer::RenderQueue::Opaque);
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
        WriteBinaryFile(tempDir / "model_0.ducttex", textureBytes);
    }

    {
        duct::resource::MaterialTextureSlots slots;
        slots.baseColorMap.texture.assetId = textureAssetId;
        duct::resource::MaterialResource material(duct::math::float4{0.8f, 0.2f, 0.1f, 1.0f}, 0.4f,
                                                  0.6f, 1.5f, duct::math::float3{0.2f, 0.1f, 0.0f},
                                                  slots);
        auto materialBytesResult = duct::resource::WriteMaterialToBytes(material);
        ASSERT_TRUE(materialBytesResult.IsOk());
        auto materialBytes = std::move(materialBytesResult).Unwrap();
        WriteBinaryFile(tempDir / "model_0.ductmat", materialBytes);
    }

    duct::io::VFS vfs;
    duct::io::MountDesc mount;
    mount.virtualRoot = "/imported/";
    mount.physicalRoot = tempDir;
    auto mountResult = vfs.Mount(mount);
    EXPECT_TRUE(mountResult.IsOk());

    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    auto meshAssetResult = assets.RegisterAsset(meshAssetId, "/imported/model.ductmesh",
                                                Traits<MeshResource>::GetTypeHash());
    EXPECT_TRUE(meshAssetResult.IsOk());
    auto textureAssetResult =
        assets.RegisterAsset(textureAssetId, "/imported/model_0.ducttex",
                             Traits<duct::resource::TextureResource>::GetTypeHash());
    EXPECT_TRUE(textureAssetResult.IsOk());
    auto materialAssetResult =
        assets.RegisterAsset(materialAssetId, "/imported/model_0.ductmat",
                             Traits<duct::resource::MaterialResource>::GetTypeHash());
    EXPECT_TRUE(materialAssetResult.IsOk());

    auto meshLoadResult = resources.Load<MeshResource>("/imported/model.ductmesh");
    EXPECT_TRUE(meshLoadResult.IsOk());
    auto textureLoadResult =
        resources.Load<duct::resource::TextureResource>("/imported/model_0.ducttex");
    EXPECT_TRUE(textureLoadResult.IsOk());
    auto materialLoadResult =
        resources.Load<duct::resource::MaterialResource>("/imported/model_0.ductmat");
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
    meshRenderer.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    meshRenderer.materials.back().assetId = materialAssetId;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true});

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
    auto result = renderer.OnUpdate(ViewFromWorld(world), EmptyCulling());
    EXPECT_TRUE(result.IsOk());

    const auto& renderItems = renderer.GetRenderItemBatch().GetItems();
    EXPECT_TRUE(renderItems.size() == 1);
    EXPECT_EQ(renderItems[0].materialAssetId, materialAssetId);
    EXPECT_TRUE(!renderItems[0].resolvedMaterial.IsNull());

    auto capturedBatch = renderer.TakeRenderItemBatch();
    EXPECT_EQ(capturedBatch.GetItems().data(), renderItems.data());
    EXPECT_EQ(capturedBatch.GetItems().size(), 1U);
    EXPECT_EQ(renderer.GetRenderItemBatch().GetItems().size(), 0U);
    ASSERT_TRUE(renderer.OnUpdate(ViewFromWorld(world), EmptyCulling()).IsOk());
    EXPECT_EQ(capturedBatch.GetItems()[0].materialAssetId, materialAssetId);
    EXPECT_EQ(renderer.GetRenderItemBatch().GetItems().size(), 1U);

    RemoveTempDir(tempDir);
}

// ===========================================================================
// SceneRenderer is constructible and RenderItemBatch returns empty on fresh
// ===========================================================================

TEST(SceneRenderer, SceneRendererFreshRenderItems) {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);
    const auto& renderItems = renderer.GetRenderItemBatch().GetItems();
    EXPECT_TRUE(renderItems.size() == 0);
}

} // namespace
