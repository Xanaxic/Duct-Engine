#include "tools/asset_database/asset_database.h"

#include "engine/core/hash/sha256.h"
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

[[nodiscard]] auto SourceHash(std::string_view text = "source") -> duct::core::Sha256Digest {
    const auto bytes = MakeBytes(text);
    return duct::core::Sha256(std::span<const std::byte>{bytes.data(), bytes.size()});
}

[[nodiscard]] auto ParseTestAssetId(std::string_view text) -> duct::core::AssetId {
    auto result = duct::core::ParseAssetId(text);
    assert(result.IsOk());
    return std::move(result).Unwrap();
}

[[nodiscard]] auto ExpectedArtifactIdText(
    duct::core::AssetId assetId,
    const duct::core::Sha256Digest& sourceContentHash,
    std::string_view subassetKey,
    std::string_view importerProfile = "gltf-default-v1",
    std::string_view platform = "pc",
    std::string_view format = "ductmesh.v1") -> std::string {
    return duct::core::FormatGuid(duct::core::DeriveArtifactId(
        duct::core::ArtifactIdentityInput{.assetId = assetId,
                                          .sourceContentHash = sourceContentHash,
                                          .importerProfile = importerProfile,
                                          .subassetKey = subassetKey,
                                          .platform = platform,
                                          .format = format}));
}

[[nodiscard]] auto RecordMeshArtifact(duct::asset_database::AssetDatabase& database,
                                      duct::core::AssetId assetId,
                                      const std::filesystem::path& outputPath,
                                      std::string_view sourceText = "source",
                                      std::string_view profile = "gltf-default-v1")
    -> duct::core::ArtifactId {
    auto result = database.RecordArtifact(assetId, SourceHash(sourceText), std::string(profile),
                                          "pc", "ductmesh.v1", outputPath);
    assert(result.IsOk());
    return std::move(result).Unwrap();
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

static void TestMoveSourceAndMetaUpdatesLocatorForExistingDb() {
    auto tempDir = MakeTempDir("asset_db_move_stability");
    auto oldSourcePath = tempDir.Subpath("old/source.glb");
    auto newSourcePath = tempDir.Subpath("new/source_renamed.glb");
    WriteTextFile(oldSourcePath, "source");

    auto databaseResult = duct::asset_database::CreateAssetDatabase(tempDir.Path());
    assert(databaseResult.IsOk());
    auto database = std::move(databaseResult).Unwrap();

    auto firstResult = database.FindOrCreateAsset(
        oldSourcePath, duct::resource::ManifestAssetKind::Mesh, 0, MeshTypeName(),
        tempDir.Subpath("old_output.ductmesh"));
    assert(firstResult.IsOk());
    const auto firstId = std::move(firstResult).Unwrap();
    const auto firstArtifactId =
        RecordMeshArtifact(database, firstId, tempDir.Subpath("old_output.ductmesh"));
    assert(!firstArtifactId.IsNull());

    std::filesystem::create_directories(newSourcePath.parent_path());
    std::filesystem::rename(oldSourcePath, newSourcePath);
    std::filesystem::rename(duct::asset_database::SourceMetaPathFor(oldSourcePath),
                            duct::asset_database::SourceMetaPathFor(newSourcePath));

    auto secondResult = database.FindOrCreateAsset(
        newSourcePath, duct::resource::ManifestAssetKind::Mesh, 0, MeshTypeName(),
        tempDir.Subpath("new_output.ductmesh"));
    assert(secondResult.IsOk());
    const auto secondId = std::move(secondResult).Unwrap();
    assert(secondId == firstId);
    assert(database.GetEntries().size() == 1);
    assert(database.GetEntries()[0].sourcePath == "new/source_renamed.glb");
    assert(database.GetEntries()[0].latestOutputPath == "new_output.ductmesh");
}

static void TestJsonRoundtripPreservesV3Index() {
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
    const auto artifactId = RecordMeshArtifact(database, assetId, tempDir.Subpath("mesh.ductmesh"));

    auto writeResult = duct::asset_database::WriteAssetDatabaseToJson(database);
    assert(writeResult.IsOk());
    auto bytes = std::move(writeResult).Unwrap();

    const std::string jsonText(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    assert(jsonText.find("\"schemaVersion\": 3") != std::string::npos);
    assert(jsonText.find(duct::core::FormatGuid(assetId)) != std::string::npos);
    assert(jsonText.find(tempDir.Path().generic_string()) == std::string::npos);
    assert(jsonText.find("source.glb") != std::string::npos);
    assert(jsonText.find("latestOutputPath") != std::string::npos);
    assert(jsonText.find("\"artifactId\"") != std::string::npos);
    assert(jsonText.find(duct::core::FormatGuid(artifactId)) != std::string::npos);
    assert(jsonText.find("\"sourceContentHash\"") != std::string::npos);
    assert(jsonText.find("\"importerProfile\": \"gltf-default-v1\"") != std::string::npos);
    assert(jsonText.find("\"platform\": \"pc\"") != std::string::npos);
    assert(jsonText.find("\"format\": \"ductmesh.v1\"") != std::string::npos);

    auto parseResult = duct::asset_database::ParseAssetDatabaseFromJson(bytes);
    assert(parseResult.IsOk());
    auto parsed = std::move(parseResult).Unwrap();
    assert(parsed.GetEntries().size() == 1);
    assert(parsed.GetEntries()[0].assetId == assetId);
    assert(parsed.GetEntries()[0].artifactId == artifactId);
    assert(parsed.GetEntries()[0].sourceContentHash == SourceHash());
}

static void TestRecordArtifactSensitivityKeepsAssetIdStable() {
    auto tempDir = MakeTempDir("asset_db_artifact_sensitivity");
    auto sourcePath = tempDir.Subpath("source.glb");
    WriteTextFile(sourcePath, "source");

    auto databaseResult = duct::asset_database::CreateAssetDatabase(tempDir.Path());
    assert(databaseResult.IsOk());
    auto database = std::move(databaseResult).Unwrap();

    auto assetResult = database.FindOrCreateAsset(sourcePath, duct::resource::ManifestAssetKind::Mesh,
                                                  0, MeshTypeName(), tempDir.Subpath("mesh.ductmesh"));
    assert(assetResult.IsOk());
    const auto assetId = std::move(assetResult).Unwrap();

    const auto first = RecordMeshArtifact(database, assetId, tempDir.Subpath("mesh.ductmesh"));
    const auto changedProfile =
        RecordMeshArtifact(database, assetId, tempDir.Subpath("mesh.ductmesh"), "source", "custom");
    const auto changedSource =
        RecordMeshArtifact(database, assetId, tempDir.Subpath("mesh.ductmesh"), "source2");

    assert(changedProfile != first);
    assert(changedSource != first);
    assert(database.GetEntries()[0].assetId == assetId);
}

static void TestV1AssetDatabaseRejected() {
    auto bytes = MakeBytes(
        R"({"schemaVersion":1,"assets":[)"
        R"({"assetId":"550e8400-e29b-41d4-a716-446655440000","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"typeName":"duct.resource.MeshResource","latestOutputPath":"generated/a.ductmesh"}]})");
    auto result = duct::asset_database::ParseAssetDatabaseFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestLegacySchema2AssetDatabaseRejected() {
    auto bytes = MakeBytes(
        R"({"schemaVersion":2,"assets":[)"
        R"({"assetId":"550e8400-e29b-41d4-a716-446655440000","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"subassetKey":"","typeName":"duct.resource.MeshResource","latestOutputPath":"generated/a.ductmesh"}]})");
    auto result = duct::asset_database::ParseAssetDatabaseFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestDuplicateSourceSubassetRejected() {
    const auto firstAssetId = ParseTestAssetId("550e8400-e29b-41d4-a716-446655440000");
    const auto secondAssetId = ParseTestAssetId("550e8400-e29b-41d4-a716-446655440001");
    const auto sourceHash = SourceHash();
    const auto sourceHashText = duct::core::FormatSha256Hex(sourceHash);
    const auto firstArtifactId = ExpectedArtifactIdText(firstAssetId, sourceHash, "");
    const auto secondArtifactId = ExpectedArtifactIdText(secondAssetId, sourceHash, "");

    auto bytes = MakeBytes(
        std::string(R"({"schemaVersion":3,"assets":[)") +
        R"({"assetId":")" + duct::core::FormatGuid(firstAssetId) +
        R"(","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"subassetKey":"","typeName":")" +
        MeshTypeName() +
        R"(","latestOutputPath":"generated/a.ductmesh","artifactId":")" + firstArtifactId +
        R"(","sourceContentHash":")" + sourceHashText +
        R"(","importerProfile":"gltf-default-v1","platform":"pc","format":"ductmesh.v1"},)" +
        R"({"assetId":")" + duct::core::FormatGuid(secondAssetId) +
        R"(","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"subassetKey":"","typeName":")" +
        MeshTypeName() +
        R"(","latestOutputPath":"generated/b.ductmesh","artifactId":")" + secondArtifactId +
        R"(","sourceContentHash":")" + sourceHashText +
        R"(","importerProfile":"gltf-default-v1","platform":"pc","format":"ductmesh.v1"}]})");
    auto result = duct::asset_database::ParseAssetDatabaseFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestArtifactIdMismatchRejected() {
    const auto assetId = ParseTestAssetId("550e8400-e29b-41d4-a716-446655440000");
    const auto sourceHash = SourceHash();
    const auto badArtifactId =
        duct::core::FormatGuid(duct::core::ArtifactId{0x1111111111111111ULL,
                                                      0x9111111111111111ULL});
    assert(badArtifactId != ExpectedArtifactIdText(assetId, sourceHash, ""));

    auto bytes = MakeBytes(
        std::string(R"({"schemaVersion":3,"assets":[)") +
        R"({"assetId":")" + duct::core::FormatGuid(assetId) +
        R"(","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"subassetKey":"","typeName":")" +
        MeshTypeName() +
        R"(","latestOutputPath":"generated/a.ductmesh","artifactId":")" + badArtifactId +
        R"(","sourceContentHash":")" + duct::core::FormatSha256Hex(sourceHash) +
        R"(","importerProfile":"gltf-default-v1","platform":"pc","format":"ductmesh.v1"}]})");

    auto result = duct::asset_database::ParseAssetDatabaseFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
    assert(std::string(result.GetMessage()).find("artifactId") != std::string::npos);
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
    TestMoveSourceAndMetaUpdatesLocatorForExistingDb();
    TestJsonRoundtripPreservesV3Index();
    TestRecordArtifactSensitivityKeepsAssetIdStable();
    TestV1AssetDatabaseRejected();
    TestLegacySchema2AssetDatabaseRejected();
    TestDuplicateSourceSubassetRejected();
    TestArtifactIdMismatchRejected();
    TestSourceMetaGoldenRead();
    TestSourceMetaUnknownVersionRejected();
    TestSourceMetaChecksumMismatchRejected();
    return 0;
}
