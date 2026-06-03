#include "tools/asset_manifest_io/asset_manifest_json.h"

#include "engine/core/identity/artifact_id.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <cassert>
#include <cstddef>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using duct::core::AssetId;
using duct::core::ArtifactId;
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
    assert(result.IsOk());
    return std::move(result).Unwrap();
}

// JU2b: Manifest v3 requires and preserves artifactId.
static void TestRoundtripV3ArtifactIds() {
    AssetManifest manifest;
    manifest.manifestVersion = 3;

    auto meshId = ParseTestAssetId(kMeshIdText);
    auto meshArtifactId = MakeTestArtifactId(0xABCDEF0123456789ULL, 0x9876543210FEDCBAULL);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.artifactId = meshArtifactId;
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto writeResult = duct::asset_manifest_io::WriteManifestToJson(manifest);
    assert(writeResult.IsOk());
    auto jsonBytes = std::move(writeResult).Unwrap();
    auto jsonText =
        std::string(reinterpret_cast<const char*>(jsonBytes.data()), jsonBytes.size());
    assert(jsonText.find("\"artifactId\"") != std::string::npos);

    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(jsonBytes);
    assert(parseResult.IsOk());
    auto parsed = std::move(parseResult).Unwrap();

    assert(parsed.manifestVersion == 3);
    assert(parsed.assets.size() == 1);
    assert(parsed.assets[0].assetId == meshId);
    assert(parsed.assets[0].artifactId == meshArtifactId);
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
static void TestRoundtripMeshOnly() {
    AssetManifest manifest;

    auto meshId = ParseTestAssetId(kMeshIdText);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.artifactId = MakeTestArtifactId(0x1000000000008000ULL, 0x8000000000000001ULL);
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto writeResult = duct::asset_manifest_io::WriteManifestToJson(manifest);
    assert(writeResult.IsOk());
    auto jsonBytes = std::move(writeResult).Unwrap();

    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(jsonBytes);
    assert(parseResult.IsOk());
    auto parsed = std::move(parseResult).Unwrap();

    assert(parsed.manifestVersion == 3);
    assert(parsed.assets.size() == 1);
    assert(parsed.rootMeshAssetId == meshId);
    assert(parsed.assets[0].assetId == meshId);
    assert(!parsed.assets[0].artifactId.IsNull());
    assert(parsed.assets[0].path == "model.ductmesh");
    assert(parsed.assets[0].kind == duct::resource::ManifestAssetKind::Mesh);
    assert(parsed.assets[0].slot == 0);
}

// JU2: Roundtrip with deps
static void TestRoundtripWithDeps() {
    AssetManifest manifest;

    auto meshId = ParseTestAssetId(kMeshIdText);
    auto texId = ParseTestAssetId(kTextureIdText);
    auto matId = ParseTestAssetId(kMaterialIdText);

    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.artifactId = MakeTestArtifactId(0x1000000000008000ULL, 0x8000000000000001ULL);
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    ManifestEntry tex;
    tex.assetId = texId;
    tex.artifactId = MakeTestArtifactId(0x1000000000008000ULL, 0x8000000000000002ULL);
    tex.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
    tex.path = "model_0.ducttexture";
    tex.kind = duct::resource::ManifestAssetKind::AlbedoTexture;
    tex.slot = 0;
    manifest.assets.push_back(std::move(tex));

    ManifestEntry mat;
    mat.assetId = matId;
    mat.artifactId = MakeTestArtifactId(0x1000000000008000ULL, 0x8000000000000003ULL);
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

    auto writeResult = duct::asset_manifest_io::WriteManifestToJson(manifest);
    assert(writeResult.IsOk());
    auto jsonBytes = std::move(writeResult).Unwrap();

    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(jsonBytes);
    assert(parseResult.IsOk());
    auto parsed = std::move(parseResult).Unwrap();

    assert(parsed.assets.size() == 3);
    assert(parsed.dependencies.size() == 1);
    assert(parsed.dependencies[0].fromAssetId == matId);
    assert(parsed.dependencies[0].toAssetId == texId);
    assert(parsed.dependencies[0].usage == duct::resource::ManifestDependencyUsage::Albedo);
}

// JU3: Roundtrip null root
static void TestRoundtripNullRoot() {
    AssetManifest manifest;
    manifest.rootMeshAssetId = AssetId::Null();

    ManifestEntry mesh;
    mesh.assetId = ParseTestAssetId(kMeshIdText);
    mesh.artifactId = MakeTestArtifactId(0x1000000000008000ULL, 0x8000000000000001ULL);
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto writeResult = duct::asset_manifest_io::WriteManifestToJson(manifest);
    assert(writeResult.IsOk());
    auto jsonBytes = std::move(writeResult).Unwrap();

    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(jsonBytes);
    assert(parseResult.IsOk());
    auto parsed = std::move(parseResult).Unwrap();

    assert(parsed.rootMeshAssetId.IsNull());
}

// JU4: Not valid JSON rejected
static void TestNotValidJson() {
    auto bytes = MakeBytes("not json");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU4b: Empty JSON rejected without entering parser on a null byte range
static void TestEmptyJsonRejected() {
    std::vector<std::byte> bytes;
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU5: Type coercion: string version rejected
static void TestStringVersionRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":"abc","rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU5b: Manifest v1 is rejected instead of silently migrated.
static void TestV1Rejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":1,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU5b2: Manifest v2 is rejected; the public .ductmanifest contract is v3.
static void TestV2Rejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":2,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU5c: Manifest v3 rejects entries without artifactId.
static void TestV3MissingArtifactIdRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU6: Type coercion: numeric AssetId rejected
static void TestNumericAssetIdRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":123,"artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU6b: Missing slot rejected
static void TestMissingSlotRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh"}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU6c: Type coercion: slot as string rejected
static void TestStringSlotRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":"0"}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU6d: Negative slot rejected
static void TestNegativeSlotRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":-1}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU6e: Slot above uint32_t max rejected
static void TestSlotAboveUint32MaxRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":4294967296}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU6f: Float slot rejected
static void TestFloatSlotRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":1.5}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU7: Type coercion: assets as integer rejected
static void TestAssetsIntegerRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":42})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU8: Missing version rejected
static void TestMissingVersionRejected() {
    auto bytes = MakeBytes(
        R"({"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU9: Missing assets rejected
static void TestMissingAssetsRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788"})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU10: Missing dependencies defaults to empty
static void TestMissingDepsDefaultsEmpty() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsOk());
    auto manifest = std::move(result).Unwrap();
    assert(manifest.dependencies.empty());
}

// JU11: Compact 32-hex AssetIds are legacy v1 data and must be rejected.
static void TestCompactAssetIdRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"0123456789abcdef1122334455667788","assets":[{"assetId":"0123456789abcdef1122334455667788","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU11b: Malformed canonical UUID rejected
static void TestMalformedUuidRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","assets":[{"assetId":"01234567-89ab-cdef-1122-33445566778g","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU12: Writer emits canonical UUID strings and integer slots.
static void TestWriterScalarFields() {
    AssetManifest manifest;

    auto meshId = MakeTestAssetId(0xABCDEF0123456789ULL, 0x9876543210FEDCBAULL);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.artifactId = MakeTestArtifactId(0x1000000000008000ULL, 0x8000000000000001ULL);
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto writeResult = duct::asset_manifest_io::WriteManifestToJson(manifest);
    assert(writeResult.IsOk());
    auto jsonStr = BytesToString(std::move(writeResult).Unwrap());

    assert(jsonStr.find("abcdef01-2345-6789-9876-543210fedcba") != std::string::npos);
    assert(jsonStr.find("ABCDEF01234567899876543210FEDCBA") == std::string::npos);
    assert(jsonStr.find("\"slot\":0") != std::string::npos ||
           jsonStr.find("\"slot\": 0") != std::string::npos);
}

// JU13: Unknown fields ignored
static void TestUnknownFieldsIgnored() {
    const auto* json =
        R"({"manifestVersion":3,"rootMeshAssetId":"01234567-89ab-cdef-1122-334455667788","extraTop":"ignored","assets":[{"assetId":"01234567-89ab-cdef-1122-334455667788","artifactId":"10000000-0000-8000-8000-000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0,"extraEntry":42}],"dependencies":[],"anotherExtra":true})";
    auto bytes = MakeBytes(json);
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsOk());
    auto manifest = std::move(result).Unwrap();
    assert(manifest.manifestVersion == 3);
    assert(manifest.assets.size() == 1);
    assert(manifest.assets[0].path == "model.ductmesh");
}

int main() {
    TestRoundtripMeshOnly();
    TestRoundtripWithDeps();
    TestRoundtripV3ArtifactIds();
    TestRoundtripNullRoot();
    TestNotValidJson();
    TestEmptyJsonRejected();
    TestStringVersionRejected();
    TestV1Rejected();
    TestV2Rejected();
    TestV3MissingArtifactIdRejected();
    TestNumericAssetIdRejected();
    TestMissingSlotRejected();
    TestStringSlotRejected();
    TestNegativeSlotRejected();
    TestSlotAboveUint32MaxRejected();
    TestFloatSlotRejected();
    TestAssetsIntegerRejected();
    TestMissingVersionRejected();
    TestMissingAssetsRejected();
    TestMissingDepsDefaultsEmpty();
    TestCompactAssetIdRejected();
    TestMalformedUuidRejected();
    TestWriterScalarFields();
    TestUnknownFieldsIgnored();
    return 0;
}
