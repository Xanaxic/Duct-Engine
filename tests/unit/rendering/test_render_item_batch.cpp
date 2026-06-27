#include "engine/rendering/scene_renderer/render_item_batch.h"

#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/mat4.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <gtest/gtest.h>

namespace {

TEST(RenderItemBatch, EmptyBatchCarriesFrameSerialAndContributorOutputs) {
    duct::scene_renderer::RenderItemBatch batch;
    batch.SetFrameSerial(42);

    EXPECT_EQ(batch.GetFrameSerial(), 42U);
    EXPECT_TRUE(batch.GetItems().empty());
    EXPECT_TRUE(batch.GetStaticMeshItems().empty());
    EXPECT_TRUE(batch.GetSkinnedMeshItems().empty());
    EXPECT_TRUE(batch.GetParticleItems().empty());
    EXPECT_TRUE(batch.GetTerrainPatchItems().empty());
    EXPECT_TRUE(batch.GetProceduralItems().empty());
    EXPECT_EQ(batch.GetDiagnostics().matchedEntityCount, 0U);
    EXPECT_EQ(batch.GetDiagnostics().generatedRenderItemCount, 0U);
}

TEST(RenderItemBatch, ClearResetsFrameLocalState) {
    duct::scene_renderer::RenderItem item;
    item.worldFromLocal = duct::math::float4x4::Identity();
    item.previousWorldFromLocal = duct::math::float4x4::Identity();
    item.indexCount = 3;

    duct::scene_renderer::RenderItemBatch batch;
    batch.SetFrameSerial(7);
    batch.AddStaticMeshItem(item);

    batch.Clear();

    EXPECT_EQ(batch.GetFrameSerial(), 0U);
    EXPECT_TRUE(batch.GetItems().empty());
    EXPECT_TRUE(batch.GetStaticMeshItems().empty());
    EXPECT_EQ(batch.GetDiagnostics().generatedRenderItemCount, 0U);
}

TEST(RenderItemBatch, StaticMeshItemStoresBackendNeutralRenderIntent) {
    duct::scene_renderer::RenderItem item;
    item.sourceSceneEntity = duct::core::SceneEntityId{1, 2};
    item.sourceRuntimeEntity = duct::ecs::EntityHandle{3, 4};
    item.meshAssetId = duct::core::AssetId{5, 6};
    item.materialAssetId = duct::core::AssetId{7, 8};
    item.resolvedMesh = duct::resource::ResourceHandle<duct::resource::MeshResource>{9, 10};
    item.resolvedMaterial =
        duct::resource::ResourceHandle<duct::resource::MaterialResource>{11, 12};
    item.worldFromLocal = duct::math::float4x4::Identity();
    item.previousWorldFromLocal = duct::math::float4x4::Identity();
    item.submeshIndex = 2;
    item.firstIndex = 12;
    item.indexCount = 36;
    item.materialSlot = 1;

    duct::scene_renderer::RenderItemBatch batch;
    batch.AddStaticMeshItem(item);

    ASSERT_EQ(batch.GetItems().size(), 1U);
    ASSERT_EQ(batch.GetStaticMeshItems().size(), 1U);
    EXPECT_EQ(batch.GetItems()[0].kind, duct::scene_renderer::RenderItemKind::StaticMesh);
    EXPECT_EQ(batch.GetItems()[0].meshAssetId, item.meshAssetId);
    EXPECT_EQ(batch.GetItems()[0].materialAssetId, item.materialAssetId);
    EXPECT_EQ(batch.GetItems()[0].resolvedMesh, item.resolvedMesh);
    EXPECT_EQ(batch.GetItems()[0].firstIndex, 12U);
    EXPECT_EQ(batch.GetItems()[0].indexCount, 36U);
}

} // namespace
