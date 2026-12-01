#include "engine/rendering/scene_renderer/culling_types.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/scene_renderer.h"

#include "engine/core/io/vfs.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/ecs/world.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/scene_extract_test_support.h"
#include "tests/shared/scene/transform_dirty_test_helpers.h"

#include <cstdint>
#include <gtest/gtest.h>
#include <utility>
#include <vector>

namespace {

using duct::math::float3;
using duct::resource::MeshResource;
using duct::resource::StaticMeshVertex;
using duct::resource::Traits;
using duct::tests::scene::AddTransformDirty;

[[nodiscard]] auto MakeSingleSubmeshMesh() -> MeshResource {
    return MeshResource(
        std::vector<StaticMeshVertex>{
            {{0.0F, 0.0F, 0.0F}, {0.0F, 0.0F, 1.0F}, {0.0F, 0.0F}, {1.0F, 0.0F, 0.0F, 1.0F}},
            {{1.0F, 0.0F, 0.0F}, {0.0F, 0.0F, 1.0F}, {1.0F, 0.0F}, {1.0F, 0.0F, 0.0F, 1.0F}},
            {{0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 1.0F}, {0.5F, 1.0F}, {1.0F, 0.0F, 0.0F, 1.0F}},
        },
        std::vector<std::uint32_t>{0, 1, 2}, std::vector<MeshResource::SubMesh>{{0, 3, 0}});
}

struct SceneRendererVisFixture {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::Registry resources{vfs};
    duct::resource::AssetRegistry assets;
    duct::ecs::EntityHandle entity;

    SceneRendererVisFixture() {
        const std::string path = "/meshes/vis_test";
        (void)resources.RegisterLoaded<MeshResource>(path, MakeSingleSubmeshMesh());
        duct::core::AssetId id{42, 0};
        (void)assets.RegisterAsset(id, path, Traits<MeshResource>::GetTypeHash());
        const std::string materialPath = "/materials/vis_default";
        duct::core::AssetId materialId{43, 0};
        duct::resource::MaterialTextureSlots slots;
        duct::resource::MaterialResource material(duct::math::float4{1.0F, 1.0F, 1.0F, 1.0F}, 0.0F,
                                                  0.5F, 1.0F, duct::math::float3{0.0F, 0.0F, 0.0F},
                                                  slots);
        (void)resources.RegisterLoaded<duct::resource::MaterialResource>(materialPath,
                                                                         std::move(material));
        (void)assets.RegisterAsset(materialId, materialPath,
                                   Traits<duct::resource::MaterialResource>::GetTypeHash());

        entity = world.CreateEntity();
        world.AddComponent<duct::scene::Transform>(entity).Unwrap().get().position =
            float3{0.0F, 0.0F, 0.0F};
        (void)world.AddComponent<duct::scene::LocalToWorld>(entity);
        (void)AddTransformDirty(world, entity);
        auto& mr = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
        mr.visible = true;
        mr.meshRef.assetId = id;
        mr.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
        mr.materials.back().assetId = materialId;

        duct::scene::ComputeWorldTransforms cwt(world);
        cwt.OnUpdate();

        world.SetSingleton<duct::scene_renderer::RenderViewData>(
            duct::scene_renderer::RenderViewData{.hasActiveCamera = true});
    }
};

void StampCulled(duct::scene_renderer::ViewCullingResult& culling, duct::ecs::EntityHandle entity,
                 bool visibleThisFrame) {
    culling = duct::scene_renderer::ViewCullingResult(culling.generation, culling.hasActiveCamera,
                                                      {{entity, visibleThisFrame}});
}

TEST(SceneRendererVisibility, CulledEntitySkipsRenderItem) {
    SceneRendererVisFixture f;
    duct::scene_renderer::ViewCullingResult culling;
    StampCulled(culling, f.entity, /*visibleThisFrame=*/false);

    duct::scene_renderer::SceneRenderer renderer(f.world, f.resources, f.assets);
    EXPECT_TRUE(renderer.OnUpdate(duct::tests::rendering::ViewFromWorld(f.world), culling).IsOk());
    EXPECT_EQ(renderer.GetRenderItemBatch().GetItems().size(), 0u);

    const auto& metrics = renderer.GetFrameMetrics();
    EXPECT_EQ(metrics.matchedEntityCount, 1U);
    EXPECT_EQ(metrics.visibleEntityCount, 0U);
    EXPECT_EQ(metrics.culledEntityCount, 1U);
    EXPECT_EQ(metrics.generatedRenderItemCount, 0U);
    EXPECT_EQ(renderer.GetVisibilitySet().GetCulledCount(), 1U);
}

TEST(SceneRendererVisibility, UnclassifiedEntityRendersByDefault) {
    SceneRendererVisFixture f;

    duct::scene_renderer::SceneRenderer renderer(f.world, f.resources, f.assets);
    EXPECT_TRUE(renderer
                    .OnUpdate(duct::tests::rendering::ViewFromWorld(f.world),
                              duct::tests::rendering::EmptyCulling())
                    .IsOk());
    EXPECT_EQ(renderer.GetRenderItemBatch().GetItems().size(), 1u);
    EXPECT_EQ(renderer.GetFrameMetrics().visibleEntityCount, 1U);
}

TEST(SceneRendererVisibility, MeshRendererVisibleFalseStillSkips) {
    SceneRendererVisFixture f;
    f.world.GetComponent<duct::scene::MeshRenderer>(f.entity).Unwrap().get().visible = false;

    duct::scene_renderer::SceneRenderer renderer(f.world, f.resources, f.assets);
    EXPECT_TRUE(renderer
                    .OnUpdate(duct::tests::rendering::ViewFromWorld(f.world),
                              duct::tests::rendering::EmptyCulling())
                    .IsOk());
    EXPECT_EQ(renderer.GetRenderItemBatch().GetItems().size(), 0u);
    EXPECT_EQ(renderer.GetFrameMetrics().hiddenEntityCount, 1U);
}

TEST(SceneRendererVisibility, CameraCulledOpaqueRemainsShadowCasterOnlyWhenRequested) {
    SceneRendererVisFixture f;
    f.world.GetComponent<duct::scene::Transform>(f.entity).Unwrap().get().position = {11, 7, -3};
    f.world.GetComponent<duct::scene::TransformDirty>(f.entity).Unwrap().get().value = true;
    duct::tests::scene::QueueTransformDirty(f.world, f.entity);
    duct::scene::ComputeWorldTransforms(f.world).OnUpdate();
    duct::scene_renderer::ViewCullingResult culling;
    StampCulled(culling, f.entity, false);
    duct::scene_renderer::SceneRenderer renderer(f.world, f.resources, f.assets);
    ASSERT_TRUE(
        renderer.OnUpdate(duct::tests::rendering::ViewFromWorld(f.world), culling, nullptr, true)
            .IsOk());
    const auto& batch = renderer.GetRenderItemBatch();
    EXPECT_TRUE(batch.GetItems().empty());
    ASSERT_EQ(batch.GetShadowCasterItems().size(), 1U);
    ASSERT_EQ(batch.GetShadowCasterBounds().size(), 1U);
    EXPECT_EQ(batch.GetShadowCasterBounds()[0].min, (float3{11, 7, -3}));
    EXPECT_EQ(batch.GetShadowCasterBounds()[0].max, (float3{12, 8, -3}));
    EXPECT_EQ(batch.GetShadowCasterItems()[0].visibility,
              duct::scene_renderer::VisibilityClassification::Culled);
    EXPECT_EQ(batch.GetShadowCasterItems()[0].queue,
              duct::scene_renderer::RenderQueue::ShadowCaster);
    ASSERT_TRUE(renderer.OnUpdate(duct::tests::rendering::ViewFromWorld(f.world), culling).IsOk());
    EXPECT_TRUE(batch.GetShadowCasterItems().empty());
    EXPECT_TRUE(batch.GetShadowCasterBounds().empty());
}

TEST(SceneRendererVisibility, CulledBlendDoesNotRequireUnusedTextureButVisibleBlendDoes) {
    SceneRendererVisFixture f;
    duct::resource::MaterialTextureSlots slots;
    slots.baseColorMap.texture.assetId = {94, 0}; // Authored dependency is not loaded.
    duct::resource::MaterialResource material({1, 1, 1, 0.5F}, 0, 0.5F, 1, {}, slots,
                                              duct::resource::MaterialAlphaMode::Blend);
    const duct::core::AssetId materialId{93, 0};
    ASSERT_TRUE(f.resources
                    .RegisterLoaded<duct::resource::MaterialResource>("/materials/culled_blend",
                                                                      std::move(material))
                    .IsOk());
    ASSERT_TRUE(f.assets
                    .RegisterAsset(materialId, "/materials/culled_blend",
                                   Traits<duct::resource::MaterialResource>::GetTypeHash())
                    .IsOk());
    f.world.TryGetComponent<duct::scene::MeshRenderer>(f.entity)->materials[0].assetId = materialId;
    duct::scene_renderer::SceneRenderer renderer(f.world, f.resources, f.assets);
    duct::scene_renderer::ViewCullingResult culling;
    StampCulled(culling, f.entity, false);
    for (const bool collectShadows : {false, true}) {
        ASSERT_TRUE(renderer
                        .OnUpdate(duct::tests::rendering::ViewFromWorld(f.world), culling, nullptr,
                                  collectShadows)
                        .IsOk());
        EXPECT_TRUE(renderer.GetRenderItemBatch().GetItems().empty());
        EXPECT_TRUE(renderer.GetRenderItemBatch().GetShadowCasterItems().empty());
        EXPECT_EQ(renderer.GetFrameMetrics().hardResourceErrorCount, 0U);
    }
    const auto shared = *f.world.TryGetComponent<duct::scene::MeshRenderer>(f.entity);
    const auto second = f.world.CreateEntity();
    ASSERT_TRUE(f.world.AddComponent<duct::scene::LocalToWorld>(second).IsOk());
    f.world.AddComponent<duct::scene::MeshRenderer>(second).Unwrap().get() = shared;
    std::vector<duct::ecs::EntityHandle> order;
    f.world.ForEachEntityWith<duct::scene::MeshRenderer, duct::scene::LocalToWorld>(
        [&](auto entity, const auto&, const auto&) { order.push_back(entity); });
    ASSERT_EQ(order.size(), 2U);
    culling = duct::scene_renderer::ViewCullingResult(culling.generation, culling.hasActiveCamera,
                                                      {{order[0], false}, {order[1], true}});
    EXPECT_TRUE(
        renderer.OnUpdate(duct::tests::rendering::ViewFromWorld(f.world), culling, nullptr, true)
            .IsErr());
    EXPECT_EQ(renderer.GetFrameMetrics().hardResourceErrorCount, 1U);
    EXPECT_EQ(renderer.GetFrameMetrics().matchedEntityCount, 2U);
}

} // namespace

TEST(SceneRendererVisibility, RecycledBatchStorageDoesNotMutateFrozenCopies) {
    SceneRendererVisFixture fixture;
    duct::scene_renderer::SceneRenderer renderer(fixture.world, fixture.resources, fixture.assets);
    const auto view = duct::tests::rendering::ViewFromWorld(fixture.world);
    ASSERT_TRUE(renderer.OnUpdate(view, {}).IsOk());
    auto batch = renderer.TakeRenderItemBatch();
    ASSERT_EQ(batch.GetItems().size(), 1U);
    const auto frozen = batch;
    const auto* storage = batch.GetItems().data();
    renderer.RecycleRenderItemBatch(std::move(batch));
    EXPECT_TRUE(renderer.GetRenderItemBatch().GetItems().empty());
    auto& mesh =
        fixture.world.GetComponent<duct::scene::MeshRenderer>(fixture.entity).Unwrap().get();
    mesh.visible = false;
    ASSERT_TRUE(renderer.OnUpdate(view, {}).IsOk());
    EXPECT_TRUE(renderer.GetRenderItemBatch().GetItems().empty());
    ASSERT_EQ(frozen.GetItems().size(), 1U);
    EXPECT_EQ(frozen.GetFrameSerial(), 1U);
    renderer.RecycleRenderItemBatch(renderer.TakeRenderItemBatch());
    mesh.visible = true;
    ASSERT_TRUE(renderer.OnUpdate(view, {}).IsOk());
    ASSERT_EQ(renderer.GetRenderItemBatch().GetItems().size(), 1U);
    EXPECT_EQ(renderer.GetRenderItemBatch().GetItems().data(), storage);
    EXPECT_NE(frozen.GetItems().data(), storage);
    EXPECT_EQ(renderer.GetRenderItemBatch().GetFrameSerial(), 3U);
    EXPECT_EQ(frozen.GetFrameSerial(), 1U);
}
