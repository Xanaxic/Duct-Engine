#include "engine/resource/asset_manifest.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

using duct::core::AssetId;
using duct::resource::AssetManifest;
using duct::resource::AssetRegistry;
using duct::resource::ManifestAssetKind;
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
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    entry.path = "model" + std::to_string(slot) + ".ductmesh";
    entry.kind = ManifestAssetKind::Mesh;
    entry.slot = slot;
    return entry;
}

static auto MakeTextureEntry(AssetId id, std::uint32_t slot) -> ManifestEntry {
    ManifestEntry entry;
    entry.assetId = id;
    entry.artifactId = MakeTestArtifactId(0x3000000000000001ULL, slot + 1ULL);
    entry.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
    entry.path = "model_" + std::to_string(slot) + ".ducttexture";
    entry.kind = ManifestAssetKind::AlbedoTexture;
    entry.slot = slot;
    return entry;
}

static auto MakeMaterialEntry(AssetId id, std::uint32_t slot) -> ManifestEntry {
    ManifestEntry entry;
    entry.assetId = id;
    entry.artifactId = MakeTestArtifactId(0x3000000000000002ULL, slot + 1ULL);
    entry.typeName = std::string(
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName());
    entry.path = "model_" + std::to_string(slot) + ".ductmaterial";
    entry.kind = ManifestAssetKind::Material;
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
        dep.usage = ManifestDependencyUsage::Albedo;
        manifest.dependencies.push_back(dep);
    }
    return manifest;
}

// MU1: Basic mount — valid manifest with mesh+texture+material
static void TestBasicMount() {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);
    auto manifest = BuildMeshTexMatManifest(meshId, texId, matId);

    AssetRegistry registry;
    ManifestMountDesc desc;
    desc.virtualRoot = "/models";
    desc.allowIdempotent = true;

    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    assert(result.IsOk());
    auto mountResult = std::move(result).Unwrap();

    assert(mountResult.registeredCount == 3);
    assert(mountResult.alreadyPresentCount == 0);
    assert(mountResult.rootMeshAssetId == meshId);
    assert(mountResult.assets.size() == 3);
    assert(mountResult.dependencies.size() == 1);
    assert(registry.GetEntryCount() == 3);
}

// MU2: Idempotent re-mount — first mount N registered, second mount same args
static void TestIdempotentRemount() {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);
    auto manifest = BuildMeshTexMatManifest(meshId, texId, matId);

    AssetRegistry registry;
    ManifestMountDesc desc;
    desc.virtualRoot = "/models";
    desc.allowIdempotent = true;

    auto result1 = duct::resource::MountAssetManifest(manifest, registry, desc);
    assert(result1.IsOk());
    auto mount1 = std::move(result1).Unwrap();
    assert(mount1.registeredCount == 3);
    assert(mount1.alreadyPresentCount == 0);

    auto result2 = duct::resource::MountAssetManifest(manifest, registry, desc);
    assert(result2.IsOk());
    auto mount2 = std::move(result2).Unwrap();
    assert(mount2.registeredCount == 0);
    assert(mount2.alreadyPresentCount == 3);
    assert(registry.GetEntryCount() == 3);
}

// MU3: Idempotent with allowIdempotent=false — first mount N, second mount with
// allowIdempotent=false
static void TestAllowIdempotentFalseRejection() {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);
    auto manifest = BuildMeshTexMatManifest(meshId, texId, matId);

    AssetRegistry registry;
    ManifestMountDesc desc;
    desc.virtualRoot = "/models";
    desc.allowIdempotent = true;

    auto result1 = duct::resource::MountAssetManifest(manifest, registry, desc);
    assert(result1.IsOk());
    auto mount1 = std::move(result1).Unwrap();
    assert(mount1.registeredCount == 3);

    desc.allowIdempotent = false;
    auto result2 = duct::resource::MountAssetManifest(manifest, registry, desc);
    assert(result2.IsErr());
    assert(result2.GetError() == duct::ErrorCode::AlreadyExists);
}

// MU4: Conflict different path — register AssetId with path /a/model.ductmesh, try mount same
// AssetId with path /b/model.ductmesh
static void TestConflictDifferentPath() {
    auto meshId = MakeTestAssetId(1, 1);

    // Register manually with one path
    AssetRegistry registry;
    auto regResult = registry.RegisterAsset(
        meshId, "/a/model.ductmesh",
        duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeHash());
    assert(regResult.IsOk());

    // Build manifest that would map to a different path
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = meshId;
    manifest.assets.push_back(MakeMeshEntry(meshId, 0));

    ManifestMountDesc desc;
    desc.virtualRoot = "/b";
    desc.allowIdempotent = true;

    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::AlreadyExists);
}

// MU5: Conflict different typeHash — register with MeshResource typeHash, try mount with
// MaterialResource typeHash
static void TestConflictDifferentTypeHash() {
    auto assetId = MakeTestAssetId(1, 1);

    // Register manually with MeshResource typeHash
    AssetRegistry registry;
    auto regResult = registry.RegisterAsset(
        assetId, "/a/model.ductmesh",
        duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeHash());
    assert(regResult.IsOk());

    // Build manifest using MaterialResource typeHash for the same AssetId
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = AssetId::Null();
    manifest.assets.push_back(MakeMaterialEntry(assetId, 0));

    ManifestMountDesc desc;
    desc.virtualRoot = "/a";
    desc.allowIdempotent = true;

    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::AlreadyExists);
}

// MU6: Empty virtualRoot rejected
static void TestEmptyVirtualRootRejected() {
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
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidPath);
}

// MU7: Invalid virtualRoots rejected
static void TestInvalidVirtualRootsRejected() {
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
        assert(result.IsErr());
        assert(result.GetError() == duct::ErrorCode::InvalidPath);
    }
}

// MU8: Result contains mounted asset summary
static void TestResultContainsMountedAssetSummary() {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);
    auto manifest = BuildMeshTexMatManifest(meshId, texId, matId);

    AssetRegistry registry;
    ManifestMountDesc desc;
    desc.virtualRoot = "/models";
    desc.allowIdempotent = true;

    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    assert(result.IsOk());
    auto mountResult = std::move(result).Unwrap();

    assert(mountResult.assets.size() == 3);
    assert(mountResult.registeredCount == 3);

    for (const auto& asset : mountResult.assets) {
        assert(asset.newlyRegistered);
        assert(!asset.assetId.IsNull());
        assert(asset.kind != ManifestAssetKind::Unknown);
        assert(!asset.vfsPath.empty());
    }

    // Verify specific entries
    bool foundMesh = false;
    bool foundTex = false;
    bool foundMat = false;
    for (const auto& asset : mountResult.assets) {
        if (asset.assetId == meshId) {
            foundMesh = true;
            assert(asset.kind == ManifestAssetKind::Mesh);
            assert(asset.slot == 0);
            assert(asset.vfsPath == "/models/model0.ductmesh");
        }
        if (asset.assetId == texId) {
            foundTex = true;
            assert(asset.kind == ManifestAssetKind::AlbedoTexture);
            assert(asset.slot == 0);
            assert(asset.vfsPath == "/models/model_0.ducttexture");
        }
        if (asset.assetId == matId) {
            foundMat = true;
            assert(asset.kind == ManifestAssetKind::Material);
            assert(asset.slot == 0);
            assert(asset.vfsPath == "/models/model_0.ductmaterial");
        }
    }
    assert(foundMesh);
    assert(foundTex);
    assert(foundMat);
}

// MU9: Manifest with only mesh, no deps
static void TestMeshOnlyNoDeps() {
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
    assert(result.IsOk());
    auto mountResult = std::move(result).Unwrap();

    assert(mountResult.registeredCount == 1);
    assert(mountResult.alreadyPresentCount == 0);
    assert(mountResult.assets.size() == 1);
    assert(mountResult.dependencies.empty());
    assert(registry.GetEntryCount() == 1);
}

// MU10: Invalid manifest propagated — manifest with version=99
static void TestInvalidManifestPropagated() {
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
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// MU11: virtualRoot "/" accepted
static void TestVirtualRootSlashAccepted() {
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
    assert(result.IsOk());
    auto mountResult = std::move(result).Unwrap();

    assert(mountResult.registeredCount == 1);
    assert(registry.GetEntryCount() == 1);
    assert(registry.IsRegistered(meshId));

    auto pathResult = registry.GetPath(meshId);
    assert(pathResult.IsOk());
    assert(std::move(pathResult).Unwrap() == "/model0.ductmesh");
}

// MU12: virtualRoot with trailing slash rejected (except "/" itself)
static void TestTrailingSlashVirtualRootRejected() {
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
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidPath);
}

// MU13: Two distinct manifests in same registry
static void TestTwoDistinctManifestsSameRegistry() {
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
    assert(resultA.IsOk());
    auto mountA = std::move(resultA).Unwrap();
    assert(mountA.registeredCount == 3);

    ManifestMountDesc descB;
    descB.virtualRoot = "/models/b";
    descB.allowIdempotent = true;

    auto resultB = duct::resource::MountAssetManifest(manifestB, registry, descB);
    assert(resultB.IsOk());
    auto mountB = std::move(resultB).Unwrap();
    assert(mountB.registeredCount == 3);

    assert(registry.GetEntryCount() == 6);
}

// MU14: Same AssetId different virtualRoot rejected
static void TestSameAssetIdDifferentVirtualRootRejected() {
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
    assert(resultA.IsOk());

    ManifestMountDesc descB;
    descB.virtualRoot = "/b";
    descB.allowIdempotent = true;

    auto resultB = duct::resource::MountAssetManifest(manifest, registry, descB);
    assert(resultB.IsErr());
    assert(resultB.GetError() == duct::ErrorCode::AlreadyExists);
}

// MU15: Max-value AssetId
static void TestMaxValueAssetId() {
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
    assert(result.IsOk());
    auto mountResult = std::move(result).Unwrap();
    assert(mountResult.registeredCount == 1);
    assert(registry.IsRegistered(meshId));
}

// MU16: Different AssetId cannot alias an already registered VFS path
static void TestDifferentAssetIdSamePathRejected() {
    auto existingMeshId = MakeTestAssetId(1, 1);
    auto newMeshId = MakeTestAssetId(2, 2);

    AssetRegistry registry;
    auto regResult = registry.RegisterAsset(
        existingMeshId, "/models/model0.ductmesh",
        duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeHash());
    assert(regResult.IsOk());

    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = newMeshId;
    manifest.assets.push_back(MakeMeshEntry(newMeshId, 0));

    ManifestMountDesc desc;
    desc.virtualRoot = "/models";
    desc.allowIdempotent = true;

    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::AlreadyExists);
    assert(registry.GetEntryCount() == 1);
}

// MU17: Result contains dependency edges
static void TestResultContainsDependencyEdges() {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);
    auto manifest = BuildMeshTexMatManifest(meshId, texId, matId, true, true);

    AssetRegistry registry;
    ManifestMountDesc desc;
    desc.virtualRoot = "/models";
    desc.allowIdempotent = true;

    auto result = duct::resource::MountAssetManifest(manifest, registry, desc);
    assert(result.IsOk());
    auto mountResult = std::move(result).Unwrap();

    assert(mountResult.dependencies.size() == 1);
    assert(mountResult.dependencies[0].fromAssetId == matId);
    assert(mountResult.dependencies[0].toAssetId == texId);
    assert(mountResult.dependencies[0].usage == ManifestDependencyUsage::Albedo);
}

int main() {
    TestBasicMount();
    TestIdempotentRemount();
    TestAllowIdempotentFalseRejection();
    TestConflictDifferentPath();
    TestConflictDifferentTypeHash();
    TestEmptyVirtualRootRejected();
    TestInvalidVirtualRootsRejected();
    TestResultContainsMountedAssetSummary();
    TestMeshOnlyNoDeps();
    TestInvalidManifestPropagated();
    TestVirtualRootSlashAccepted();
    TestTrailingSlashVirtualRootRejected();
    TestTwoDistinctManifestsSameRegistry();
    TestSameAssetIdDifferentVirtualRootRejected();
    TestMaxValueAssetId();
    TestDifferentAssetIdSamePathRejected();
    TestResultContainsDependencyEdges();
    return 0;
}
