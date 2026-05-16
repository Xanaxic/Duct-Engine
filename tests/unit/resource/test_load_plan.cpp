#include "engine/resource/asset_manifest.h"
#include "engine/resource/load_plan.h"

#include <cassert>
#include <cstdint>
#include <vector>

using duct::core::AssetId;
using duct::resource::BuildLoadPlan;
using duct::resource::LoadBatch;
using duct::resource::LoadNode;
using duct::resource::LoadPlan;
using duct::resource::ManifestAssetKind;
using duct::resource::ManifestDependencyUsage;
using duct::resource::ManifestMountedAsset;
using duct::resource::ManifestMountedDependency;
using duct::resource::ManifestMountResult;

static auto MakeTestAssetId(std::uint64_t hi, std::uint64_t lo) -> AssetId {
    return AssetId{hi, lo};
}

static auto MakeMountedAsset(AssetId id, ManifestAssetKind kind, std::uint32_t slot = 0,
                             std::uint64_t typeHash = 1, const char* vfsPath = "/test/asset")
    -> ManifestMountedAsset {
    ManifestMountedAsset asset;
    asset.assetId = id;
    asset.kind = kind;
    asset.slot = slot;
    asset.typeHash = typeHash;
    asset.vfsPath = vfsPath;
    asset.newlyRegistered = true;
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

static void TestEmptyManifest() {
    ManifestMountResult mountResult;
    mountResult.rootMeshAssetId = MakeTestAssetId(100, 0);

    auto result = BuildLoadPlan(mountResult);
    assert(result.IsOk());
    auto& plan = result.Unwrap();
    assert(plan.rootMeshAssetId == MakeTestAssetId(100, 0));
    assert(plan.nodes.empty());
    assert(plan.batches.empty());
}

static void TestSingleAsset() {
    ManifestMountResult mountResult;
    auto id = MakeTestAssetId(1, 0);
    mountResult.assets.push_back(
        MakeMountedAsset(id, ManifestAssetKind::Mesh, 0, 100, "/test/mesh"));

    auto result = BuildLoadPlan(mountResult);
    assert(result.IsOk());
    auto& plan = result.Unwrap();
    assert(plan.nodes.size() == 1);
    assert(plan.batches.size() == 1);
    assert(plan.batches[0].nodeIndices.size() == 1);
    assert(plan.batches[0].nodeIndices[0] == 0);
    assert(plan.nodes[0].request.assetId == id);
    assert(plan.nodes[0].kind == ManifestAssetKind::Mesh);
    assert(plan.nodes[0].slot == 0);
    assert(plan.nodes[0].vfsPath == "/test/mesh");
    assert(plan.nodes[0].dependsOn.empty());
    assert(plan.nodes[0].dependedBy.empty());
}

static void TestTwoIndependentAssets() {
    ManifestMountResult mountResult;
    auto idA = MakeTestAssetId(1, 0);
    auto idB = MakeTestAssetId(2, 0);
    mountResult.assets.push_back(
        MakeMountedAsset(idA, ManifestAssetKind::Mesh, 0, 100, "/test/mesh_a"));
    mountResult.assets.push_back(
        MakeMountedAsset(idB, ManifestAssetKind::AlbedoTexture, 0, 200, "/test/tex_b"));

    auto result = BuildLoadPlan(mountResult);
    assert(result.IsOk());
    auto& plan = result.Unwrap();
    assert(plan.nodes.size() == 2);
    assert(plan.batches.size() == 1);
    assert(plan.batches[0].nodeIndices.size() == 2);
    assert(plan.batches[0].nodeIndices[0] == 0);
    assert(plan.batches[0].nodeIndices[1] == 1);
}

static void TestLinearChain() {
    ManifestMountResult mountResult;
    auto texId = MakeTestAssetId(1, 0);
    auto matId = MakeTestAssetId(2, 0);
    mountResult.assets.push_back(
        MakeMountedAsset(texId, ManifestAssetKind::AlbedoTexture, 0, 100, "/test/tex"));
    mountResult.assets.push_back(
        MakeMountedAsset(matId, ManifestAssetKind::Material, 0, 200, "/test/mat"));
    mountResult.dependencies.push_back(MakeDependency(matId, texId));

    auto result = BuildLoadPlan(mountResult);
    assert(result.IsOk());
    auto& plan = result.Unwrap();
    assert(plan.nodes.size() == 2);
    assert(plan.batches.size() == 2);

    assert(plan.batches[0].nodeIndices.size() == 1);
    assert(plan.batches[0].nodeIndices[0] == 0);

    assert(plan.batches[1].nodeIndices.size() == 1);
    assert(plan.batches[1].nodeIndices[0] == 1);

    assert(plan.nodes[1].dependsOn.size() == 1);
    assert(plan.nodes[1].dependsOn[0] == 0);
    assert(plan.nodes[0].dependedBy.size() == 1);
    assert(plan.nodes[0].dependedBy[0] == 1);
}

static void TestDiamondDependency() {
    ManifestMountResult mountResult;
    auto idA = MakeTestAssetId(1, 0);
    auto idB = MakeTestAssetId(2, 0);
    auto idC = MakeTestAssetId(3, 0);
    auto idD = MakeTestAssetId(4, 0);
    mountResult.assets.push_back(
        MakeMountedAsset(idA, ManifestAssetKind::AlbedoTexture, 0, 100, "/test/a"));
    mountResult.assets.push_back(
        MakeMountedAsset(idB, ManifestAssetKind::AlbedoTexture, 1, 100, "/test/b"));
    mountResult.assets.push_back(
        MakeMountedAsset(idC, ManifestAssetKind::Material, 0, 200, "/test/c"));
    mountResult.assets.push_back(
        MakeMountedAsset(idD, ManifestAssetKind::Mesh, 0, 300, "/test/d"));
    mountResult.dependencies.push_back(MakeDependency(idC, idA));
    mountResult.dependencies.push_back(MakeDependency(idC, idB));
    mountResult.dependencies.push_back(MakeDependency(idD, idC));

    auto result = BuildLoadPlan(mountResult);
    assert(result.IsOk());
    auto& plan = result.Unwrap();
    assert(plan.nodes.size() == 4);
    assert(plan.batches.size() == 3);

    assert(plan.batches[0].nodeIndices.size() == 2);
    assert(plan.batches[0].nodeIndices[0] == 0);
    assert(plan.batches[0].nodeIndices[1] == 1);

    assert(plan.batches[1].nodeIndices.size() == 1);
    assert(plan.batches[1].nodeIndices[0] == 2);

    assert(plan.batches[2].nodeIndices.size() == 1);
    assert(plan.batches[2].nodeIndices[0] == 3);
}

static void TestLargeLayeredDependencyPlan() {
    ManifestMountResult mountResult;

    constexpr std::uint32_t kTextureCount = 512;
    constexpr std::uint32_t kMaterialCount = 256;
    constexpr std::uint32_t kMeshCount = 256;

    for (std::uint32_t i = 0; i < kTextureCount; ++i) {
        mountResult.assets.push_back(MakeMountedAsset(MakeTestAssetId(1000, i + 1),
                                                      ManifestAssetKind::AlbedoTexture, i, 100,
                                                      "/test/tex"));
    }
    for (std::uint32_t i = 0; i < kMaterialCount; ++i) {
        const auto matId = MakeTestAssetId(2000, i + 1);
        mountResult.assets.push_back(
            MakeMountedAsset(matId, ManifestAssetKind::Material, i, 200, "/test/mat"));
        mountResult.dependencies.push_back(
            MakeDependency(matId, MakeTestAssetId(1000, i + 1), ManifestDependencyUsage::Albedo));
    }
    for (std::uint32_t i = 0; i < kMeshCount; ++i) {
        const auto meshId = MakeTestAssetId(3000, i + 1);
        mountResult.assets.push_back(
            MakeMountedAsset(meshId, ManifestAssetKind::Mesh, i, 300, "/test/mesh"));
        mountResult.dependencies.push_back(MakeDependency(meshId, MakeTestAssetId(2000, i + 1)));
    }
    mountResult.rootMeshAssetId = MakeTestAssetId(3000, 1);

    auto result = BuildLoadPlan(mountResult);
    assert(result.IsOk());
    auto& plan = result.Unwrap();

    assert(plan.nodes.size() == 1024);
    assert(plan.batches.size() == 3);
    assert(plan.batches[0].nodeIndices.size() == kTextureCount);
    assert(plan.batches[1].nodeIndices.size() == kMaterialCount);
    assert(plan.batches[2].nodeIndices.size() == kMeshCount);
}

static void TestDanglingFromAssetId() {
    ManifestMountResult mountResult;
    auto idA = MakeTestAssetId(1, 0);
    mountResult.assets.push_back(
        MakeMountedAsset(idA, ManifestAssetKind::Mesh, 0, 100, "/test/a"));
    mountResult.dependencies.push_back(
        MakeDependency(MakeTestAssetId(99, 0), idA));

    auto result = BuildLoadPlan(mountResult);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestDanglingToAssetId() {
    ManifestMountResult mountResult;
    auto idA = MakeTestAssetId(1, 0);
    mountResult.assets.push_back(
        MakeMountedAsset(idA, ManifestAssetKind::Mesh, 0, 100, "/test/a"));
    mountResult.dependencies.push_back(
        MakeDependency(idA, MakeTestAssetId(99, 0)));

    auto result = BuildLoadPlan(mountResult);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestDuplicateMountedAsset() {
    ManifestMountResult mountResult;
    auto idA = MakeTestAssetId(1, 0);
    mountResult.assets.push_back(
        MakeMountedAsset(idA, ManifestAssetKind::Mesh, 0, 100, "/test/a"));
    mountResult.assets.push_back(
        MakeMountedAsset(idA, ManifestAssetKind::AlbedoTexture, 0, 200, "/test/b"));

    auto result = BuildLoadPlan(mountResult);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestSelfLoop() {
    ManifestMountResult mountResult;
    auto idA = MakeTestAssetId(1, 0);
    mountResult.assets.push_back(
        MakeMountedAsset(idA, ManifestAssetKind::Mesh, 0, 100, "/test/a"));
    mountResult.dependencies.push_back(MakeDependency(idA, idA));

    auto result = BuildLoadPlan(mountResult);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestCycle() {
    ManifestMountResult mountResult;
    auto idA = MakeTestAssetId(1, 0);
    auto idB = MakeTestAssetId(2, 0);
    mountResult.assets.push_back(
        MakeMountedAsset(idA, ManifestAssetKind::Mesh, 0, 100, "/test/a"));
    mountResult.assets.push_back(
        MakeMountedAsset(idB, ManifestAssetKind::Material, 0, 200, "/test/b"));
    mountResult.dependencies.push_back(MakeDependency(idA, idB));
    mountResult.dependencies.push_back(MakeDependency(idB, idA));

    auto result = BuildLoadPlan(mountResult);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

int main() {
    TestEmptyManifest();
    TestSingleAsset();
    TestTwoIndependentAssets();
    TestLinearChain();
    TestDiamondDependency();
    TestLargeLayeredDependencyPlan();
    TestDanglingFromAssetId();
    TestDanglingToAssetId();
    TestDuplicateMountedAsset();
    TestSelfLoop();
    TestCycle();
    return 0;
}
