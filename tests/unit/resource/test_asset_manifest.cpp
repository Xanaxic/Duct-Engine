#include "engine/resource/asset_manifest.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <cassert>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

using duct::core::AssetId;
using duct::resource::AssetManifest;
using duct::resource::AssetRegistry;
using duct::resource::ManifestDependency;
using duct::resource::ManifestEntry;

static auto MakeTestAssetId(std::uint64_t hi, std::uint64_t lo) -> AssetId {
    return AssetId{hi, lo};
}

static auto MakeTestArtifactId(std::size_t index) -> duct::core::ArtifactId {
    return duct::core::ArtifactId{0x2000000000000000ULL,
                                  static_cast<std::uint64_t>(index + 1U)};
}

static void AssignMissingArtifactIds(AssetManifest& manifest) {
    for (std::size_t i = 0; i < manifest.assets.size(); ++i) {
        if (manifest.assets[i].artifactId.IsNull()) {
            manifest.assets[i].artifactId = MakeTestArtifactId(i);
        }
    }
}

static auto ValidateTestManifest(AssetManifest& manifest) -> duct::Result<void> {
    AssignMissingArtifactIds(manifest);
    return duct::resource::ValidateAssetManifest(manifest);
}

static auto RegisterTestManifestAssets(AssetManifest& manifest, AssetRegistry& registry,
                                       std::string_view virtualRoot) -> duct::Result<std::size_t> {
    AssignMissingArtifactIds(manifest);
    return duct::resource::RegisterManifestAssets(manifest, registry, virtualRoot);
}

// U1: Valid mesh-only manifest
static void TestValidMeshOnlyManifest() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    assert(result.IsOk());
}

// U2: Valid manifest with dependencies
static void TestValidManifestWithDeps() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    ManifestEntry tex;
    tex.assetId = texId;
    tex.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
    tex.path = "model_0.ducttexture";
    tex.kind = duct::resource::ManifestAssetKind::AlbedoTexture;
    tex.slot = 0;
    manifest.assets.push_back(std::move(tex));

    ManifestEntry mat;
    mat.assetId = matId;
    mat.typeName = std::string(
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName());
    mat.path = "model_0.ductmaterial";
    mat.kind = duct::resource::ManifestAssetKind::Material;
    mat.slot = 0;
    manifest.assets.push_back(std::move(mat));

    ManifestDependency dep;
    dep.fromAssetId = matId;
    dep.toAssetId = texId;
    dep.usage = duct::resource::ManifestDependencyUsage::Albedo;
    manifest.dependencies.push_back(dep);

    auto result = ValidateTestManifest(manifest);
    assert(result.IsOk());
}

// U3: Valid null root
static void TestValidNullRoot() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = AssetId::Null();

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    assert(result.IsOk());
}

// U4: Bad version rejected
static void TestBadVersionRejected() {
    AssetManifest manifest;
    manifest.manifestVersion = 99;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
    assert(std::string(result.GetMessage()).find("Unsupported manifest version") !=
           std::string::npos);
}

// U5: Empty assets rejected
static void TestEmptyAssetsRejected() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = AssetId::Null();
    // assets left empty

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
    assert(std::string(result.GetMessage()).find("at least one asset") != std::string::npos);
}

// U6: Null AssetId rejected
static void TestNullAssetIdRejected() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = AssetId::Null();
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    // Also need a valid mesh entry that rootMeshAssetId references
    ManifestEntry validMesh;
    validMesh.assetId = MakeTestAssetId(1, 1);
    validMesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    validMesh.path = "other.ductmesh";
    validMesh.kind = duct::resource::ManifestAssetKind::Mesh;
    validMesh.slot = 0;
    manifest.assets.push_back(std::move(validMesh));

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// U6b: Manifest v3 entries must carry artifactId.
static void TestMissingArtifactIdRejected() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = duct::resource::ValidateAssetManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
    assert(std::string(result.GetMessage()).find("artifactId") != std::string::npos);
}

// U7: Root must exist
static void TestRootMustExist_ReferencesUnknown() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(99, 99); // Not in assets

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// U8: Root must reference mesh
static void TestRootMustReferenceMesh() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    auto texId = MakeTestAssetId(1, 1);
    manifest.rootMeshAssetId = texId;

    ManifestEntry tex;
    tex.assetId = texId;
    tex.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
    tex.path = "model_0.ducttexture";
    tex.kind = duct::resource::ManifestAssetKind::AlbedoTexture;
    tex.slot = 0;
    manifest.assets.push_back(std::move(tex));

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// U8b: Root mesh AssetId must have correct typeName (kind match is not enough)
static void TestRootMustReferenceMesh_WithWrongTypeName() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    auto meshId = MakeTestAssetId(1, 1);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    // Wrong typeName: MaterialResource, not MeshResource
    mesh.typeName = std::string(
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh; // kind is correct, but typeName is wrong
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// U9: Duplicate AssetId rejected
static void TestDuplicateAssetIdRejected() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(mesh);

    // Duplicate: same AssetId
    ManifestEntry dup;
    dup.assetId = MakeTestAssetId(1, 1);
    dup.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    dup.path = "different.ductmesh";
    dup.kind = duct::resource::ManifestAssetKind::Mesh;
    dup.slot = 1;
    manifest.assets.push_back(std::move(dup));

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// U10: Duplicate path rejected
static void TestDuplicatePathRejected() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry a;
    a.assetId = MakeTestAssetId(1, 1);
    a.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    a.path = "model.ductmesh";
    a.kind = duct::resource::ManifestAssetKind::Mesh;
    a.slot = 0;
    manifest.assets.push_back(std::move(a));

    ManifestEntry b;
    b.assetId = MakeTestAssetId(2, 2);
    b.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
    b.path = "model.ductmesh"; // Same path
    b.kind = duct::resource::ManifestAssetKind::AlbedoTexture;
    b.slot = 0;
    manifest.assets.push_back(std::move(b));

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// U11: Empty typeName rejected
static void TestEmptyTypeNameRejected() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName = "";
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// U12: Empty path rejected
static void TestEmptyPathRejected() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// U13: Absolute path rejected
static void TestAbsolutePathRejected() {
    for (const auto* path : {"/etc/model.ductmesh", "C:/tmp/model.ductmesh"}) {
        AssetManifest manifest;
        manifest.manifestVersion = 3;
        manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

        ManifestEntry mesh;
        mesh.assetId = MakeTestAssetId(1, 1);
        mesh.typeName = std::string(
            duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
        mesh.path = path;
        mesh.kind = duct::resource::ManifestAssetKind::Mesh;
        mesh.slot = 0;
        manifest.assets.push_back(std::move(mesh));

        auto result = ValidateTestManifest(manifest);
        assert(result.IsErr());
        assert(result.GetError() == duct::ErrorCode::InvalidData);
        assert(std::string(result.GetMessage()).find("relative") != std::string::npos);
    }
}

// U14: Path traversal rejected (component check)
static void TestPathTraversalRejected() {
    {
        AssetManifest manifest;
        manifest.manifestVersion = 3;
        manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

        ManifestEntry mesh;
        mesh.assetId = MakeTestAssetId(1, 1);
        mesh.typeName = std::string(
            duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
        mesh.path = "../model.ductmesh";
        mesh.kind = duct::resource::ManifestAssetKind::Mesh;
        mesh.slot = 0;
        manifest.assets.push_back(std::move(mesh));

        auto result = ValidateTestManifest(manifest);
        assert(result.IsErr());
        assert(result.GetError() == duct::ErrorCode::InvalidData);
        assert(std::string(result.GetMessage()).find("traversal") != std::string::npos);
    }
    {
        AssetManifest manifest;
        manifest.manifestVersion = 3;
        manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

        ManifestEntry mesh;
        mesh.assetId = MakeTestAssetId(1, 1);
        mesh.typeName = std::string(
            duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
        mesh.path = "sub/../model.ductmesh";
        mesh.kind = duct::resource::ManifestAssetKind::Mesh;
        mesh.slot = 0;
        manifest.assets.push_back(std::move(mesh));

        auto result = ValidateTestManifest(manifest);
        assert(result.IsErr());
        assert(result.GetError() == duct::ErrorCode::InvalidData);
        assert(std::string(result.GetMessage()).find("traversal") != std::string::npos);
    }
}

// U14b: Path with dots in filename is NOT falsely rejected
static void TestPathWithDotsNotRejected() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model_v2..0.ductmesh"; // Dots in filename, not ".." component
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    assert(result.IsOk());
}

// U15: Backslash in path rejected
static void TestBackslashRejected() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "sub\\model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// U16: Empty path components rejected
static void TestEmptyPathComponentsRejected() {
    {
        AssetManifest manifest;
        manifest.manifestVersion = 3;
        manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

        ManifestEntry mesh;
        mesh.assetId = MakeTestAssetId(1, 1);
        mesh.typeName = std::string(
            duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
        mesh.path = "model//mesh.ductmesh";
        mesh.kind = duct::resource::ManifestAssetKind::Mesh;
        mesh.slot = 0;
        manifest.assets.push_back(std::move(mesh));

        auto result = ValidateTestManifest(manifest);
        assert(result.IsErr());
        assert(result.GetError() == duct::ErrorCode::InvalidData);
    }
    {
        AssetManifest manifest;
        manifest.manifestVersion = 3;
        manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

        ManifestEntry mesh;
        mesh.assetId = MakeTestAssetId(1, 1);
        mesh.typeName = std::string(
            duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
        mesh.path = "model.ductmesh/"; // Trailing slash
        mesh.kind = duct::resource::ManifestAssetKind::Mesh;
        mesh.slot = 0;
        manifest.assets.push_back(std::move(mesh));

        auto result = ValidateTestManifest(manifest);
        assert(result.IsErr());
        assert(result.GetError() == duct::ErrorCode::InvalidData);
    }
}

// U17: Unknown kind rejected
static void TestUnknownKindRejected() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Unknown;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    // Also need a valid mesh for the root
    ManifestEntry validMesh;
    validMesh.assetId = MakeTestAssetId(2, 2);
    validMesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    validMesh.path = "valid.ductmesh";
    validMesh.kind = duct::resource::ManifestAssetKind::Mesh;
    validMesh.slot = 0;
    manifest.assets.push_back(std::move(validMesh));

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// U18: Unknown typeName rejected
static void TestUnknownTypeNameRejected() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName = "duct.resource.UnknownResource";
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// U19: Kind/type mismatch rejected
static void TestKindTypeMismatchRejected() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName = std::string(
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind =
        duct::resource::ManifestAssetKind::Mesh; // Wrong: kind==mesh but typeName==MaterialResource
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// U19b: Duplicate kind/slot rejected
static void TestDuplicateKindSlotRejected() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry a;
    a.assetId = MakeTestAssetId(1, 1);
    a.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
    a.path = "model_0.ducttexture";
    a.kind = duct::resource::ManifestAssetKind::AlbedoTexture;
    a.slot = 0;
    manifest.assets.push_back(std::move(a));

    ManifestEntry b;
    b.assetId = MakeTestAssetId(2, 2);
    b.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
    b.path = "model_0_v2.ducttexture";
    b.kind = duct::resource::ManifestAssetKind::AlbedoTexture;
    b.slot = 0; // Same kind/slot
    manifest.assets.push_back(std::move(b));

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// U20: Dependency fromAssetId not in assets
static void TestDepFromNotInAssets() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    ManifestEntry tex;
    tex.assetId = MakeTestAssetId(2, 2);
    tex.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
    tex.path = "tex.ducttexture";
    tex.kind = duct::resource::ManifestAssetKind::AlbedoTexture;
    tex.slot = 0;
    manifest.assets.push_back(std::move(tex));

    ManifestDependency dep;
    dep.fromAssetId = MakeTestAssetId(99, 99); // Not in assets
    dep.toAssetId = MakeTestAssetId(2, 2);
    dep.usage = duct::resource::ManifestDependencyUsage::Albedo;
    manifest.dependencies.push_back(dep);

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// U21: Dependency toAssetId not in assets
static void TestDepToNotInAssets() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mat;
    mat.assetId = MakeTestAssetId(1, 1);
    mat.typeName = std::string(
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName());
    mat.path = "mat.ductmaterial";
    mat.kind = duct::resource::ManifestAssetKind::Material;
    mat.slot = 0;
    manifest.assets.push_back(std::move(mat));

    ManifestDependency dep;
    dep.fromAssetId = MakeTestAssetId(1, 1);
    dep.toAssetId = MakeTestAssetId(99, 99); // Not in assets
    dep.usage = duct::resource::ManifestDependencyUsage::Albedo;
    manifest.dependencies.push_back(dep);

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// U22: Self-dependency rejected
static void TestSelfDependencyRejected() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mat;
    mat.assetId = MakeTestAssetId(1, 1);
    mat.typeName = std::string(
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName());
    mat.path = "mat.ductmaterial";
    mat.kind = duct::resource::ManifestAssetKind::Material;
    mat.slot = 0;
    manifest.assets.push_back(std::move(mat));

    ManifestDependency dep;
    dep.fromAssetId = MakeTestAssetId(1, 1);
    dep.toAssetId = MakeTestAssetId(1, 1); // Self
    dep.usage = duct::resource::ManifestDependencyUsage::Albedo;
    manifest.dependencies.push_back(dep);

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// U23: Unsupported dependency usage rejected
static void TestUnsupportedUsageRejected() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    auto texId = MakeTestAssetId(2, 2);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    ManifestEntry tex;
    tex.assetId = texId;
    tex.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
    tex.path = "tex.ducttexture";
    tex.kind = duct::resource::ManifestAssetKind::AlbedoTexture;
    tex.slot = 0;
    manifest.assets.push_back(std::move(tex));

    ManifestEntry mat;
    mat.assetId = MakeTestAssetId(3, 3);
    mat.typeName = std::string(
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName());
    mat.path = "mat.ductmaterial";
    mat.kind = duct::resource::ManifestAssetKind::Material;
    mat.slot = 0;
    manifest.assets.push_back(std::move(mat));

    ManifestDependency dep;
    dep.fromAssetId = MakeTestAssetId(3, 3);
    dep.toAssetId = texId;
    dep.usage = duct::resource::ManifestDependencyUsage::Unknown; // Not "albedo"
    manifest.dependencies.push_back(dep);

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);

    manifest.dependencies[0].usage = static_cast<duct::resource::ManifestDependencyUsage>(42);
    auto invalidEnumResult = ValidateTestManifest(manifest);
    assert(invalidEnumResult.IsErr());
    assert(invalidEnumResult.GetError() == duct::ErrorCode::InvalidData);
}

// U24: Invalid dependency shape rejected: mesh -> texture
static void TestInvalidShape_MeshToTex() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(mesh);

    ManifestEntry tex;
    tex.assetId = MakeTestAssetId(2, 2);
    tex.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
    tex.path = "tex.ducttexture";
    tex.kind = duct::resource::ManifestAssetKind::AlbedoTexture;
    tex.slot = 0;
    manifest.assets.push_back(std::move(tex));

    ManifestDependency dep;
    dep.fromAssetId = MakeTestAssetId(1, 1); // from mesh
    dep.toAssetId = MakeTestAssetId(2, 2);   // to texture
    dep.usage = duct::resource::ManifestDependencyUsage::Albedo;
    manifest.dependencies.push_back(dep);

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// U24b: Invalid dependency shape rejected: material -> mesh
static void TestInvalidShape_MatToMesh() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(2, 2);

    ManifestEntry mat;
    mat.assetId = MakeTestAssetId(1, 1);
    mat.typeName = std::string(
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName());
    mat.path = "mat.ductmaterial";
    mat.kind = duct::resource::ManifestAssetKind::Material;
    mat.slot = 0;
    manifest.assets.push_back(std::move(mat));

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(2, 2);
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    ManifestDependency dep;
    dep.fromAssetId = MakeTestAssetId(1, 1); // from material
    dep.toAssetId = MakeTestAssetId(2, 2);   // to mesh
    dep.usage = duct::resource::ManifestDependencyUsage::Albedo;
    manifest.dependencies.push_back(dep);

    auto result = ValidateTestManifest(manifest);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// U25: RegisterManifestAssets populates registry under VFS root
static void TestRegisterPopulatesRegistry() {
    AssetRegistry registry;
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    ManifestEntry tex;
    tex.assetId = texId;
    tex.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
    tex.path = "model_0.ducttexture";
    tex.kind = duct::resource::ManifestAssetKind::AlbedoTexture;
    tex.slot = 0;
    manifest.assets.push_back(std::move(tex));

    ManifestEntry mat;
    mat.assetId = matId;
    mat.typeName = std::string(
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName());
    mat.path = "model_0.ductmaterial";
    mat.kind = duct::resource::ManifestAssetKind::Material;
    mat.slot = 0;
    manifest.assets.push_back(std::move(mat));

    auto result = RegisterTestManifestAssets(manifest, registry, "/assets");
    assert(result.IsOk());
    assert(result.Unwrap() == 3);
    assert(registry.GetEntryCount() == 3);

    // Verify paths
    auto pathRes = registry.GetPath(meshId);
    assert(pathRes.IsOk());
    assert(pathRes.Unwrap() == "/assets/model.ductmesh");

    // Verify type hashes
    auto hashRes = registry.GetRegisteredTypeHash(meshId);
    assert(hashRes.IsOk());
    assert(hashRes.Unwrap() ==
           duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeHash());
}

// U26: Idempotent re-registration
static void TestIdempotentRegistration() {
    AssetRegistry registry;
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    auto meshId = MakeTestAssetId(1, 1);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    // First registration
    auto result1 = RegisterTestManifestAssets(manifest, registry, "/assets");
    assert(result1.IsOk());
    assert(result1.Unwrap() == 1);

    // Second registration: idempotent
    auto result2 = RegisterTestManifestAssets(manifest, registry, "/assets");
    assert(result2.IsOk());
    assert(result2.Unwrap() == 0); // No new registrations
    assert(registry.GetEntryCount() == 1);
}

// U27: Cross-check path/type conflict
static void TestRegistrationConflict() {
    AssetRegistry registry;
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    auto meshId = MakeTestAssetId(1, 1);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    // Register under /assets
    auto result1 = RegisterTestManifestAssets(manifest, registry, "/assets");
    assert(result1.IsOk());

    // Try to register same AssetId under different root: should fail
    AssetManifest manifest2;
    manifest2.manifestVersion = 3;
    manifest2.rootMeshAssetId = meshId;

    ManifestEntry mesh2;
    mesh2.assetId = meshId;
    mesh2.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh2.path = "model.ductmesh";
    mesh2.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh2.slot = 0;
    manifest2.assets.push_back(std::move(mesh2));

    auto result2 = RegisterTestManifestAssets(manifest2, registry, "/other");
    assert(result2.IsErr());
    assert(result2.GetError() == duct::ErrorCode::AlreadyExists);
}

// U28: Invalid virtual root rejected
static void TestInvalidVirtualRoot() {
    AssetRegistry registry;
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    auto meshId = MakeTestAssetId(1, 1);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    // Empty root
    {
        auto result = RegisterTestManifestAssets(manifest, registry, "");
        assert(result.IsErr());
        assert(result.GetError() == duct::ErrorCode::InvalidPath);
    }
    // Missing leading /
    {
        auto result = RegisterTestManifestAssets(manifest, registry, "assets");
        assert(result.IsErr());
        assert(result.GetError() == duct::ErrorCode::InvalidPath);
    }
    // Path traversal
    {
        auto result = RegisterTestManifestAssets(manifest, registry, "/assets/../x");
        assert(result.IsErr());
        assert(result.GetError() == duct::ErrorCode::InvalidPath);
    }
    // Empty components
    {
        auto result = RegisterTestManifestAssets(manifest, registry, "/assets//x");
        assert(result.IsErr());
        assert(result.GetError() == duct::ErrorCode::InvalidPath);
    }
    // Root "/" alone is OK
    {
        auto result = RegisterTestManifestAssets(manifest, registry, "/");
        assert(result.IsOk());
    }
}

// U29: Invalid manifest is rejected before any registry mutation
static void TestInvalidManifestDoesNotPartiallyRegister() {
    AssetRegistry registry;
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    auto meshId = MakeTestAssetId(1, 1);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    ManifestEntry badEntry;
    badEntry.assetId = MakeTestAssetId(2, 2);
    badEntry.typeName = "duct.resource.UnknownResource";
    badEntry.path = "bad.ductasset";
    badEntry.kind = duct::resource::ManifestAssetKind::Unknown;
    badEntry.slot = 1;
    manifest.assets.push_back(std::move(badEntry));

    auto result = RegisterTestManifestAssets(manifest, registry, "/assets");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
    assert(registry.GetEntryCount() == 0);
}

// U30: Registry conflicts are rejected before any new asset is registered
static void TestRegistrationConflictDoesNotPartiallyRegister() {
    AssetRegistry registry;

    const auto existingId = MakeTestAssetId(2, 2);
    auto existingRegister = registry.RegisterAsset(
        existingId, "/other/model_0.ducttexture",
        duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeHash());
    assert(existingRegister.IsOk());

    AssetManifest manifest;
    manifest.manifestVersion = 3;

    const auto meshId = MakeTestAssetId(1, 1);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    ManifestEntry texture;
    texture.assetId = existingId;
    texture.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
    texture.path = "model_0.ducttexture";
    texture.kind = duct::resource::ManifestAssetKind::AlbedoTexture;
    texture.slot = 0;
    manifest.assets.push_back(std::move(texture));

    auto result = RegisterTestManifestAssets(manifest, registry, "/assets");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::AlreadyExists);
    assert(registry.GetEntryCount() == 1);
    assert(!registry.IsRegistered(meshId));
}

// U31: Large manifests validate through indexed AssetId lookups
static void TestLargeManifestValidationUsesIndexedLookups() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    const auto meshId = MakeTestAssetId(1, 1);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    constexpr std::uint32_t kPairCount = 256;
    for (std::uint32_t slot = 0; slot < kPairCount; ++slot) {
        const auto textureId = MakeTestAssetId(1000, slot + 1);
        const auto materialId = MakeTestAssetId(2000, slot + 1);

        ManifestEntry texture;
        texture.assetId = textureId;
        texture.typeName = std::string(
            duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
        texture.path = "textures/model_" + std::to_string(slot) + ".ducttexture";
        texture.kind = duct::resource::ManifestAssetKind::AlbedoTexture;
        texture.slot = slot;
        manifest.assets.push_back(std::move(texture));

        ManifestEntry material;
        material.assetId = materialId;
        material.typeName = std::string(
            duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName());
        material.path = "materials/model_" + std::to_string(slot) + ".ductmaterial";
        material.kind = duct::resource::ManifestAssetKind::Material;
        material.slot = slot;
        manifest.assets.push_back(std::move(material));

        ManifestDependency dependency;
        dependency.fromAssetId = materialId;
        dependency.toAssetId = textureId;
        dependency.usage = duct::resource::ManifestDependencyUsage::Albedo;
        manifest.dependencies.push_back(dependency);
    }

    auto result = ValidateTestManifest(manifest);
    assert(result.IsOk());
}

// U32: Dependency usage enum surface stays explicit.
static void TestManifestDependencyUsageEnumSet() {
    using duct::resource::ManifestDependencyUsage;

    assert(static_cast<std::uint8_t>(ManifestDependencyUsage::Unknown) == 0);
    assert(static_cast<std::uint8_t>(ManifestDependencyUsage::Albedo) == 1);
    assert(duct::resource::ManifestDependencyUsageName(ManifestDependencyUsage::Unknown) ==
           "unknown");
    assert(duct::resource::ManifestDependencyUsageName(ManifestDependencyUsage::Albedo) ==
           "albedo");
    assert(duct::resource::ParseManifestDependencyUsage("albedo").Unwrap() ==
           ManifestDependencyUsage::Albedo);
    assert(duct::resource::ParseManifestDependencyUsage("unknown").IsErr());
}

int main() {
    // Validation tests
    TestValidMeshOnlyManifest();
    TestValidManifestWithDeps();
    TestValidNullRoot();
    TestBadVersionRejected();
    TestEmptyAssetsRejected();
    TestNullAssetIdRejected();
    TestMissingArtifactIdRejected();
    TestRootMustExist_ReferencesUnknown();
    TestRootMustReferenceMesh();
    TestRootMustReferenceMesh_WithWrongTypeName();
    TestDuplicateAssetIdRejected();
    TestDuplicatePathRejected();
    TestEmptyTypeNameRejected();
    TestEmptyPathRejected();
    TestAbsolutePathRejected();
    TestPathTraversalRejected();
    TestPathWithDotsNotRejected();
    TestBackslashRejected();
    TestEmptyPathComponentsRejected();
    TestUnknownKindRejected();
    TestUnknownTypeNameRejected();
    TestKindTypeMismatchRejected();
    TestDuplicateKindSlotRejected();
    TestDepFromNotInAssets();
    TestDepToNotInAssets();
    TestSelfDependencyRejected();
    TestUnsupportedUsageRejected();
    TestInvalidShape_MeshToTex();
    TestInvalidShape_MatToMesh();

    // Registration tests
    TestRegisterPopulatesRegistry();
    TestIdempotentRegistration();
    TestRegistrationConflict();
    TestInvalidVirtualRoot();
    TestInvalidManifestDoesNotPartiallyRegister();
    TestRegistrationConflictDoesNotPartiallyRegister();
    TestLargeManifestValidationUsesIndexedLookups();
    TestManifestDependencyUsageEnumSet();

    return 0;
}
