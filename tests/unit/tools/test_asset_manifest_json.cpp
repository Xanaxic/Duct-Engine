#include "tools/asset_manifest_io/asset_manifest_json.h"

#include "engine/core/identity/artifact_id.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <array>
#include <cstddef>
#include <cstring>
#include <gtest/gtest.h>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using duct::core::ArtifactId;
using duct::core::AssetId;
using duct::resource::AssetManifest;
using duct::resource::ManifestDependency;
using duct::resource::ManifestEntry;

namespace {

constexpr auto kMeshIdText = "01234567-89ab-cdef-1122-334455667788";
constexpr auto kTextureIdText = "00000000-0000-0002-0000-000000000002";
constexpr auto kMaterialIdText = "00000000-0000-0003-0000-000000000003";

[[nodiscard]] auto MakeTestAssetId(std::uint64_t hi, std::uint64_t lo) -> AssetId {
    return AssetId{hi, lo};
}

[[nodiscard]] auto MakeTestArtifactId(std::uint64_t hi, std::uint64_t lo) -> ArtifactId {
    return ArtifactId{hi, lo};
}

[[nodiscard]] auto ParseTestAssetId(std::string_view text) -> AssetId {
    auto result = duct::core::ParseAssetId(text);
    if (result.IsErr()) {
        ADD_FAILURE() << result.GetError().Message();
        return {};
    }
    return std::move(result).Unwrap();
}

// JU2b: Manifest v3 requires and preserves artifactId.
TEST(AssetManifestJson, RoundtripV3ArtifactIds) {
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    auto meshId = ParseTestAssetId(kMeshIdText);
    auto meshArtifactId = MakeTestArtifactId(0xABCDEF0123456789ULL, 0x9876543210FEDCBAULL);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.artifactId = meshArtifactId;
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto writeResult = duct::asset_manifest_io::WriteManifestToJson(manifest);
    ASSERT_TRUE(writeResult.IsOk());
    auto jsonBytes = std::move(writeResult).Unwrap();
    auto jsonText = std::string(reinterpret_cast<const char*>(jsonBytes.data()), jsonBytes.size());
    EXPECT_TRUE(jsonText.find("\"artifactId\"") != std::string::npos);

    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(jsonBytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto parsed = std::move(parseResult).Unwrap();

    EXPECT_TRUE(parsed.manifestVersion == 3);
    EXPECT_TRUE(parsed.assets.size() == 1);
    EXPECT_TRUE(parsed.assets[0].assetId == meshId);
    EXPECT_TRUE(parsed.assets[0].artifactId == meshArtifactId);
}

[[nodiscard]] auto MakeBytes(std::string_view sv) -> std::vector<std::byte> {
    std::vector<std::byte> result(sv.size());
    std::memcpy(result.data(), sv.data(), sv.size());
    return result;
}

[[nodiscard]] auto BytesToString(std::span<const std::byte> bytes) -> std::string {
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

} // namespace

// JU1: Roundtrip mesh-only
TEST(AssetManifestJson, RoundtripMeshOnly) {
    AssetManifest manifest;

    auto meshId = ParseTestAssetId(kMeshIdText);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.artifactId = MakeTestArtifactId(0x1000000000008000ULL, 0x8000000000000001ULL);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto writeResult = duct::asset_manifest_io::WriteManifestToJson(manifest);
    ASSERT_TRUE(writeResult.IsOk());
    auto jsonBytes = std::move(writeResult).Unwrap();

    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(jsonBytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto parsed = std::move(parseResult).Unwrap();

    EXPECT_TRUE(parsed.manifestVersion == 3);
    EXPECT_TRUE(parsed.assets.size() == 1);
    EXPECT_TRUE(parsed.rootMeshAssetId == meshId);
    EXPECT_TRUE(parsed.assets[0].assetId == meshId);
    EXPECT_TRUE(!parsed.assets[0].artifactId.IsNull());
    EXPECT_TRUE(parsed.assets[0].path == "model.ductmesh");
    EXPECT_TRUE(parsed.assets[0].kind == duct::resource::asset_kind_ids::kMesh);
    EXPECT_TRUE(parsed.assets[0].slot == 0);
}

// JU2: Roundtrip with deps
TEST(AssetManifestJson, RoundtripWithDeps) {
    AssetManifest manifest;

    auto meshId = ParseTestAssetId(kMeshIdText);
    auto texId = ParseTestAssetId(kTextureIdText);
    auto matId = ParseTestAssetId(kMaterialIdText);

    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.artifactId = MakeTestArtifactId(0x1000000000008000ULL, 0x8000000000000001ULL);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    ManifestEntry tex;
    tex.assetId = texId;
    tex.artifactId = MakeTestArtifactId(0x1000000000008000ULL, 0x8000000000000002ULL);
    tex.typeName =
        std::string(duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
    tex.path = "model_0.ducttex";
    tex.kind = duct::resource::asset_kind_ids::kBaseColorTexture;
    tex.slot = 0;
    manifest.assets.push_back(std::move(tex));

    ManifestEntry mat;
    mat.assetId = matId;
    mat.artifactId = MakeTestArtifactId(0x1000000000008000ULL, 0x8000000000000003ULL);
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

    auto writeResult = duct::asset_manifest_io::WriteManifestToJson(manifest);
    ASSERT_TRUE(writeResult.IsOk());
    auto jsonBytes = std::move(writeResult).Unwrap();

    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(jsonBytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto parsed = std::move(parseResult).Unwrap();

    EXPECT_TRUE(parsed.assets.size() == 3);
    EXPECT_TRUE(parsed.dependencies.size() == 1);
    EXPECT_TRUE(parsed.dependencies[0].fromAssetId == matId);
    EXPECT_TRUE(parsed.dependencies[0].toAssetId == texId);
    EXPECT_TRUE(parsed.dependencies[0].usage == duct::resource::ManifestDependencyUsage::BaseColor);
}

TEST(AssetManifestJson, RoundtripTextureRoleKindsAndUsages) {
    AssetManifest manifest;

    auto meshId = ParseTestAssetId(kMeshIdText);
    auto matId = ParseTestAssetId(kMaterialIdText);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.artifactId = MakeTestArtifactId(0x1000000000008000ULL, 0x8000000000000001ULL);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    ManifestEntry mat;
    mat.assetId = matId;
    mat.artifactId = MakeTestArtifactId(0x1000000000008000ULL, 0x8000000000000002ULL);
    mat.typeName =
        std::string(duct::resource::Traits<duct::resource::MaterialResource>::GetTypeName());
    mat.path = "model_0.ductmat";
    mat.kind = duct::resource::asset_kind_ids::kMaterial;
    mat.slot = 0;
    manifest.assets.push_back(std::move(mat));

    struct RoleCase {
        duct::resource::AssetKindId kind{};
        duct::resource::ManifestDependencyUsage usage =
            duct::resource::ManifestDependencyUsage::Unknown;
        const char* path = "";
        AssetId assetId{};
    };
    const std::array roles{
        RoleCase{duct::resource::asset_kind_ids::kBaseColorTexture,
                 duct::resource::ManifestDependencyUsage::BaseColor, "model_0_albedo.ducttex",
                 MakeTestAssetId(0x200, 2)},
        RoleCase{duct::resource::asset_kind_ids::kNormalTexture,
                 duct::resource::ManifestDependencyUsage::Normal, "model_0_normal.ducttex",
                 MakeTestAssetId(0x200, 3)},
        RoleCase{duct::resource::asset_kind_ids::kMetallicRoughnessTexture,
                 duct::resource::ManifestDependencyUsage::MetallicRoughness,
                 "model_0_metallic_roughness.ducttex", MakeTestAssetId(0x200, 4)},
        RoleCase{duct::resource::asset_kind_ids::kEmissiveTexture,
                 duct::resource::ManifestDependencyUsage::Emissive, "model_0_emissive.ducttex",
                 MakeTestAssetId(0x200, 5)},
    };

    for (std::size_t i = 0; i < roles.size(); ++i) {
        const auto& role = roles[i];
        ManifestEntry texture;
        texture.assetId = role.assetId;
        texture.artifactId = MakeTestArtifactId(0x1000000000008000ULL, 0x8000000000000003ULL + i);
        texture.typeName =
            std::string(duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
        texture.path = role.path;
        texture.kind = role.kind;
        texture.slot = 0;
        manifest.assets.push_back(std::move(texture));

        ManifestDependency dependency;
        dependency.fromAssetId = matId;
        dependency.toAssetId = role.assetId;
        dependency.usage = role.usage;
        manifest.dependencies.push_back(dependency);
    }

    auto writeResult = duct::asset_manifest_io::WriteManifestToJson(manifest);
    ASSERT_TRUE(writeResult.IsOk()) << writeResult.GetError().Message();
    auto jsonBytes = std::move(writeResult).Unwrap();
    auto jsonText = BytesToString(jsonBytes);
    EXPECT_TRUE(jsonText.find("normal_texture") != std::string::npos);
    EXPECT_TRUE(jsonText.find("metallic_roughness") != std::string::npos);
    EXPECT_TRUE(jsonText.find("emissive_texture") != std::string::npos);

    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(jsonBytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto parsed = std::move(parseResult).Unwrap();
    EXPECT_TRUE(parsed.assets.size() == manifest.assets.size());
    EXPECT_TRUE(parsed.dependencies.size() == roles.size());
}

// JU3: Roundtrip null root
TEST(AssetManifestJson, RoundtripNullRoot) {
    AssetManifest manifest;
    manifest.rootMeshAssetId = AssetId::Null();

    ManifestEntry mesh;
    mesh.assetId = ParseTestAssetId(kMeshIdText);
    mesh.artifactId = MakeTestArtifactId(0x1000000000008000ULL, 0x8000000000000001ULL);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto writeResult = duct::asset_manifest_io::WriteManifestToJson(manifest);
    ASSERT_TRUE(writeResult.IsOk());
    auto jsonBytes = std::move(writeResult).Unwrap();

    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(jsonBytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto parsed = std::move(parseResult).Unwrap();

    EXPECT_TRUE(parsed.rootMeshAssetId.IsNull());
}

// JU4: Not valid JSON rejected
TEST(AssetManifestJson, NotValidJson) {
    auto bytes = MakeBytes("not json");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// JU4b: Empty JSON rejected without entering parser on a null byte range
TEST(AssetManifestJson, EmptyJsonRejected) {
    std::vector<std::byte> bytes;
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// JU5: Type coercion: string version rejected
TEST(AssetManifestJson, StringVersionRejected) {
    auto bytes = MakeBytes(
        R"({"manifestVersion":"abc","rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// JU5b: Manifest v1 is rejected instead of silently migrated.
TEST(AssetManifestJson, V1Rejected) {
    auto bytes = MakeBytes(
        R"({"manifestVersion":1,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// JU5b2: Manifest v2 is rejected; the public .ductmanifest contract is v3.
TEST(AssetManifestJson, V2Rejected) {
    auto bytes = MakeBytes(
        R"({"manifestVersion":2,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// JU5c: Manifest v3 rejects entries without artifactId.
TEST(AssetManifestJson, V3MissingArtifactIdRejected) {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// JU6: Type coercion: numeric AssetId rejected
TEST(AssetManifestJson, NumericAssetIdRejected) {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":123,"artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// JU6b: Missing slot rejected
TEST(AssetManifestJson, MissingSlotRejected) {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh"}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// JU6c: Type coercion: slot as string rejected
TEST(AssetManifestJson, StringSlotRejected) {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":"0"}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// JU6d: Negative slot rejected
TEST(AssetManifestJson, NegativeSlotRejected) {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":-1}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// JU6e: Slot above uint32_t max rejected
TEST(AssetManifestJson, SlotAboveUint32MaxRejected) {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":4294967296}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// JU6f: Float slot rejected
TEST(AssetManifestJson, FloatSlotRejected) {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":1.5}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// JU7: Type coercion: assets as integer rejected
TEST(AssetManifestJson, AssetsIntegerRejected) {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":42})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// JU8: Missing version rejected
TEST(AssetManifestJson, MissingVersionRejected) {
    auto bytes = MakeBytes(
        R"({"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// JU9: Missing assets rejected
TEST(AssetManifestJson, MissingAssetsRejected) {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788"})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// JU10: Missing dependencies defaults to empty
TEST(AssetManifestJson, MissingDepsDefaultsEmpty) {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsOk());
    auto manifest = std::move(result).Unwrap();
    EXPECT_TRUE(manifest.dependencies.empty());
}

// JU11: Compact 32-hex AssetIds are legacy v1 data and must be rejected.
TEST(AssetManifestJson, CompactAssetIdRejected) {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"0123456789abcdef1122334455667788","assets":[{"assetId":"0123456789abcdef1122334455667788","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// JU11b: Malformed canonical UUID rejected
TEST(AssetManifestJson, MalformedUuidRejected) {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-33445566778g","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// JU12: Writer emits canonical UUID strings and integer slots.
TEST(AssetManifestJson, WriterScalarFields) {
    AssetManifest manifest;

    auto meshId = MakeTestAssetId(0xABCDEF0123456789ULL, 0x9876543210FEDCBAULL);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.artifactId = MakeTestArtifactId(0x1000000000008000ULL, 0x8000000000000001ULL);
    mesh.typeName =
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::asset_kind_ids::kMesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto writeResult = duct::asset_manifest_io::WriteManifestToJson(manifest);
    ASSERT_TRUE(writeResult.IsOk());
    auto jsonStr = BytesToString(std::move(writeResult).Unwrap());

    EXPECT_TRUE(jsonStr.find("abcdef01-2345-6789-9876-543210fedcba") != std::string::npos);
    EXPECT_TRUE(jsonStr.find("ABCDEF01234567899876543210FEDCBA") == std::string::npos);
    EXPECT_TRUE(jsonStr.find("\"slot\":0") != std::string::npos ||
                jsonStr.find("\"slot\": 0") != std::string::npos);
}

// JU13: Unknown fields ignored
TEST(AssetManifestJson, UnknownFieldsIgnored) {
    const auto* json =
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","extraTop":"ignored","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0,"extraEntry":42}],"dependencies":[],"anotherExtra":true})";
    auto bytes = MakeBytes(json);
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(result.IsOk());
    auto manifest = std::move(result).Unwrap();
    EXPECT_TRUE(manifest.manifestVersion == 3);
    EXPECT_TRUE(manifest.assets.size() == 1);
    EXPECT_TRUE(manifest.assets[0].path == "model.ductmesh");
}

TEST(AssetManifestJson, RegisteredKindIdentitiesRoundTripByteForByte) {
    const auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"00000000-0000-0000-0000-000000000000","assets":[{"assetId":"00000000-0000-0001-0000-000000000001","artifactId":"00000000-0000-0002-0000-000000000001","typeName":"duct.resource.MeshResource","path":"asset_1.ductmesh","kind":"mesh","slot":0)"
        R"(},{"assetId":"00000000-0000-0001-0000-000000000002","artifactId":"00000000-0000-0002-0000-000000000002","typeName":"duct.resource.MaterialResource","path":"asset_2.ductmat","kind":"material","slot":0)"
        R"(},{"assetId":"00000000-0000-0001-0000-000000000003","artifactId":"00000000-0000-0002-0000-000000000003","typeName":"duct.resource.TextureResource","path":"asset_3.ducttex","kind":"albedo_texture","slot":0)"
        R"(},{"assetId":"00000000-0000-0001-0000-000000000004","artifactId":"00000000-0000-0002-0000-000000000004","typeName":"duct.resource.TextureResource","path":"asset_4.ducttex","kind":"normal_texture","slot":0)"
        R"(},{"assetId":"00000000-0000-0001-0000-000000000005","artifactId":"00000000-0000-0002-0000-000000000005","typeName":"duct.resource.TextureResource","path":"asset_5.ducttex","kind":"metallic_roughness_texture","slot":0)"
        R"(},{"assetId":"00000000-0000-0001-0000-000000000006","artifactId":"00000000-0000-0002-0000-000000000006","typeName":"duct.resource.TextureResource","path":"asset_6.ducttex","kind":"emissive_texture","slot":0)"
        R"(},{"assetId":"00000000-0000-0001-0000-000000000007","artifactId":"00000000-0000-0002-0000-000000000007","typeName":"duct.resource.TextureResource","path":"asset_7.ducttex","kind":"builtin_texture","slot":0)"
        R"(},{"assetId":"00000000-0000-0001-0000-000000000008","artifactId":"00000000-0000-0002-0000-000000000008","typeName":"duct.resource.EnvironmentResource","path":"asset_8.ductenv","kind":"environment_map","slot":0)"
        R"(},{"assetId":"00000000-0000-0001-0000-000000000009","artifactId":"00000000-0000-0002-0000-000000000009","typeName":"duct.resource.TextureResource","path":"asset_9.ducttex","kind":"occlusion_texture","slot":0}],"dependencies":[]})");
    const auto before = bytes;
    auto parsed = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(parsed.IsOk()) << parsed.GetError().Message();
    auto written = duct::asset_manifest_io::WriteManifestToJson(parsed.Unwrap());
    ASSERT_TRUE(written.IsOk()) << written.GetError().Message();
    EXPECT_EQ(written.Unwrap(), before);
    EXPECT_EQ(bytes, before);
}

TEST(AssetManifestJson, ExplicitRegistryFlowsThroughCodecValidationAndMount) {
    using namespace duct::resource;
    AssetKindRegistry kinds;
    const AssetKindId id{"fixture.mesh"};
    ASSERT_TRUE(kinds
                    .Register({id, "Fixture Mesh", ".ductmesh",
                               std::string(Traits<MeshResource>::GetTypeName()),
                               Traits<MeshResource>::GetTypeHash(), "fixture_mesh"})
                    .IsOk());
    kinds.Freeze();
    AssetManifest manifest;
    ManifestEntry entry;
    entry.assetId = {1, 2};
    entry.artifactId = {3, 4};
    entry.kind = id;
    entry.path = "fixture.ductmesh";
    entry.typeName = Traits<MeshResource>::GetTypeName();
    manifest.assets.push_back(entry);
    auto bytes = duct::asset_manifest_io::WriteManifestToJson(manifest, kinds);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    EXPECT_TRUE(duct::asset_manifest_io::ParseManifestFromJson(bytes.Unwrap()).IsErr());
    auto parsed = duct::asset_manifest_io::ParseManifestFromJson(bytes.Unwrap(), kinds);
    ASSERT_TRUE(parsed.IsOk()) << parsed.GetError().Message();
    EXPECT_EQ(parsed.Unwrap().assets.front().kind, id);
    AssetRegistry assets;
    auto mounted = MountAssetManifest(parsed.Unwrap(), assets, {.virtualRoot = "/fixtures"}, kinds);
    ASSERT_TRUE(mounted.IsOk()) << mounted.GetError().Message();
    EXPECT_EQ(mounted.Unwrap().registeredCount, 1u);
    EXPECT_EQ(mounted.Unwrap().assets.front().typeHash, Traits<MeshResource>::GetTypeHash());
    entry.kind = AssetKindId{"unregistered"};
    manifest.assets.front() = entry;
    EXPECT_TRUE(duct::asset_manifest_io::WriteManifestToJson(manifest, kinds).IsErr());
}
