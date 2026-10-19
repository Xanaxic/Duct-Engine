#include "engine/resource/asset_manifest.h"
#include "engine/resource/load_plan.h"

#include <cstdint>
#include <gtest/gtest.h>
#include <vector>

using duct::core::AssetId;
using duct::resource::BuildLoadPlan;
using duct::resource::LoadBatch;
using duct::resource::LoadNode;
using duct::resource::LoadPlan;

using duct::resource::ManifestDependencyUsage;
using duct::resource::ManifestMountAction;
using duct::resource::ManifestMountedAsset;
using duct::resource::ManifestMountedDependency;
using duct::resource::ManifestMountResult;

static auto MakeTestAssetId(std::uint64_t hi, std::uint64_t lo) -> AssetId {
    return AssetId{hi, lo};
}

static auto MakeMountedAsset(AssetId id, const duct::resource::AssetKindId& kind,
                             std::uint32_t slot = 0, std::uint64_t typeHash = 1,
                             const char* vfsPath = "/test/asset") -> ManifestMountedAsset {
    ManifestMountedAsset asset;
    asset.assetId = id;
    asset.kind = kind;
    asset.slot = slot;
    asset.typeHash = typeHash;
    asset.vfsPath = vfsPath;
    asset.action = ManifestMountAction::Registered;
    return asset;
}

static auto MakeDependency(AssetId from, AssetId to,
                           ManifestDependencyUsage usage = ManifestDependencyUsage::Unknown)
    -> ManifestMountedDependency {
    ManifestMountedDependency dep;
    dep.fromAssetId = from;
    dep.toAssetId = to;
    dep.usage = usage;
    return dep;
}

TEST(LoadPlan, EmptyManifest) {
    ManifestMountResult mountResult;
    mountResult.rootMeshAssetId = MakeTestAssetId(100, 0);

    auto result = BuildLoadPlan(mountResult);
    ASSERT_TRUE(result.IsOk());
    auto& plan = result.Unwrap();
    EXPECT_TRUE(plan.rootMeshAssetId == MakeTestAssetId(100, 0));
    EXPECT_TRUE(plan.nodes.empty());
    EXPECT_TRUE(plan.batches.empty());
}

TEST(LoadPlan, SingleAsset) {
    ManifestMountResult mountResult;
    auto id = MakeTestAssetId(1, 0);
    mountResult.assets.push_back(
        MakeMountedAsset(id, duct::resource::asset_kind_ids::kMesh, 0, 100, "/test/mesh"));

    auto result = BuildLoadPlan(mountResult);
    ASSERT_TRUE(result.IsOk());
    auto& plan = result.Unwrap();
    EXPECT_TRUE(plan.nodes.size() == 1);
    EXPECT_TRUE(plan.batches.size() == 1);
    EXPECT_TRUE(plan.batches[0].nodeIndices.size() == 1);
    EXPECT_TRUE(plan.batches[0].nodeIndices[0] == 0);
    EXPECT_TRUE(plan.nodes[0].request.assetId == id);
    EXPECT_TRUE(plan.nodes[0].kind == duct::resource::asset_kind_ids::kMesh);
    EXPECT_TRUE(plan.nodes[0].slot == 0);
    EXPECT_TRUE(plan.nodes[0].vfsPath == "/test/mesh");
    EXPECT_TRUE(plan.nodes[0].dependsOn.empty());
    EXPECT_TRUE(plan.nodes[0].dependedBy.empty());
}

TEST(LoadPlan, TwoIndependentAssets) {
    ManifestMountResult mountResult;
    auto idA = MakeTestAssetId(1, 0);
    auto idB = MakeTestAssetId(2, 0);
    mountResult.assets.push_back(
        MakeMountedAsset(idA, duct::resource::asset_kind_ids::kMesh, 0, 100, "/test/mesh_a"));
    mountResult.assets.push_back(MakeMountedAsset(
        idB, duct::resource::asset_kind_ids::kBaseColorTexture, 0, 200, "/test/tex_b"));

    auto result = BuildLoadPlan(mountResult);
    ASSERT_TRUE(result.IsOk());
    auto& plan = result.Unwrap();
    EXPECT_TRUE(plan.nodes.size() == 2);
    EXPECT_TRUE(plan.batches.size() == 1);
    EXPECT_TRUE(plan.batches[0].nodeIndices.size() == 2);
    EXPECT_TRUE(plan.batches[0].nodeIndices[0] == 0);
    EXPECT_TRUE(plan.batches[0].nodeIndices[1] == 1);
}

TEST(LoadPlan, LinearChain) {
    ManifestMountResult mountResult;
    auto texId = MakeTestAssetId(1, 0);
    auto matId = MakeTestAssetId(2, 0);
    mountResult.assets.push_back(MakeMountedAsset(
        texId, duct::resource::asset_kind_ids::kBaseColorTexture, 0, 100, "/test/tex"));
    mountResult.assets.push_back(
        MakeMountedAsset(matId, duct::resource::asset_kind_ids::kMaterial, 0, 200, "/test/mat"));
    mountResult.dependencies.push_back(MakeDependency(matId, texId));

    auto result = BuildLoadPlan(mountResult);
    ASSERT_TRUE(result.IsOk());
    auto& plan = result.Unwrap();
    EXPECT_TRUE(plan.nodes.size() == 2);
    EXPECT_TRUE(plan.batches.size() == 2);

    EXPECT_TRUE(plan.batches[0].nodeIndices.size() == 1);
    EXPECT_TRUE(plan.batches[0].nodeIndices[0] == 0);

    EXPECT_TRUE(plan.batches[1].nodeIndices.size() == 1);
    EXPECT_TRUE(plan.batches[1].nodeIndices[0] == 1);

    EXPECT_TRUE(plan.nodes[1].dependsOn.size() == 1);
    EXPECT_TRUE(plan.nodes[1].dependsOn[0] == 0);
    EXPECT_TRUE(plan.nodes[0].dependedBy.size() == 1);
    EXPECT_TRUE(plan.nodes[0].dependedBy[0] == 1);
}

TEST(LoadPlan, DiamondDependency) {
    ManifestMountResult mountResult;
    auto idA = MakeTestAssetId(1, 0);
    auto idB = MakeTestAssetId(2, 0);
    auto idC = MakeTestAssetId(3, 0);
    auto idD = MakeTestAssetId(4, 0);
    mountResult.assets.push_back(MakeMountedAsset(
        idA, duct::resource::asset_kind_ids::kBaseColorTexture, 0, 100, "/test/a"));
    mountResult.assets.push_back(MakeMountedAsset(
        idB, duct::resource::asset_kind_ids::kBaseColorTexture, 1, 100, "/test/b"));
    mountResult.assets.push_back(
        MakeMountedAsset(idC, duct::resource::asset_kind_ids::kMaterial, 0, 200, "/test/c"));
    mountResult.assets.push_back(
        MakeMountedAsset(idD, duct::resource::asset_kind_ids::kMesh, 0, 300, "/test/d"));
    mountResult.dependencies.push_back(MakeDependency(idC, idA));
    mountResult.dependencies.push_back(MakeDependency(idC, idB));
    mountResult.dependencies.push_back(MakeDependency(idD, idC));

    auto result = BuildLoadPlan(mountResult);
    ASSERT_TRUE(result.IsOk());
    auto& plan = result.Unwrap();
    EXPECT_TRUE(plan.nodes.size() == 4);
    EXPECT_TRUE(plan.batches.size() == 3);

    EXPECT_TRUE(plan.batches[0].nodeIndices.size() == 2);
    EXPECT_TRUE(plan.batches[0].nodeIndices[0] == 0);
    EXPECT_TRUE(plan.batches[0].nodeIndices[1] == 1);

    EXPECT_TRUE(plan.batches[1].nodeIndices.size() == 1);
    EXPECT_TRUE(plan.batches[1].nodeIndices[0] == 2);

    EXPECT_TRUE(plan.batches[2].nodeIndices.size() == 1);
    EXPECT_TRUE(plan.batches[2].nodeIndices[0] == 3);
}

TEST(LoadPlan, LargeLayeredDependencyPlan) {
    ManifestMountResult mountResult;

    constexpr std::uint32_t kTextureCount = 512;
    constexpr std::uint32_t kMaterialCount = 256;
    constexpr std::uint32_t kMeshCount = 256;

    for (std::uint32_t i = 0; i < kTextureCount; ++i) {
        mountResult.assets.push_back(MakeMountedAsset(
            MakeTestAssetId(1000, i + 1), duct::resource::asset_kind_ids::kBaseColorTexture, i, 100,
            "/test/tex"));
    }
    for (std::uint32_t i = 0; i < kMaterialCount; ++i) {
        const auto matId = MakeTestAssetId(2000, i + 1);
        mountResult.assets.push_back(MakeMountedAsset(
            matId, duct::resource::asset_kind_ids::kMaterial, i, 200, "/test/mat"));
        mountResult.dependencies.push_back(MakeDependency(matId, MakeTestAssetId(1000, i + 1),
                                                          ManifestDependencyUsage::BaseColor));
    }
    for (std::uint32_t i = 0; i < kMeshCount; ++i) {
        const auto meshId = MakeTestAssetId(3000, i + 1);
        mountResult.assets.push_back(
            MakeMountedAsset(meshId, duct::resource::asset_kind_ids::kMesh, i, 300, "/test/mesh"));
        mountResult.dependencies.push_back(MakeDependency(meshId, MakeTestAssetId(2000, i + 1)));
    }
    mountResult.rootMeshAssetId = MakeTestAssetId(3000, 1);

    auto result = BuildLoadPlan(mountResult);
    ASSERT_TRUE(result.IsOk());
    auto& plan = result.Unwrap();

    EXPECT_TRUE(plan.nodes.size() == 1024);
    EXPECT_TRUE(plan.batches.size() == 3);
    EXPECT_TRUE(plan.batches[0].nodeIndices.size() == kTextureCount);
    EXPECT_TRUE(plan.batches[1].nodeIndices.size() == kMaterialCount);
    EXPECT_TRUE(plan.batches[2].nodeIndices.size() == kMeshCount);
}

TEST(LoadPlan, DanglingFromAssetId) {
    ManifestMountResult mountResult;
    auto idA = MakeTestAssetId(1, 0);
    mountResult.assets.push_back(
        MakeMountedAsset(idA, duct::resource::asset_kind_ids::kMesh, 0, 100, "/test/a"));
    mountResult.dependencies.push_back(MakeDependency(MakeTestAssetId(99, 0), idA));

    auto result = BuildLoadPlan(mountResult);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(LoadPlan, DanglingToAssetId) {
    ManifestMountResult mountResult;
    auto idA = MakeTestAssetId(1, 0);
    mountResult.assets.push_back(
        MakeMountedAsset(idA, duct::resource::asset_kind_ids::kMesh, 0, 100, "/test/a"));
    mountResult.dependencies.push_back(MakeDependency(idA, MakeTestAssetId(99, 0)));

    auto result = BuildLoadPlan(mountResult);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(LoadPlan, DuplicateMountedAsset) {
    ManifestMountResult mountResult;
    auto idA = MakeTestAssetId(1, 0);
    mountResult.assets.push_back(
        MakeMountedAsset(idA, duct::resource::asset_kind_ids::kMesh, 0, 100, "/test/a"));
    mountResult.assets.push_back(MakeMountedAsset(
        idA, duct::resource::asset_kind_ids::kBaseColorTexture, 0, 200, "/test/b"));

    auto result = BuildLoadPlan(mountResult);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(LoadPlan, SelfLoop) {
    ManifestMountResult mountResult;
    auto idA = MakeTestAssetId(1, 0);
    mountResult.assets.push_back(
        MakeMountedAsset(idA, duct::resource::asset_kind_ids::kMesh, 0, 100, "/test/a"));
    mountResult.dependencies.push_back(MakeDependency(idA, idA));

    auto result = BuildLoadPlan(mountResult);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(LoadPlan, Cycle) {
    ManifestMountResult mountResult;
    auto idA = MakeTestAssetId(1, 0);
    auto idB = MakeTestAssetId(2, 0);
    mountResult.assets.push_back(
        MakeMountedAsset(idA, duct::resource::asset_kind_ids::kMesh, 0, 100, "/test/a"));
    mountResult.assets.push_back(
        MakeMountedAsset(idB, duct::resource::asset_kind_ids::kMaterial, 0, 200, "/test/b"));
    mountResult.dependencies.push_back(MakeDependency(idA, idB));
    mountResult.dependencies.push_back(MakeDependency(idB, idA));

    auto result = BuildLoadPlan(mountResult);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}
