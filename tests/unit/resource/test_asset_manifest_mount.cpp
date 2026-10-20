#include "engine/core/identity/artifact_id.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <string>
#include <string_view>
#include <utility>

using duct::core::AssetId;
using duct::resource::AssetManifest;
using duct::resource::AssetRegistry;

using duct::resource::ManifestDependency;
using duct::resource::ManifestDependencyUsage;
using duct::resource::ManifestEntry;
using duct::resource::ManifestMountDesc;
using duct::resource::ManifestMountResult;

static auto MakeTestAssetId(std::uint64_t hi, std::uint64_t lo) -> AssetId {
    return AssetId{hi, lo};
}

static auto MakeTestArtifactId(std::uint64_t hi, std::uint64_t lo) -> duct::core::ArtifactId {
    return duct::core::ArtifactId{hi, lo};
}

static auto MakeMeshEntry(AssetId id, std::uint32_t slot) -> ManifestEntry {
    ManifestEntry entry;
    entry.assetId = id;
    entry.artifactId = MakeTestArtifactId(0x3000000000000000ULL, slot + 1ULL);
    entry.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    entry.path = "model" + std::to_string(slot) + ".ductmesh";
    entry.kind = duct::resource::asset_kind_ids::kMesh;
    entry.slot = slot;
    return entry;
}

static auto MakeTextureEntry(AssetId id, std::uint32_t slot) -> ManifestEntry {
    ManifestEntry entry;
    entry.assetId = id;
    entry.artifactId = MakeTestArtifactId(0x3000000000000001ULL, slot + 1ULL);
    entry.typeName =
        std::string(duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
    entry.path = "model_" + std::to_string(slot) + ".ducttex";
    entry.kind = duct::resource::asset_kind_ids::kBaseColorTexture;
    entry.slot = slot;
    return entry;
}

static auto MakeMaterialEntry(AssetId id, std::uint32_t slot) -> ManifestEntry {
    ManifestEntry entry;
    entry.assetId = id;
    entry.artifactId = MakeTestArtifactId(0x3000000000000002ULL, slot + 1ULL);
    entry.typeName =
        std::string(duct::resource::Traits<duct::resource::MaterialResource>::GetTypeName());
    entry.path = "model_" + std::to_string(slot) + ".ductmat";
    entry.kind = duct::resource::asset_kind_ids::kMaterial;
    entry.slot = slot;
    return entry;
}

static auto BuildMeshTexMatManifest(AssetId meshId, AssetId texId, AssetId matId,
                                    bool withRoot = true, bool withDep = true) -> AssetManifest {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = withRoot ? meshId : AssetId::Null();
    manifest.assets.push_back(MakeMeshEntry(meshId, 0));
    manifest.assets.push_back(MakeTextureEntry(texId, 0));
    manifest.assets.push_back(MakeMaterialEntry(matId, 0));
    if (withDep) {
        ManifestDependency dep;
        dep.fromAssetId = matId;
        dep.toAssetId = texId;
        dep.usage = ManifestDependencyUsage::BaseColor;
        manifest.dependencies.push_back(dep);
    }
    return manifest;
}

// MU1: Basic mount — valid manifest with mesh+texture+material
TEST(AssetManifestMount, BasicMount) {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);
    auto manifest = BuildMeshTexMatManifest(meshId, texId, matId);

    AssetRegistry registry;
    ManifestMountDesc desc;
    desc.virtualRoot = "/models";
    desc.allowIdempotent = true;

    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    ASSERT_TRUE(result.IsOk());
    auto mountResult = std::move(result).Unwrap();

    EXPECT_TRUE(mountResult.registeredCount == 3);
    EXPECT_TRUE(mountResult.alreadyPresentCount == 0);
    EXPECT_TRUE(mountResult.rootMeshAssetId == meshId);
    EXPECT_TRUE(mountResult.assets.size() == 3);
    EXPECT_TRUE(mountResult.dependencies.size() == 1);
    EXPECT_TRUE(registry.GetEntryCount() == 3);
}

// MU2: Idempotent re-mount — first mount N registered, second mount same args
TEST(AssetManifestMount, IdempotentRemount) {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);
    auto manifest = BuildMeshTexMatManifest(meshId, texId, matId);

    AssetRegistry registry;
    ManifestMountDesc desc;
    desc.virtualRoot = "/models";
    desc.allowIdempotent = true;

    auto result1 = duct::resource::MountAssetManifest(manifest, registry, desc);
    ASSERT_TRUE(result1.IsOk());
    auto mount1 = std::move(result1).Unwrap();
    EXPECT_TRUE(mount1.registeredCount == 3);
    EXPECT_TRUE(mount1.alreadyPresentCount == 0);

    auto result2 = duct::resource::MountAssetManifest(manifest, registry, desc);
    ASSERT_TRUE(result2.IsOk());
    auto mount2 = std::move(result2).Unwrap();
    EXPECT_TRUE(mount2.registeredCount == 0);
    EXPECT_TRUE(mount2.alreadyPresentCount == 3);
    EXPECT_TRUE(registry.GetEntryCount() == 3);
}

// MU3: Idempotent with allowIdempotent=false — first mount N, second mount with
// allowIdempotent=false
TEST(AssetManifestMount, AllowIdempotentFalseRejection) {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);
    auto manifest = BuildMeshTexMatManifest(meshId, texId, matId);

    AssetRegistry registry;
    ManifestMountDesc desc;
    desc.virtualRoot = "/models";
    desc.allowIdempotent = true;

    auto result1 = duct::resource::MountAssetManifest(manifest, registry, desc);
    ASSERT_TRUE(result1.IsOk());
    auto mount1 = std::move(result1).Unwrap();
    EXPECT_TRUE(mount1.registeredCount == 3);

    desc.allowIdempotent = false;
    auto result2 = duct::resource::MountAssetManifest(manifest, registry, desc);
    ASSERT_TRUE(result2.IsErr());
    EXPECT_TRUE(result2.GetError().Code() == duct::ErrorCode::AlreadyExists);
}

// MU4: Conflict different path — register AssetId with path /a/model.ductmesh, try mount same
// AssetId with path /b/model.ductmesh
TEST(AssetManifestMount, ConflictDifferentPath) {
    auto meshId = MakeTestAssetId(1, 1);

    // Register manually with one path
    AssetRegistry registry;
    auto regResult =
        registry.RegisterAsset(meshId, "/a/model.ductmesh",
                               duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    // Build manifest that would map to a different path
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = meshId;
    manifest.assets.push_back(MakeMeshEntry(meshId, 0));

    ManifestMountDesc desc;
    desc.virtualRoot = "/b";
    desc.allowIdempotent = true;

    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::AlreadyExists);
}

TEST(AssetManifestMount, RebindReplacesChangedPathForSameIdentity) {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);
    auto manifest = BuildMeshTexMatManifest(meshId, texId, matId);
    AssetRegistry registry;
    ManifestMountDesc first;
    first.virtualRoot = "/models";
    ASSERT_TRUE(duct::resource::MountAssetManifest(manifest, registry, first).IsOk());

    ManifestMountDesc rebound;
    rebound.virtualRoot = "/rebounds";
    rebound.rebindChangedPaths = true;
    auto result = duct::resource::MountAssetManifest(manifest, registry, rebound);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto mounted = std::move(result).Unwrap();
    EXPECT_EQ(mounted.reboundCount, mounted.assets.size());
    EXPECT_EQ(mounted.registeredCount, 0U);
    for (const auto& asset : mounted.assets) {
        EXPECT_EQ(asset.action, duct::resource::ManifestMountAction::Rebound);
        EXPECT_EQ(registry.GetPath(asset.assetId).Unwrap(), asset.vfsPath);
    }
    EXPECT_TRUE(registry.GetAssetIdForPath("/models/model0.ductmesh").IsErr());
    EXPECT_EQ(registry.GetAssetIdForPath("/models/model0.ductmesh").GetError().Code(),
              duct::ErrorCode::AssetNotFound);
    EXPECT_EQ(registry.GetPath(meshId).Unwrap(), "/rebounds/model0.ductmesh");
}

TEST(AssetManifestMount, RebindRejectsTypeChange) {
    auto assetId = MakeTestAssetId(1, 1);
    AssetRegistry registry;
    ASSERT_TRUE(
        registry
            .RegisterAsset(assetId, "/old/model0.ductmesh",
                           duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash())
            .IsOk());
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.assets.push_back(MakeMaterialEntry(assetId, 0));
    ManifestMountDesc desc;
    desc.virtualRoot = "/other";
    desc.rebindChangedPaths = true;
    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_EQ(registry.GetPath(assetId).Unwrap(), "/old/model0.ductmesh");
}

TEST(AssetManifestMount, RebindRejectsPathOwnedByAnotherAsset) {
    auto assetId = MakeTestAssetId(1, 1);
    auto otherId = MakeTestAssetId(9, 9);
    AssetRegistry registry;
    ASSERT_TRUE(
        registry
            .RegisterAsset(assetId, "/old/model0.ductmesh",
                           duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash())
            .IsOk());
    ASSERT_TRUE(
        registry
            .RegisterAsset(otherId, "/taken/model0.ductmesh",
                           duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash())
            .IsOk());
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = assetId;
    manifest.assets.push_back(MakeMeshEntry(assetId, 0));
    ManifestMountDesc desc;
    desc.virtualRoot = "/taken";
    desc.rebindChangedPaths = true;
    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_EQ(registry.GetPath(assetId).Unwrap(), "/old/model0.ductmesh");
    EXPECT_EQ(registry.GetPath(otherId).Unwrap(), "/taken/model0.ductmesh");
}

// MU5: Conflict different typeHash — register with MeshResource typeHash, try mount with
// MaterialResource typeHash
TEST(AssetManifestMount, ConflictDifferentTypeHash) {
    auto assetId = MakeTestAssetId(1, 1);

    // Register manually with MeshResource typeHash
    AssetRegistry registry;
    auto regResult =
        registry.RegisterAsset(assetId, "/a/model.ductmesh",
                               duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    // Build manifest using MaterialResource typeHash for the same AssetId
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = AssetId::Null();
    manifest.assets.push_back(MakeMaterialEntry(assetId, 0));

    ManifestMountDesc desc;
    desc.virtualRoot = "/a";
    desc.allowIdempotent = true;

    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::AlreadyExists);
}

// MU6: Empty virtualRoot rejected
TEST(AssetManifestMount, EmptyVirtualRootRejected) {
    auto meshId = MakeTestAssetId(1, 1);
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = meshId;
    manifest.assets.push_back(MakeMeshEntry(meshId, 0));

    AssetRegistry registry;
    ManifestMountDesc desc;
    desc.virtualRoot = "";
    desc.allowIdempotent = true;

    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidPath);
}

// MU7: Invalid virtualRoots rejected
TEST(AssetManifestMount, InvalidVirtualRootsRejected) {
    auto meshId = MakeTestAssetId(1, 1);
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = meshId;
    manifest.assets.push_back(MakeMeshEntry(meshId, 0));

    AssetRegistry registry;
    std::string_view invalidRoots[] = {
        "no-leading-slash",
        "/has/../traversal",
        "/has\\backslash",
        "/has//empty",
    };

    for (auto root : invalidRoots) {
        ManifestMountDesc desc;
        desc.virtualRoot = std::string(root);
        desc.allowIdempotent = true;
        auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidPath);
    }
}

// MU8: Result contains mounted asset summary
TEST(AssetManifestMount, ResultContainsMountedAssetSummary) {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);
    auto manifest = BuildMeshTexMatManifest(meshId, texId, matId);

    AssetRegistry registry;
    ManifestMountDesc desc;
    desc.virtualRoot = "/models";
    desc.allowIdempotent = true;

    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    ASSERT_TRUE(result.IsOk());
    auto mountResult = std::move(result).Unwrap();

    EXPECT_TRUE(mountResult.assets.size() == 3);
    EXPECT_TRUE(mountResult.registeredCount == 3);

    for (const auto& asset : mountResult.assets) {
        EXPECT_TRUE(asset.action == duct::resource::ManifestMountAction::Registered);
        EXPECT_TRUE(!asset.assetId.IsNull());
        EXPECT_TRUE(asset.kind != duct::resource::AssetKindId{});
        EXPECT_TRUE(!asset.vfsPath.empty());
    }

    // Verify specific entries
    bool foundMesh = false;
    bool foundTex = false;
    bool foundMat = false;
    for (const auto& asset : mountResult.assets) {
        if (asset.assetId == meshId) {
            foundMesh = true;
            EXPECT_TRUE(asset.kind == duct::resource::asset_kind_ids::kMesh);
            EXPECT_TRUE(asset.slot == 0);
            EXPECT_TRUE(asset.vfsPath == "/models/model0.ductmesh");
        }
        if (asset.assetId == texId) {
            foundTex = true;
            EXPECT_TRUE(asset.kind == duct::resource::asset_kind_ids::kBaseColorTexture);
            EXPECT_TRUE(asset.slot == 0);
            EXPECT_TRUE(asset.vfsPath == "/models/model_0.ducttex");
        }
        if (asset.assetId == matId) {
            foundMat = true;
            EXPECT_TRUE(asset.kind == duct::resource::asset_kind_ids::kMaterial);
            EXPECT_TRUE(asset.slot == 0);
            EXPECT_TRUE(asset.vfsPath == "/models/model_0.ductmat");
        }
    }
    EXPECT_TRUE(foundMesh);
    EXPECT_TRUE(foundTex);
    EXPECT_TRUE(foundMat);
}

// MU9: Manifest with only mesh, no deps
TEST(AssetManifestMount, MeshOnlyNoDeps) {
    auto meshId = MakeTestAssetId(1, 1);
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = meshId;
    manifest.assets.push_back(MakeMeshEntry(meshId, 0));

    AssetRegistry registry;
    ManifestMountDesc desc;
    desc.virtualRoot = "/models";
    desc.allowIdempotent = true;

    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    ASSERT_TRUE(result.IsOk());
    auto mountResult = std::move(result).Unwrap();

    EXPECT_TRUE(mountResult.registeredCount == 1);
    EXPECT_TRUE(mountResult.alreadyPresentCount == 0);
    EXPECT_TRUE(mountResult.assets.size() == 1);
    EXPECT_TRUE(mountResult.dependencies.empty());
    EXPECT_TRUE(registry.GetEntryCount() == 1);
}

// MU10: Invalid manifest propagated — manifest with version=99
TEST(AssetManifestMount, InvalidManifestPropagated) {
    auto meshId = MakeTestAssetId(1, 1);
    AssetManifest manifest;
    manifest.manifestVersion = 99; // invalid
    manifest.rootMeshAssetId = meshId;
    manifest.assets.push_back(MakeMeshEntry(meshId, 0));

    AssetRegistry registry;
    ManifestMountDesc desc;
    desc.virtualRoot = "/models";
    desc.allowIdempotent = true;

    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// MU11: virtualRoot "/" accepted
TEST(AssetManifestMount, VirtualRootSlashAccepted) {
    auto meshId = MakeTestAssetId(1, 1);
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = meshId;
    manifest.assets.push_back(MakeMeshEntry(meshId, 0));

    AssetRegistry registry;
    ManifestMountDesc desc;
    desc.virtualRoot = "/";
    desc.allowIdempotent = true;

    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    ASSERT_TRUE(result.IsOk());
    auto mountResult = std::move(result).Unwrap();

    EXPECT_TRUE(mountResult.registeredCount == 1);
    EXPECT_TRUE(registry.GetEntryCount() == 1);
    EXPECT_TRUE(registry.IsRegistered(meshId));

    auto pathResult = registry.GetPath(meshId);
    ASSERT_TRUE(pathResult.IsOk());
    EXPECT_TRUE(std::move(pathResult).Unwrap() == "/model0.ductmesh");
}

// MU12: virtualRoot with trailing slash rejected (except "/" itself)
TEST(AssetManifestMount, TrailingSlashVirtualRootRejected) {
    auto meshId = MakeTestAssetId(1, 1);
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = meshId;
    manifest.assets.push_back(MakeMeshEntry(meshId, 0));

    AssetRegistry registry;
    ManifestMountDesc desc;
    desc.virtualRoot = "/models/";
    desc.allowIdempotent = true;

    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidPath);
}

// MU13: Two distinct manifests in same registry
TEST(AssetManifestMount, TwoDistinctManifestsSameRegistry) {
    auto meshIdA = MakeTestAssetId(1, 1);
    auto texIdA = MakeTestAssetId(2, 2);
    auto matIdA = MakeTestAssetId(3, 3);
    auto manifestA = BuildMeshTexMatManifest(meshIdA, texIdA, matIdA);

    auto meshIdB = MakeTestAssetId(4, 4);
    auto texIdB = MakeTestAssetId(5, 5);
    auto matIdB = MakeTestAssetId(6, 6);
    auto manifestB = BuildMeshTexMatManifest(meshIdB, texIdB, matIdB);

    AssetRegistry registry;

    ManifestMountDesc descA;
    descA.virtualRoot = "/models/a";
    descA.allowIdempotent = true;

    auto resultA = duct::resource::MountAssetManifest(manifestA, registry, descA);
    ASSERT_TRUE(resultA.IsOk());
    auto mountA = std::move(resultA).Unwrap();
    EXPECT_TRUE(mountA.registeredCount == 3);

    ManifestMountDesc descB;
    descB.virtualRoot = "/models/b";
    descB.allowIdempotent = true;

    auto resultB = duct::resource::MountAssetManifest(manifestB, registry, descB);
    ASSERT_TRUE(resultB.IsOk());
    auto mountB = std::move(resultB).Unwrap();
    EXPECT_TRUE(mountB.registeredCount == 3);

    EXPECT_TRUE(registry.GetEntryCount() == 6);
}

// MU14: Same AssetId different virtualRoot rejected
TEST(AssetManifestMount, SameAssetIdDifferentVirtualRootRejected) {
    auto meshId = MakeTestAssetId(1, 1);
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = meshId;
    manifest.assets.push_back(MakeMeshEntry(meshId, 0));

    AssetRegistry registry;

    ManifestMountDesc descA;
    descA.virtualRoot = "/a";
    descA.allowIdempotent = true;

    auto resultA = duct::resource::MountAssetManifest(manifest, registry, descA);
    EXPECT_TRUE(resultA.IsOk());

    ManifestMountDesc descB;
    descB.virtualRoot = "/b";
    descB.allowIdempotent = true;

    auto resultB = duct::resource::MountAssetManifest(manifest, registry, descB);
    ASSERT_TRUE(resultB.IsErr());
    EXPECT_TRUE(resultB.GetError().Code() == duct::ErrorCode::AlreadyExists);
}

// MU15: Max-value AssetId
TEST(AssetManifestMount, MaxValueAssetId) {
    auto meshId = MakeTestAssetId(0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL);
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = meshId;
    manifest.assets.push_back(MakeMeshEntry(meshId, 0));

    AssetRegistry registry;
    ManifestMountDesc desc;
    desc.virtualRoot = "/models";
    desc.allowIdempotent = true;

    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    ASSERT_TRUE(result.IsOk());
    auto mountResult = std::move(result).Unwrap();
    EXPECT_TRUE(mountResult.registeredCount == 1);
    EXPECT_TRUE(registry.IsRegistered(meshId));
}

// MU16: Different AssetId cannot alias an already registered VFS path
TEST(AssetManifestMount, DifferentAssetIdSamePathRejected) {
    auto existingMeshId = MakeTestAssetId(1, 1);
    auto newMeshId = MakeTestAssetId(2, 2);

    AssetRegistry registry;
    auto regResult =
        registry.RegisterAsset(existingMeshId, "/models/model0.ductmesh",
                               duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = newMeshId;
    manifest.assets.push_back(MakeMeshEntry(newMeshId, 0));

    ManifestMountDesc desc;
    desc.virtualRoot = "/models";
    desc.allowIdempotent = true;

    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::AlreadyExists);
    EXPECT_TRUE(registry.GetEntryCount() == 1);
}

// MU17: Result contains dependency edges
TEST(AssetManifestMount, ResultContainsDependencyEdges) {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);
    auto manifest = BuildMeshTexMatManifest(meshId, texId, matId, true, true);

    AssetRegistry registry;
    ManifestMountDesc desc;
    desc.virtualRoot = "/models";
    desc.allowIdempotent = true;

    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    ASSERT_TRUE(result.IsOk());
    auto mountResult = std::move(result).Unwrap();

    EXPECT_TRUE(mountResult.dependencies.size() == 1);
    EXPECT_TRUE(mountResult.dependencies[0].fromAssetId == matId);
    EXPECT_TRUE(mountResult.dependencies[0].toAssetId == texId);
    EXPECT_TRUE(mountResult.dependencies[0].usage == ManifestDependencyUsage::BaseColor);
}

TEST(AssetManifestMount, IndependentSourceSlotsPreflightTogetherBeforeAnyRebind) {
    const AssetId first{0x321, 1}, second{0x321, 2};
    std::array<AssetManifest, 2> manifests;
    manifests[0].assets.push_back(MakeTextureEntry(first, 0));
    manifests[0].assets[0].path = "first.ducttex";
    manifests[1].assets.push_back(MakeTextureEntry(second, 0));
    manifests[1].assets[0].path = "second.ducttex";
    AssetRegistry registry;
    const auto texture = duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash();
    const auto mesh = duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash();
    ASSERT_TRUE(registry.RegisterAsset(first, "/previous.ducttex", texture).IsOk());
    ASSERT_TRUE(registry.RegisterAsset(second, "/conflict", mesh).IsOk());
    const ManifestMountDesc desc{.virtualRoot = "/project", .rebindChangedPaths = true};
    auto rejected = duct::resource::MountAssetManifests(manifests, registry, desc);
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(registry.GetPath(first).Unwrap(), "/previous.ducttex");
    EXPECT_EQ(registry.GetPath(second).Unwrap(), "/conflict");
    ASSERT_TRUE(registry.Unregister(second).IsOk());
    auto accepted = duct::resource::MountAssetManifests(manifests, registry, desc);
    ASSERT_TRUE(accepted.IsOk()) << accepted.GetError().Message();
    EXPECT_EQ(accepted.Unwrap().reboundCount, 1U);
    EXPECT_EQ(accepted.Unwrap().registeredCount, 1U);
    EXPECT_TRUE(accepted.Unwrap().rootMeshAssetId.IsNull());
    EXPECT_EQ(registry.GetPath(first).Unwrap(), "/project/first.ducttex");
    EXPECT_EQ(registry.GetPath(second).Unwrap(), "/project/second.ducttex");
    EXPECT_EQ(accepted.Unwrap().assets[0].slot, 0U);
    EXPECT_EQ(accepted.Unwrap().assets[1].slot, 0U);
    manifests[1].assets[0] = manifests[0].assets[0];
    EXPECT_TRUE(duct::resource::MountAssetManifests(manifests, registry, desc).IsErr());
}
