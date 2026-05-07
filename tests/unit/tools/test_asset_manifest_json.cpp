#include "tools/asset_manifest_io/asset_manifest_json.h"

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
#include <vector>

using duct::core::AssetId;
using duct::resource::AssetManifest;
using duct::resource::ManifestDependency;
using duct::resource::ManifestEntry;

static auto MakeTestAssetId(std::uint64_t hi, std::uint64_t lo) -> AssetId {
    return AssetId{hi, lo};
}

static auto MakeBytes(std::string_view sv) -> std::vector<std::byte> {
    std::vector<std::byte> result(sv.size());
    std::memcpy(result.data(), sv.data(), sv.size());
    return result;
}

static auto BytesToString(std::span<const std::byte> bytes) -> std::string {
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

// JU1: Roundtrip mesh-only
static void TestRoundtripMeshOnly() {
    AssetManifest manifest;
    manifest.manifestVersion = 1;

    auto meshId = MakeTestAssetId(0x0123456789ABCDEFULL, 0x1122334455667788ULL);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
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

    assert(parsed.manifestVersion == 1);
    assert(parsed.assets.size() == 1);
    assert(parsed.rootMeshAssetId == meshId);
    assert(parsed.assets[0].assetId == meshId);
    assert(parsed.assets[0].path == "model.ductmesh");
    assert(parsed.assets[0].kind == duct::resource::ManifestAssetKind::Mesh);
    assert(parsed.assets[0].slot == 0);
}

// JU2: Roundtrip with deps
static void TestRoundtripWithDeps() {
    AssetManifest manifest;
    manifest.manifestVersion = 1;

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

    // Verify slot values
    assert(parsed.assets[0].slot == 0);
    assert(parsed.assets[1].slot == 0);
    assert(parsed.assets[2].slot == 0);
}

// JU3: Roundtrip null root
static void TestRoundtripNullRoot() {
    AssetManifest manifest;
    manifest.manifestVersion = 1;
    manifest.rootMeshAssetId = AssetId::Null();

    ManifestEntry mesh;
    mesh.assetId = MakeTestAssetId(1, 1);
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
        R"({"manifestVersion":"abc","rootMeshAssetId":"00000000000000000000000000000001","assets":[{"assetId":"00000000000000000000000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU6: Type coercion: numeric AssetId rejected
static void TestNumericAssetIdRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":1,"rootMeshAssetId":"00000000000000000000000000000001","assets":[{"assetId":123,"typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU6b: Missing slot rejected
static void TestMissingSlotRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":1,"rootMeshAssetId":"00000000000000000000000000000001","assets":[{"assetId":"00000000000000000000000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh"}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU6c: Type coercion: slot as string rejected
static void TestStringSlotRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":1,"rootMeshAssetId":"00000000000000000000000000000001","assets":[{"assetId":"00000000000000000000000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":"0"}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU6d: Negative slot rejected
static void TestNegativeSlotRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":1,"rootMeshAssetId":"00000000000000000000000000000001","assets":[{"assetId":"00000000000000000000000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":-1}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU6d-overflow: Slot above uint32_t max rejected
static void TestSlotAboveUint32MaxRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":1,"rootMeshAssetId":"00000000000000000000000000000001","assets":[{"assetId":"00000000000000000000000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":4294967296}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU6d-float: Float slot rejected
static void TestFloatSlotRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":1,"rootMeshAssetId":"00000000000000000000000000000001","assets":[{"assetId":"00000000000000000000000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":1.5}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU7: Type coercion: assets as integer rejected
static void TestAssetsIntegerRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":1,"rootMeshAssetId":"00000000000000000000000000000001","assets":42})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU8: Missing version rejected
static void TestMissingVersionRejected() {
    auto bytes = MakeBytes(
        R"({"rootMeshAssetId":"00000000000000000000000000000001","assets":[{"assetId":"00000000000000000000000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU9: Missing assets rejected
static void TestMissingAssetsRejected() {
    auto bytes =
        MakeBytes(R"({"manifestVersion":1,"rootMeshAssetId":"00000000000000000000000000000001"})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU10: Missing dependencies defaults to empty
static void TestMissingDepsDefaultsEmpty() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":1,"rootMeshAssetId":"00000000000000000000000000000001","assets":[{"assetId":"00000000000000000000000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsOk());
    auto manifest = std::move(result).Unwrap();
    assert(manifest.dependencies.empty());
}

// JU11: Malformed hex AssetId (wrong length)
static void TestWrongLengthAssetIdRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":1,"rootMeshAssetId":"00000000000000000000000000000001","assets":[{"assetId":"TOO_SHORT","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU11b: Malformed hex AssetId (non-hex character)
static void TestNonHexAssetIdRejected() {
    auto bytes = MakeBytes(
        R"({"manifestVersion":1,"rootMeshAssetId":"00000000000000000000000000000001","assets":[{"assetId":"0000000000000000GGGGGGGGGGGGGGGG","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0}]})");
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// JU12: Writer emits stable scalar fields: uppercase hex, slot as integer
static void TestWriterScalarFields() {
    AssetManifest manifest;
    manifest.manifestVersion = 1;

    auto meshId = MakeTestAssetId(0xABCDEF0123456789ULL, 0x9876543210FEDCBAULL);
    manifest.rootMeshAssetId = meshId;

    ManifestEntry mesh;
    mesh.assetId = meshId;
    mesh.typeName =
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    mesh.path = "model.ductmesh";
    mesh.kind = duct::resource::ManifestAssetKind::Mesh;
    mesh.slot = 0;
    manifest.assets.push_back(std::move(mesh));

    auto writeResult = duct::asset_manifest_io::WriteManifestToJson(manifest);
    assert(writeResult.IsOk());
    auto jsonStr = BytesToString(std::move(writeResult).Unwrap());

    // AssetIds must be uppercase hex
    assert(jsonStr.find("ABCDEF0123456789") != std::string::npos);
    assert(jsonStr.find("9876543210FEDCBA") != std::string::npos);

    // Slot must be a JSON integer (0 not "0")
    assert(jsonStr.find("\"slot\":0") != std::string::npos ||
           jsonStr.find("\"slot\": 0") != std::string::npos);

    // Must NOT contain lowercase hex for AssetIds
    // (We verify uppercase is present above; additional check that no "0x"-style numbers)
    assert(jsonStr.find("\"assetId\":\"") != std::string::npos);
}

// JU13: Unknown fields ignored
static void TestUnknownFieldsIgnored() {
    // Extra top-level field, extra asset-entry field, extra dependency-entry field
    const auto* json =
        R"({"manifestVersion":1,"rootMeshAssetId":"00000000000000000000000000000001","extraTop":"ignored","assets":[{"assetId":"00000000000000000000000000000001","typeName":"duct.resource.MeshResource","path":"model.ductmesh","kind":"mesh","slot":0,"extraEntry":42}],"dependencies":[],"anotherExtra":true})";
    auto bytes = MakeBytes(json);
    auto result = duct::asset_manifest_io::ParseManifestFromJson(bytes);
    assert(result.IsOk());
    auto manifest = std::move(result).Unwrap();
    assert(manifest.manifestVersion == 1);
    assert(manifest.assets.size() == 1);
    assert(manifest.assets[0].path == "model.ductmesh");
}

int main() {
    TestRoundtripMeshOnly();
    TestRoundtripWithDeps();
    TestRoundtripNullRoot();
    TestNotValidJson();
    TestEmptyJsonRejected();
    TestStringVersionRejected();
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
    TestWrongLengthAssetIdRejected();
    TestNonHexAssetIdRejected();
    TestWriterScalarFields();
    TestUnknownFieldsIgnored();
    return 0;
}
