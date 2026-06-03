#include "tools/asset_database/asset_database.h"

#include "engine/core/identity/artifact_id.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "tests/shared/temp_dir.h"

#include <cassert>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

[[nodiscard]] auto MakeBytes(std::string_view text) -> std::vector<std::byte> {
    std::vector<std::byte> bytes(text.size());
    std::memcpy(bytes.data(), text.data(), text.size());
    return bytes;
}

[[nodiscard]] auto MakeTempDir(std::string_view label) -> duct::tests::TempDir {
    auto result = duct::tests::TempDir::Create(label);
    assert(result.IsOk());
    return std::move(result).Unwrap();
}

void WriteTextFile(const std::filesystem::path& path, std::string_view text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    assert(file);
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    assert(file.good());
}

[[nodiscard]] auto MeshTypeName() -> std::string {
    return std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
}

[[nodiscard]] auto MaterialTypeName() -> std::string {
    return std::string(
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName());
}

} // namespace

static void TestAssetIdAndArtifactIdAreStrongTypes() {
    static_assert(sizeof(duct::core::AssetId) == 16);
    static_assert(sizeof(duct::core::ArtifactId) == 16);
    static_assert(!std::is_convertible_v<duct::core::ArtifactId, duct::core::AssetId>);
    static_assert(!std::is_convertible_v<duct::core::AssetId, duct::core::ArtifactId>);
}

static void TestFindOrCreateReusesSidecarIdForSameSource() {
    auto tempDir = MakeTempDir("asset_db_stable");
    auto sourcePath = tempDir.Subpath("source.glb");
    WriteTextFile(sourcePath, "source");

    auto databaseResult = duct::asset_database::CreateAssetDatabase(tempDir.Path());
    assert(databaseResult.IsOk());
    auto database = std::move(databaseResult).Unwrap();

    auto firstResult = database.FindOrCreateAsset(sourcePath, duct::resource::ManifestAssetKind::Mesh,
                                                  0, MeshTypeName(), tempDir.Subpath("a.ductmesh"));
    assert(firstResult.IsOk());
    const auto firstId = std::move(firstResult).Unwrap();
    assert(!firstId.IsNull());

    auto secondResult = database.FindOrCreateAsset(sourcePath, duct::resource::ManifestAssetKind::Mesh,
                                                   0, MeshTypeName(), tempDir.Subpath("a.ductmesh"));
    assert(secondResult.IsOk());
    const auto secondId = std::move(secondResult).Unwrap();
    assert(secondId == firstId);
    assert(database.GetEntries().size() == 1);
    assert(std::filesystem::exists(duct::asset_database::SourceMetaPathFor(sourcePath)));
}

static void TestDifferentOutputPathKeepsAssetId() {
    auto tempDir = MakeTempDir("asset_db_output_metadata");
    auto sourcePath = tempDir.Subpath("source.glb");
    WriteTextFile(sourcePath, "source");

    auto databaseResult = duct::asset_database::CreateAssetDatabase(tempDir.Path());
    assert(databaseResult.IsOk());
    auto database = std::move(databaseResult).Unwrap();

    auto firstResult = database.FindOrCreateAsset(
        sourcePath, duct::resource::ManifestAssetKind::Mesh, 0, MeshTypeName(),
        tempDir.Subpath("out_a/mesh.ductmesh"));
    auto secondResult = database.FindOrCreateAsset(
        sourcePath, duct::resource::ManifestAssetKind::Mesh, 0, MeshTypeName(),
        tempDir.Subpath("out_b/mesh.ductmesh"));

    assert(firstResult.IsOk());
    assert(secondResult.IsOk());
    const auto firstId = std::move(firstResult).Unwrap();
    const auto secondId = std::move(secondResult).Unwrap();
    assert(firstId == secondId);
    assert(database.GetEntries().size() == 1);
    assert(database.GetEntries()[0].latestOutputPath == "out_b/mesh.ductmesh");
}

static void TestDifferentKindOrSlotGetsSubassetIds() {
    auto tempDir = MakeTempDir("asset_db_subassets");
    auto sourcePath = tempDir.Subpath("source.glb");
    WriteTextFile(sourcePath, "source");

    auto databaseResult = duct::asset_database::CreateAssetDatabase(tempDir.Path());
    assert(databaseResult.IsOk());
    auto database = std::move(databaseResult).Unwrap();
    auto meshResult = database.FindOrCreateAsset(sourcePath, duct::resource::ManifestAssetKind::Mesh,
                                                 0, MeshTypeName(), tempDir.Subpath("mesh.ductmesh"));
    auto materialResult = database.FindOrCreateAsset(
        sourcePath, duct::resource::ManifestAssetKind::Material, 0, MaterialTypeName(),
        tempDir.Subpath("material.ductmaterial"));
    auto slotResult = database.FindOrCreateAsset(
        sourcePath, duct::resource::ManifestAssetKind::Material, 1, MaterialTypeName(),
        tempDir.Subpath("material_1.ductmaterial"));

    assert(meshResult.IsOk());
    assert(materialResult.IsOk());
    assert(slotResult.IsOk());
    const auto meshId = std::move(meshResult).Unwrap();
    const auto materialId = std::move(materialResult).Unwrap();
    const auto slotId = std::move(slotResult).Unwrap();
    assert(meshId != materialId);
    assert(materialId != slotId);
    assert(database.GetEntries().size() == 3);

    auto metaResult = duct::asset_database::LoadSourceMeta(sourcePath);
    assert(metaResult.IsOk());
    auto meta = std::move(metaResult).Unwrap();
    assert(meta.assetId == meshId);
    assert(meta.subassets.at("material:0") == materialId);
    assert(meta.subassets.at("material:1") == slotId);
}

static void TestDbRebuildKeepsSidecarAssetId() {
    auto tempDir = MakeTempDir("asset_db_rebuild");
    auto sourcePath = tempDir.Subpath("source.glb");
    WriteTextFile(sourcePath, "source");

    auto firstDatabaseResult = duct::asset_database::CreateAssetDatabase(tempDir.Path());
    assert(firstDatabaseResult.IsOk());
    auto firstDatabase = std::move(firstDatabaseResult).Unwrap();
    auto firstIdResult = firstDatabase.FindOrCreateAsset(
        sourcePath, duct::resource::ManifestAssetKind::Mesh, 0, MeshTypeName(),
        tempDir.Subpath("first.ductmesh"));
    assert(firstIdResult.IsOk());
    const auto firstId = std::move(firstIdResult).Unwrap();

    auto rebuiltDatabaseResult = duct::asset_database::CreateAssetDatabase(tempDir.Path());
    assert(rebuiltDatabaseResult.IsOk());
    auto rebuiltDatabase = std::move(rebuiltDatabaseResult).Unwrap();
    auto rebuiltIdResult = rebuiltDatabase.FindOrCreateAsset(
        sourcePath, duct::resource::ManifestAssetKind::Mesh, 0, MeshTypeName(),
        tempDir.Subpath("rebuilt.ductmesh"));
    assert(rebuiltIdResult.IsOk());
    assert(std::move(rebuiltIdResult).Unwrap() == firstId);
}

static void TestJsonRoundtripPreservesV2Index() {
    auto tempDir = MakeTempDir("asset_db_roundtrip");
    auto sourcePath = tempDir.Subpath("source.glb");
    WriteTextFile(sourcePath, "source");

    auto databaseResult = duct::asset_database::CreateAssetDatabase(tempDir.Path());
    assert(databaseResult.IsOk());
    auto database = std::move(databaseResult).Unwrap();
    auto idResult = database.FindOrCreateAsset(sourcePath, duct::resource::ManifestAssetKind::Mesh,
                                               0, MeshTypeName(), tempDir.Subpath("mesh.ductmesh"));
    assert(idResult.IsOk());
    const auto assetId = std::move(idResult).Unwrap();

    auto writeResult = duct::asset_database::WriteAssetDatabaseToJson(database);
    assert(writeResult.IsOk());
    auto bytes = std::move(writeResult).Unwrap();

    const std::string jsonText(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    assert(jsonText.find("\"schemaVersion\": 2") != std::string::npos);
    assert(jsonText.find(duct::core::FormatGuid(assetId)) != std::string::npos);
    assert(jsonText.find(tempDir.Path().generic_string()) == std::string::npos);
    assert(jsonText.find("source.glb") != std::string::npos);
    assert(jsonText.find("latestOutputPath") != std::string::npos);

    auto parseResult = duct::asset_database::ParseAssetDatabaseFromJson(bytes);
    assert(parseResult.IsOk());
    auto parsed = std::move(parseResult).Unwrap();
    assert(parsed.GetEntries().size() == 1);
    assert(parsed.GetEntries()[0].assetId == assetId);
}

static void TestV1AssetDatabaseRejected() {
    auto bytes = MakeBytes(
        R"({"schemaVersion":1,"assets":[)"
        R"({"assetId":"550e8400-e29b-41d4-a716-446655440000","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"typeName":"duct.resource.MeshResource","latestOutputPath":"generated/a.ductmesh"}]})");
    auto result = duct::asset_database::ParseAssetDatabaseFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestDuplicateSourceSubassetRejected() {
    auto bytes = MakeBytes(
        R"({"schemaVersion":2,"assets":[)"
        R"({"assetId":"550e8400-e29b-41d4-a716-446655440000","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"subassetKey":"","typeName":"duct.resource.MeshResource","latestOutputPath":"generated/a.ductmesh"},)"
        R"({"assetId":"550e8400-e29b-41d4-a716-446655440001","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"subassetKey":"","typeName":"duct.resource.MeshResource","latestOutputPath":"generated/b.ductmesh"}]})");
    auto result = duct::asset_database::ParseAssetDatabaseFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestSourceMetaGoldenRead() {
    auto tempDir = MakeTempDir("source_meta_golden");
    auto sourcePath = tempDir.Subpath("asset.glb");
    WriteTextFile(sourcePath, "source");
    WriteTextFile(duct::asset_database::SourceMetaPathFor(sourcePath),
                  R"({"metaVersion":1,"assetId":"550e8400-e29b-41d4-a716-446655440000","subassets":{"albedo:0":"550e8400-e29b-41d4-a716-446655440002","material:0":"550e8400-e29b-41d4-a716-446655440001"},"checksum":"crc32:808cf832"})");

    auto metaResult = duct::asset_database::LoadSourceMeta(sourcePath);
    assert(metaResult.IsOk());
    auto meta = std::move(metaResult).Unwrap();
    assert(duct::core::FormatGuid(meta.assetId) == "550e8400-e29b-41d4-a716-446655440000");
    assert(duct::core::FormatGuid(meta.subassets.at("material:0")) ==
           "550e8400-e29b-41d4-a716-446655440001");
}

static void TestSourceMetaUnknownVersionRejected() {
    auto tempDir = MakeTempDir("source_meta_version");
    auto sourcePath = tempDir.Subpath("asset.glb");
    WriteTextFile(sourcePath, "source");
    WriteTextFile(duct::asset_database::SourceMetaPathFor(sourcePath),
                  R"({"metaVersion":99,"assetId":"550e8400-e29b-41d4-a716-446655440000","subassets":{},"checksum":"crc32:00000000"})");
    auto result = duct::asset_database::LoadSourceMeta(sourcePath);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestSourceMetaChecksumMismatchRejected() {
    auto tempDir = MakeTempDir("source_meta_checksum");
    auto sourcePath = tempDir.Subpath("asset.glb");
    WriteTextFile(sourcePath, "source");
    WriteTextFile(duct::asset_database::SourceMetaPathFor(sourcePath),
                  R"({"metaVersion":1,"assetId":"550e8400-e29b-41d4-a716-446655440000","subassets":{},"checksum":"crc32:00000000"})");
    auto result = duct::asset_database::LoadSourceMeta(sourcePath);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

int main() {
    TestAssetIdAndArtifactIdAreStrongTypes();
    TestFindOrCreateReusesSidecarIdForSameSource();
    TestDifferentOutputPathKeepsAssetId();
    TestDifferentKindOrSlotGetsSubassetIds();
    TestDbRebuildKeepsSidecarAssetId();
    TestJsonRoundtripPreservesV2Index();
    TestV1AssetDatabaseRejected();
    TestDuplicateSourceSubassetRejected();
    TestSourceMetaGoldenRead();
    TestSourceMetaUnknownVersionRejected();
    TestSourceMetaChecksumMismatchRejected();
    return 0;
}
