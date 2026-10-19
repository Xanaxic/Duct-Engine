#include "engine/core/identity/artifact_id.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <array>
#include <cstddef>
#include <gtest/gtest.h>
#include <string>
#include <string_view>
#include <tuple>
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
    return duct::core::ArtifactId{0x2000000000000000ULL, static_cast<std::uint64_t>(index + 1U)};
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

TEST(AssetManifest, ResolveManifestAssetTypeHashReturnsExpectedHashes) {
    auto meshResult = duct::resource::DefaultAssetKinds().ResolveTypeHash(
        duct::resource::asset_kind_ids::kMesh,
        duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    ASSERT_TRUE(meshResult.IsOk());
    EXPECT_TRUE(meshResult.Unwrap() ==
                duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash());

    auto materialResult = duct::resource::DefaultAssetKinds().ResolveTypeHash(
        duct::resource::asset_kind_ids::kMaterial,
        duct::resource::Traits<duct::resource::MaterialResource>::GetTypeName());
    ASSERT_TRUE(materialResult.IsOk());
    EXPECT_TRUE(materialResult.Unwrap() ==
                duct::resource::Traits<duct::resource::MaterialResource>::GetTypeHash());

    auto textureResult = duct::resource::DefaultAssetKinds().ResolveTypeHash(
        duct::resource::asset_kind_ids::kBaseColorTexture,
        duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
    ASSERT_TRUE(textureResult.IsOk());
    EXPECT_TRUE(textureResult.Unwrap() ==
                duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash());

    auto builtinTextureResult = duct::resource::DefaultAssetKinds().ResolveTypeHash(
        duct::resource::asset_kind_ids::kBuiltinTexture,
        duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
    ASSERT_TRUE(builtinTextureResult.IsOk());
    EXPECT_TRUE(builtinTextureResult.Unwrap() ==
                duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash());

    auto environmentResult = duct::resource::DefaultAssetKinds().ResolveTypeHash(
        duct::resource::asset_kind_ids::kEnvironmentMap,
        duct::resource::Traits<duct::resource::EnvironmentResource>::GetTypeName());
    ASSERT_TRUE(environmentResult.IsOk());
    EXPECT_TRUE(environmentResult.Unwrap() ==
                duct::resource::Traits<duct::resource::EnvironmentResource>::GetTypeHash());
}

TEST(AssetManifest, ResolveManifestAssetTypeHashRejectsMismatchedKindAndTypeName) {
    auto meshMismatch = duct::resource::DefaultAssetKinds().ResolveTypeHash(
        duct::resource::asset_kind_ids::kMesh,
        duct::resource::Traits<duct::resource::MaterialResource>::GetTypeName());
    ASSERT_TRUE(meshMismatch.IsErr());
    EXPECT_TRUE(meshMismatch.GetError().Code() == duct::ErrorCode::InvalidData);

    auto materialMismatch = duct::resource::DefaultAssetKinds().ResolveTypeHash(
        duct::resource::asset_kind_ids::kMaterial,
        duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
    ASSERT_TRUE(materialMismatch.IsErr());
    EXPECT_TRUE(materialMismatch.GetError().Code() == duct::ErrorCode::InvalidData);

    auto textureMismatch = duct::resource::DefaultAssetKinds().ResolveTypeHash(
        duct::resource::asset_kind_ids::kBaseColorTexture,
        duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    ASSERT_TRUE(textureMismatch.IsErr());
    EXPECT_TRUE(textureMismatch.GetError().Code() == duct::ErrorCode::InvalidData);

    auto environmentMismatch = duct::resource::DefaultAssetKinds().ResolveTypeHash(
        duct::resource::asset_kind_ids::kEnvironmentMap,
        duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
    ASSERT_TRUE(environmentMismatch.IsErr());
    EXPECT_TRUE(environmentMismatch.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U1: Valid mesh-only manifest
TEST(AssetManifest, ValidMeshOnlyManifest) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    EXPECT_TRUE(result.IsOk());
}

// U2: Valid manifest with dependencies
TEST(AssetManifest, ValidManifestWithDeps) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    ManifestEntry tex;
    tex.assetId = texId;
    tex.typeName =
        std::string(duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
    tex.path = "model_0.ducttex";
    tex.kind = duct::resource::asset_kind_ids::kBaseColorTexture;
    tex.slot = 0;
    manifest.assets.push_back(std::move(tex));

    ManifestEntry mat;
    mat.assetId = matId;
    mat.typeName =
        std::string(duct::resource::Traits<duct::resource::MaterialResource>::GetTypeName());
    mat.path = "model_0.ductmat";
    mat.kind = duct::resource::asset_kind_ids::kMaterial;
    mat.slot = 0;
    manifest.assets.push_back(std::move(mat));

    ManifestDependency dep;
    dep.fromAssetId = matId;
    dep.toAssetId = texId;
    dep.usage = duct::resource::ManifestDependencyUsage::BaseColor;
    manifest.dependencies.push_back(dep);

    auto result = ValidateTestManifest(manifest);
    EXPECT_TRUE(result.IsOk());
}

// U3: Valid null root
TEST(AssetManifest, ValidNullRoot) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = AssetId::Null();

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    EXPECT_TRUE(result.IsOk());
}

// U4: Bad version rejected
TEST(AssetManifest, BadVersionRejected) {
    AssetManifest manifest;
    manifest.manifestVersion = 99;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    EXPECT_TRUE(std::string(result.GetError().Message()).find("Unsupported manifest version") !=
                std::string::npos);
}

// U5: Empty assets rejected
TEST(AssetManifest, EmptyAssetsRejected) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = AssetId::Null();
    // assets left empty

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    EXPECT_TRUE(std::string(result.GetError().Message()).find("at least one asset") !=
                std::string::npos);
}

// U6: Null AssetId rejected
TEST(AssetManifest, NullAssetIdRejected) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = AssetId::Null();
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    // Also need a valid mesh entry that rootMeshAssetId references
    ManifestEntry validMesh;
    validMesh.assetId = MakeTestAssetId(1, 1);
    validMesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    validMesh.path = "other.ductmesh";
    validMesh.kind = duct::resource::asset_kind_ids::kMesh;
    validMesh.slot = 0;
    manifest.assets.push_back(std::move(validMesh));

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U6b: Manifest v3 entries must carry artifactId.
TEST(AssetManifest, MissingArtifactIdRejected) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = duct::resource::ValidateAssetManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    EXPECT_TRUE(std::string(result.GetError().Message()).find("artifactId") != std::string::npos);
}

// U7: Root must exist
TEST(AssetManifest, RootMustExist_ReferencesUnknown) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(99, 99); // Not in assets

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U8: Root must reference mesh
TEST(AssetManifest, RootMustReferenceMesh) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    auto texId = MakeTestAssetId(1, 1);
    manifest.rootMeshAssetId = texId;

    ManifestEntry tex;
    tex.assetId = texId;
    tex.typeName =
        std::string(duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
    tex.path = "model_0.ducttex";
    tex.kind = duct::resource::asset_kind_ids::kBaseColorTexture;
    tex.slot = 0;
    manifest.assets.push_back(std::move(tex));

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U8b: Root mesh AssetId must have correct typeName (kind match is not enough)
TEST(AssetManifest, RootMustReferenceMesh_WithWrongTypeName) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    auto meshId = MakeTestAssetId(1, 1);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    // Wrong typeName: MaterialResource, not MeshResource
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MaterialResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh; // kind is correct, but typeName is wrong
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U9: Duplicate AssetId rejected
TEST(AssetManifest, DuplicateAssetIdRejected) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(mesh);

    // Duplicate: same AssetId
    ManifestEntry dup;
    dup.assetId = MakeTestAssetId(1, 1);
    dup.typeName = std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    dup.path = "different.ductmesh";
    dup.kind = duct::resource::asset_kind_ids::kMesh;
    dup.slot = 1;
    manifest.assets.push_back(std::move(dup));

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U10: Duplicate path rejected
TEST(AssetManifest, DuplicatePathRejected) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry a;
    a.assetId = MakeTestAssetId(1, 1);
    a.typeName = std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    a.path = "model.ductmesh";
    a.kind = duct::resource::asset_kind_ids::kMesh;
    a.slot = 0;
    manifest.assets.push_back(std::move(a));

    ManifestEntry b;
    b.assetId = MakeTestAssetId(2, 2);
    b.typeName =
        std::string(duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
    b.path = "model.ductmesh"; // Same path
    b.kind = duct::resource::asset_kind_ids::kBaseColorTexture;
    b.slot = 0;
    manifest.assets.push_back(std::move(b));

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U11: Empty typeName rejected
TEST(AssetManifest, EmptyTypeNameRejected) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName = "";
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U12: Empty path rejected
TEST(AssetManifest, EmptyPathRejected) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U13: Absolute path rejected
TEST(AssetManifest, AbsolutePathRejected) {
    for (const auto* path : {"/etc/model.ductmesh", "C:/tmp/model.ductmesh"}) {
        AssetManifest manifest;
        manifest.manifestVersion = 3;
        manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

        ManifestEntry mesh;
        mesh.assetId = MakeTestAssetId(1, 1);
        mesh.typeName =
            std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
        mesh.path = path;
        mesh.kind = duct::resource::asset_kind_ids::kMesh;
        mesh.slot = 0;
        manifest.assets.push_back(std::move(mesh));

        auto result = ValidateTestManifest(manifest);
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
        EXPECT_TRUE(std::string(result.GetError().Message()).find("relative") != std::string::npos);
    }
}

// U14: Path traversal rejected (component check)
TEST(AssetManifest, PathTraversalRejected) {
    {
        AssetManifest manifest;
        manifest.manifestVersion = 3;
        manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

        ManifestEntry mesh;
        mesh.assetId = MakeTestAssetId(1, 1);
        mesh.typeName =
            std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
        mesh.path = "../model.ductmesh";
        mesh.kind = duct::resource::asset_kind_ids::kMesh;
        mesh.slot = 0;
        manifest.assets.push_back(std::move(mesh));

        auto result = ValidateTestManifest(manifest);
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
        EXPECT_TRUE(std::string(result.GetError().Message()).find("traversal") !=
                    std::string::npos);
    }
    {
        AssetManifest manifest;
        manifest.manifestVersion = 3;
        manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

        ManifestEntry mesh;
        mesh.assetId = MakeTestAssetId(1, 1);
        mesh.typeName =
            std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
        mesh.path = "sub/../model.ductmesh";
        mesh.kind = duct::resource::asset_kind_ids::kMesh;
        mesh.slot = 0;
        manifest.assets.push_back(std::move(mesh));

        auto result = ValidateTestManifest(manifest);
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
        EXPECT_TRUE(std::string(result.GetError().Message()).find("traversal") !=
                    std::string::npos);
    }
}

// U14b: Path with dots in filename is NOT falsely rejected
TEST(AssetManifest, PathWithDotsNotRejected) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model_v2..0.ductmesh"; // Dots in filename, not ".." component
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    EXPECT_TRUE(result.IsOk());
}

// U15: Backslash in path rejected
TEST(AssetManifest, BackslashRejected) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "sub\\model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U16: Empty path components rejected
TEST(AssetManifest, EmptyPathComponentsRejected) {
    {
        AssetManifest manifest;
        manifest.manifestVersion = 3;
        manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

        ManifestEntry mesh;
        mesh.assetId = MakeTestAssetId(1, 1);
        mesh.typeName =
            std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
        mesh.path = "model//mesh.ductmesh";
        mesh.kind = duct::resource::asset_kind_ids::kMesh;
        mesh.slot = 0;
        manifest.assets.push_back(std::move(mesh));

        auto result = ValidateTestManifest(manifest);
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    }
    {
        AssetManifest manifest;
        manifest.manifestVersion = 3;
        manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

        ManifestEntry mesh;
        mesh.assetId = MakeTestAssetId(1, 1);
        mesh.typeName =
            std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
        mesh.path = "model.ductmesh/"; // Trailing slash
        mesh.kind = duct::resource::asset_kind_ids::kMesh;
        mesh.slot = 0;
        manifest.assets.push_back(std::move(mesh));

        auto result = ValidateTestManifest(manifest);
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    }
}

// U17: Unknown kind rejected
TEST(AssetManifest, UnknownKindRejected) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::AssetKindId{};
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    // Also need a valid mesh for the root
    ManifestEntry validMesh;
    validMesh.assetId = MakeTestAssetId(2, 2);
    validMesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    validMesh.path = "valid.ductmesh";
    validMesh.kind = duct::resource::asset_kind_ids::kMesh;
    validMesh.slot = 0;
    manifest.assets.push_back(std::move(validMesh));

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U18: Unknown typeName rejected
TEST(AssetManifest, UnknownTypeNameRejected) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName = "duct.resource.UnknownResource";
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U19: Kind/type mismatch rejected
TEST(AssetManifest, KindTypeMismatchRejected) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MaterialResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind =
        duct::resource::asset_kind_ids::kMesh; // Wrong: kind==mesh but typeName==MaterialResource
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U19b: Duplicate kind/slot rejected
TEST(AssetManifest, DuplicateKindSlotRejected) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry a;
    a.assetId = MakeTestAssetId(1, 1);
    a.typeName =
        std::string(duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
    a.path = "model_0.ducttex";
    a.kind = duct::resource::asset_kind_ids::kBaseColorTexture;
    a.slot = 0;
    manifest.assets.push_back(std::move(a));

    ManifestEntry b;
    b.assetId = MakeTestAssetId(2, 2);
    b.typeName =
        std::string(duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
    b.path = "model_0_v2.ducttex";
    b.kind = duct::resource::asset_kind_ids::kBaseColorTexture;
    b.slot = 0; // Same kind/slot
    manifest.assets.push_back(std::move(b));

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U20: Dependency fromAssetId not in assets
TEST(AssetManifest, DepFromNotInAssets) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    ManifestEntry tex;
    tex.assetId = MakeTestAssetId(2, 2);
    tex.typeName =
        std::string(duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
    tex.path = "tex.ducttex";
    tex.kind = duct::resource::asset_kind_ids::kBaseColorTexture;
    tex.slot = 0;
    manifest.assets.push_back(std::move(tex));

    ManifestDependency dep;
    dep.fromAssetId = MakeTestAssetId(99, 99); // Not in assets
    dep.toAssetId = MakeTestAssetId(2, 2);
    dep.usage = duct::resource::ManifestDependencyUsage::BaseColor;
    manifest.dependencies.push_back(dep);

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U21: Dependency toAssetId not in assets
TEST(AssetManifest, DepToNotInAssets) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mat;
    mat.assetId = MakeTestAssetId(1, 1);
    mat.typeName =
        std::string(duct::resource::Traits<duct::resource::MaterialResource>::GetTypeName());
    mat.path = "mat.ductmat";
    mat.kind = duct::resource::asset_kind_ids::kMaterial;
    mat.slot = 0;
    manifest.assets.push_back(std::move(mat));

    ManifestDependency dep;
    dep.fromAssetId = MakeTestAssetId(1, 1);
    dep.toAssetId = MakeTestAssetId(99, 99); // Not in assets
    dep.usage = duct::resource::ManifestDependencyUsage::BaseColor;
    manifest.dependencies.push_back(dep);

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U22: Self-dependency rejected
TEST(AssetManifest, SelfDependencyRejected) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mat;
    mat.assetId = MakeTestAssetId(1, 1);
    mat.typeName =
        std::string(duct::resource::Traits<duct::resource::MaterialResource>::GetTypeName());
    mat.path = "mat.ductmat";
    mat.kind = duct::resource::asset_kind_ids::kMaterial;
    mat.slot = 0;
    manifest.assets.push_back(std::move(mat));

    ManifestDependency dep;
    dep.fromAssetId = MakeTestAssetId(1, 1);
    dep.toAssetId = MakeTestAssetId(1, 1); // Self
    dep.usage = duct::resource::ManifestDependencyUsage::BaseColor;
    manifest.dependencies.push_back(dep);

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U23: Unsupported dependency usage rejected
TEST(AssetManifest, UnsupportedUsageRejected) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    auto texId = MakeTestAssetId(2, 2);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    ManifestEntry tex;
    tex.assetId = texId;
    tex.typeName =
        std::string(duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
    tex.path = "tex.ducttex";
    tex.kind = duct::resource::asset_kind_ids::kBaseColorTexture;
    tex.slot = 0;
    manifest.assets.push_back(std::move(tex));

    ManifestEntry mat;
    mat.assetId = MakeTestAssetId(3, 3);
    mat.typeName =
        std::string(duct::resource::Traits<duct::resource::MaterialResource>::GetTypeName());
    mat.path = "mat.ductmat";
    mat.kind = duct::resource::asset_kind_ids::kMaterial;
    mat.slot = 0;
    manifest.assets.push_back(std::move(mat));

    ManifestDependency dep;
    dep.fromAssetId = MakeTestAssetId(3, 3);
    dep.toAssetId = texId;
    dep.usage = duct::resource::ManifestDependencyUsage::Unknown; // Not "albedo"
    manifest.dependencies.push_back(dep);

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);

    manifest.dependencies[0].usage = static_cast<duct::resource::ManifestDependencyUsage>(42);
    auto invalidEnumResult = ValidateTestManifest(manifest);
    ASSERT_TRUE(invalidEnumResult.IsErr());
    EXPECT_TRUE(invalidEnumResult.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U24: Invalid dependency shape rejected: mesh -> texture
TEST(AssetManifest, InvalidShape_MeshToTex) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(1, 1);

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(mesh);

    ManifestEntry tex;
    tex.assetId = MakeTestAssetId(2, 2);
    tex.typeName =
        std::string(duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
    tex.path = "tex.ducttex";
    tex.kind = duct::resource::asset_kind_ids::kBaseColorTexture;
    tex.slot = 0;
    manifest.assets.push_back(std::move(tex));

    ManifestDependency dep;
    dep.fromAssetId = MakeTestAssetId(1, 1); // from mesh
    dep.toAssetId = MakeTestAssetId(2, 2);   // to texture
    dep.usage = duct::resource::ManifestDependencyUsage::BaseColor;
    manifest.dependencies.push_back(dep);

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U24b: Invalid dependency shape rejected: material -> mesh
TEST(AssetManifest, InvalidShape_MatToMesh) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = MakeTestAssetId(2, 2);

    ManifestEntry mat;
    mat.assetId = MakeTestAssetId(1, 1);
    mat.typeName =
        std::string(duct::resource::Traits<duct::resource::MaterialResource>::GetTypeName());
    mat.path = "mat.ductmat";
    mat.kind = duct::resource::asset_kind_ids::kMaterial;
    mat.slot = 0;
    manifest.assets.push_back(std::move(mat));

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(2, 2);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    ManifestDependency dep;
    dep.fromAssetId = MakeTestAssetId(1, 1); // from material
    dep.toAssetId = MakeTestAssetId(2, 2);   // to mesh
    dep.usage = duct::resource::ManifestDependencyUsage::BaseColor;
    manifest.dependencies.push_back(dep);

    auto result = ValidateTestManifest(manifest);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// U25: RegisterManifestAssets populates registry under VFS root
TEST(AssetManifest, RegisterPopulatesRegistry) {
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
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    ManifestEntry tex;
    tex.assetId = texId;
    tex.typeName =
        std::string(duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
    tex.path = "model_0.ducttex";
    tex.kind = duct::resource::asset_kind_ids::kBaseColorTexture;
    tex.slot = 0;
    manifest.assets.push_back(std::move(tex));

    ManifestEntry mat;
    mat.assetId = matId;
    mat.typeName =
        std::string(duct::resource::Traits<duct::resource::MaterialResource>::GetTypeName());
    mat.path = "model_0.ductmat";
    mat.kind = duct::resource::asset_kind_ids::kMaterial;
    mat.slot = 0;
    manifest.assets.push_back(std::move(mat));

    auto result = RegisterTestManifestAssets(manifest, registry, "/assets");
    ASSERT_TRUE(result.IsOk());
    EXPECT_TRUE(result.Unwrap() == 3);
    EXPECT_TRUE(registry.GetEntryCount() == 3);

    // Verify paths
    auto pathRes = registry.GetPath(meshId);
    ASSERT_TRUE(pathRes.IsOk());
    EXPECT_TRUE(pathRes.Unwrap() == "/assets/model.ductmesh");

    // Verify type hashes
    auto hashRes = registry.GetRegisteredTypeHash(meshId);
    ASSERT_TRUE(hashRes.IsOk());
    EXPECT_TRUE(hashRes.Unwrap() ==
                duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash());
}

// U26: Idempotent re-registration
TEST(AssetManifest, IdempotentRegistration) {
    AssetRegistry registry;
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    auto meshId = MakeTestAssetId(1, 1);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    // First registration
    auto result1 = RegisterTestManifestAssets(manifest, registry, "/assets");
    ASSERT_TRUE(result1.IsOk());
    EXPECT_TRUE(result1.Unwrap() == 1);

    // Second registration: idempotent
    auto result2 = RegisterTestManifestAssets(manifest, registry, "/assets");
    ASSERT_TRUE(result2.IsOk());
    EXPECT_TRUE(result2.Unwrap() == 0); // No new registrations
    EXPECT_TRUE(registry.GetEntryCount() == 1);
}

// U27: Cross-check path/type conflict
TEST(AssetManifest, RegistrationConflict) {
    AssetRegistry registry;
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    auto meshId = MakeTestAssetId(1, 1);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    // Register under /assets
    auto result1 = RegisterTestManifestAssets(manifest, registry, "/assets");
    EXPECT_TRUE(result1.IsOk());

    // Try to register same AssetId under different root: should fail
    AssetManifest manifest2;
    manifest2.manifestVersion = 3;
    manifest2.rootMeshAssetId = meshId;

    ManifestEntry mesh2;
    mesh2.assetId = meshId;
    mesh2.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh2.path = "model.ductmesh";
    mesh2.kind = duct::resource::asset_kind_ids::kMesh;
    mesh2.slot = 0;
    manifest2.assets.push_back(std::move(mesh2));

    auto result2 = RegisterTestManifestAssets(manifest2, registry, "/other");
    ASSERT_TRUE(result2.IsErr());
    EXPECT_TRUE(result2.GetError().Code() == duct::ErrorCode::AlreadyExists);
}

// U28: Invalid virtual root rejected
TEST(AssetManifest, InvalidVirtualRoot) {
    AssetRegistry registry;
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    auto meshId = MakeTestAssetId(1, 1);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    // Empty root
    {
        auto result = RegisterTestManifestAssets(manifest, registry, "");
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidPath);
    }
    // Missing leading /
    {
        auto result = RegisterTestManifestAssets(manifest, registry, "assets");
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidPath);
    }
    // Path traversal
    {
        auto result = RegisterTestManifestAssets(manifest, registry, "/assets/../x");
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidPath);
    }
    // Empty components
    {
        auto result = RegisterTestManifestAssets(manifest, registry, "/assets//x");
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidPath);
    }
    // Root "/" alone is OK
    {
        auto result = RegisterTestManifestAssets(manifest, registry, "/");
        EXPECT_TRUE(result.IsOk());
    }
}

// U29: Invalid manifest is rejected before any registry mutation
TEST(AssetManifest, InvalidManifestDoesNotPartiallyRegister) {
    AssetRegistry registry;
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    auto meshId = MakeTestAssetId(1, 1);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    ManifestEntry badEntry;
    badEntry.assetId = MakeTestAssetId(2, 2);
    badEntry.typeName = "duct.resource.UnknownResource";
    badEntry.path = "bad.ductasset";
    badEntry.kind = duct::resource::AssetKindId{};
    badEntry.slot = 1;
    manifest.assets.push_back(std::move(badEntry));

    auto result = RegisterTestManifestAssets(manifest, registry, "/assets");
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    EXPECT_TRUE(registry.GetEntryCount() == 0);
}

// U30: Registry conflicts are rejected before any new asset is registered
TEST(AssetManifest, RegistrationConflictDoesNotPartiallyRegister) {
    AssetRegistry registry;

    const auto existingId = MakeTestAssetId(2, 2);
    auto existingRegister = registry.RegisterAsset(
        existingId, "/other/model_0.ducttex",
        duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash());
    EXPECT_TRUE(existingRegister.IsOk());

    AssetManifest manifest;
    manifest.manifestVersion = 3;

    const auto meshId = MakeTestAssetId(1, 1);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    ManifestEntry texture;
    texture.assetId = existingId;
    texture.typeName =
        std::string(duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
    texture.path = "model_0.ducttex";
    texture.kind = duct::resource::asset_kind_ids::kBaseColorTexture;
    texture.slot = 0;
    manifest.assets.push_back(std::move(texture));

    auto result = RegisterTestManifestAssets(manifest, registry, "/assets");
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::AlreadyExists);
    EXPECT_TRUE(registry.GetEntryCount() == 1);
    EXPECT_TRUE(!registry.IsRegistered(meshId));
}

// U31: Large manifests validate through indexed AssetId lookups
TEST(AssetManifest, LargeManifestValidationUsesIndexedLookups) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    const auto meshId = MakeTestAssetId(1, 1);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    constexpr std::uint32_t kPairCount = 256;
    for (std::uint32_t slot = 0; slot < kPairCount; ++slot) {
        const auto textureId = MakeTestAssetId(1000, slot + 1);
        const auto materialId = MakeTestAssetId(2000, slot + 1);

        ManifestEntry texture;
        texture.assetId = textureId;
        texture.typeName =
            std::string(duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
        texture.path = "textures/model_" + std::to_string(slot) + ".ducttex";
        texture.kind = duct::resource::asset_kind_ids::kBaseColorTexture;
        texture.slot = slot;
        manifest.assets.push_back(std::move(texture));

        ManifestEntry material;
        material.assetId = materialId;
        material.typeName =
            std::string(duct::resource::Traits<duct::resource::MaterialResource>::GetTypeName());
        material.path = "materials/model_" + std::to_string(slot) + ".ductmat";
        material.kind = duct::resource::asset_kind_ids::kMaterial;
        material.slot = slot;
        manifest.assets.push_back(std::move(material));

        ManifestDependency dependency;
        dependency.fromAssetId = materialId;
        dependency.toAssetId = textureId;
        dependency.usage = duct::resource::ManifestDependencyUsage::BaseColor;
        manifest.dependencies.push_back(dependency);
    }

    auto result = ValidateTestManifest(manifest);
    EXPECT_TRUE(result.IsOk());
}

// U32: Dependency usage enum surface stays explicit.
TEST(AssetManifest, ManifestDependencyUsageEnumSet) {
    using duct::resource::ManifestDependencyUsage;

    EXPECT_TRUE(static_cast<std::uint8_t>(ManifestDependencyUsage::Unknown) == 0);
    EXPECT_TRUE(static_cast<std::uint8_t>(ManifestDependencyUsage::BaseColor) == 1);
    EXPECT_TRUE(static_cast<std::uint8_t>(ManifestDependencyUsage::Normal) == 2);
    EXPECT_TRUE(static_cast<std::uint8_t>(ManifestDependencyUsage::MetallicRoughness) == 3);
    EXPECT_TRUE(static_cast<std::uint8_t>(ManifestDependencyUsage::Emissive) == 4);
    EXPECT_TRUE(duct::resource::ManifestDependencyUsageName(ManifestDependencyUsage::Unknown) ==
                "unknown");
    EXPECT_TRUE(duct::resource::ManifestDependencyUsageName(ManifestDependencyUsage::BaseColor) ==
                "albedo");
    EXPECT_TRUE(duct::resource::ManifestDependencyUsageName(ManifestDependencyUsage::Normal) ==
                "normal");
    EXPECT_TRUE(duct::resource::ManifestDependencyUsageName(
                    ManifestDependencyUsage::MetallicRoughness) == "metallic_roughness");
    EXPECT_TRUE(duct::resource::ManifestDependencyUsageName(ManifestDependencyUsage::Emissive) ==
                "emissive");
    EXPECT_TRUE(duct::resource::ParseManifestDependencyUsage("albedo").Unwrap() ==
                ManifestDependencyUsage::BaseColor);
    EXPECT_TRUE(duct::resource::ParseManifestDependencyUsage("normal").Unwrap() ==
                ManifestDependencyUsage::Normal);
    EXPECT_TRUE(duct::resource::ParseManifestDependencyUsage("metallic_roughness").Unwrap() ==
                ManifestDependencyUsage::MetallicRoughness);
    EXPECT_TRUE(duct::resource::ParseManifestDependencyUsage("emissive").Unwrap() ==
                ManifestDependencyUsage::Emissive);
    EXPECT_TRUE(duct::resource::ParseManifestDependencyUsage("unknown").IsErr());
}

TEST(AssetManifest, TextureRoleKindsResolveToTextureResource) {

    const std::array roles{
        std::pair{duct::resource::asset_kind_ids::kBaseColorTexture,
                  std::string_view{"albedo_texture"}},
        std::pair{duct::resource::asset_kind_ids::kNormalTexture,
                  std::string_view{"normal_texture"}},
        std::pair{duct::resource::asset_kind_ids::kMetallicRoughnessTexture,
                  std::string_view{"metallic_roughness_texture"}},
        std::pair{duct::resource::asset_kind_ids::kEmissiveTexture,
                  std::string_view{"emissive_texture"}},
    };

    for (const auto& [kind, name] : roles) {
        EXPECT_TRUE(kind.value == name);
        auto parseResult = duct::resource::DefaultAssetKinds().Parse(name);
        ASSERT_TRUE(parseResult.IsOk());
        EXPECT_TRUE(std::move(parseResult).Unwrap() == kind);

        auto typeHashResult = duct::resource::DefaultAssetKinds().ResolveTypeHash(
            kind, duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
        ASSERT_TRUE(typeHashResult.IsOk());
        EXPECT_TRUE(typeHashResult.Unwrap() ==
                    duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash());
    }
}

TEST(AssetManifest, TextureRoleDependenciesValidateExpectedShapes) {

    using duct::resource::ManifestDependencyUsage;

    const std::array roles{
        std::tuple{duct::resource::asset_kind_ids::kBaseColorTexture,
                   ManifestDependencyUsage::BaseColor},
        std::tuple{duct::resource::asset_kind_ids::kNormalTexture, ManifestDependencyUsage::Normal},
        std::tuple{duct::resource::asset_kind_ids::kMetallicRoughnessTexture,
                   ManifestDependencyUsage::MetallicRoughness},
        std::tuple{duct::resource::asset_kind_ids::kEmissiveTexture,
                   ManifestDependencyUsage::Emissive},
    };

    for (std::size_t i = 0; i < roles.size(); ++i) {
        const auto [textureKind, usage] = roles[i];

        AssetManifest manifest;
        manifest.manifestVersion = 3;
        manifest.rootMeshAssetId = MakeTestAssetId(100, 100);

        ManifestEntry mesh;
        mesh.assetId = MakeTestAssetId(100, 100);
        mesh.typeName =
            std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
        mesh.path = "model.ductmesh";
        mesh.kind = duct::resource::asset_kind_ids::kMesh;
        manifest.assets.push_back(std::move(mesh));

        ManifestEntry texture;
        texture.assetId = MakeTestAssetId(200, i + 1);
        texture.typeName =
            std::string(duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
        texture.path = "model_0_" + std::to_string(i) + ".ducttex";
        texture.kind = textureKind;
        texture.slot = 0;
        manifest.assets.push_back(std::move(texture));

        ManifestEntry material;
        material.assetId = MakeTestAssetId(300, i + 1);
        material.typeName =
            std::string(duct::resource::Traits<duct::resource::MaterialResource>::GetTypeName());
        material.path = "model_0.ductmat";
        material.kind = duct::resource::asset_kind_ids::kMaterial;
        material.slot = 0;
        manifest.assets.push_back(std::move(material));

        ManifestDependency dependency;
        dependency.fromAssetId = MakeTestAssetId(300, i + 1);
        dependency.toAssetId = MakeTestAssetId(200, i + 1);
        dependency.usage = usage;
        manifest.dependencies.push_back(dependency);

        auto result = ValidateTestManifest(manifest);
        EXPECT_TRUE(result.IsOk());
    }
}

TEST(AssetKindRegistry, RegistrationFreezesBeforeLookupAndRejectsDuplicates) {
    using namespace duct::resource;
    AssetKindRegistry kinds;
    const AssetKindDescriptor descriptor{{"fixture.mesh"},
                                         "Fixture Mesh",
                                         ".ductmesh",
                                         std::string(Traits<MeshResource>::GetTypeName()),
                                         Traits<MeshResource>::GetTypeHash(),
                                         "fixture_mesh"};
    EXPECT_TRUE(kinds.Find(descriptor.id).IsErr());
    ASSERT_TRUE(kinds.Register(descriptor).IsOk());
    auto duplicate = kinds.Register(descriptor);
    ASSERT_TRUE(duplicate.IsErr());
    EXPECT_EQ(duplicate.GetError().Code(), duct::ErrorCode::AlreadyExists);
    kinds.Freeze();
    ASSERT_TRUE(kinds.Find(descriptor.id).IsOk());
    EXPECT_EQ(kinds.Size(), 1u);
    EXPECT_EQ(kinds.Find(descriptor.id).Unwrap().get().displayName, "Fixture Mesh");
    auto frozen = kinds.Register({{"fixture.texture"},
                                  "Fixture Texture",
                                  ".ducttex",
                                  "duct.resource.TextureResource",
                                  1,
                                  "texture"});
    ASSERT_TRUE(frozen.IsErr());
    EXPECT_EQ(frozen.GetError().Code(), duct::ErrorCode::InvalidState);
    auto unknown = kinds.Parse("unregistered");
    ASSERT_TRUE(unknown.IsErr());
    EXPECT_EQ(unknown.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(AssetKindRegistry, ReflectionProbeHasItsOwnRegisteredResourceIdentity) {
    using namespace duct::resource;
    const auto& kinds = DefaultAssetKinds();
    EXPECT_TRUE(kinds.IsFrozen());
    EXPECT_EQ(kinds.Size(), 10u);
    auto probe = kinds.Parse("reflection_probe");
    ASSERT_TRUE(probe.IsOk());
    EXPECT_EQ(probe.Unwrap(), asset_kind_ids::kReflectionProbe);
    auto descriptor = kinds.Find(probe.Unwrap());
    ASSERT_TRUE(descriptor.IsOk());
    EXPECT_EQ(descriptor.Unwrap().get().fileExtension, ".ductreflection");
    EXPECT_EQ(descriptor.Unwrap().get().displayName, "Reflection Probe");
    EXPECT_FALSE(descriptor.Unwrap().get().importedSlotPrefix.has_value());
    EXPECT_EQ(descriptor.Unwrap().get().typeHash, Traits<ReflectionProbeResource>::GetTypeHash());
    EXPECT_TRUE(
        kinds.ResolveTypeHash(probe.Unwrap(), Traits<EnvironmentResource>::GetTypeName()).IsErr());
    EXPECT_TRUE(kinds.Parse("unknown").IsErr());
    EXPECT_TRUE(kinds.Parse("").IsErr());
}
