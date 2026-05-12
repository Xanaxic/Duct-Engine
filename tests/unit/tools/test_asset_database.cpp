#include "tools/asset_database/asset_database.h"

#include "engine/core/identity/guid.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <cassert>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

[[nodiscard]] auto MakeBytes(std::string_view text) -> std::vector<std::byte> {
    std::vector<std::byte> bytes(text.size());
    std::memcpy(bytes.data(), text.data(), text.size());
    return bytes;
}

[[nodiscard]] auto MakeTempDir(std::string_view suffix) -> std::filesystem::path {
    auto dir = std::filesystem::temp_directory_path() / ("duct_asset_db_" + std::string(suffix));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    return dir;
}

void WriteTextFile(const std::filesystem::path& path, std::string_view text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
}

} // namespace

static void TestFindOrCreateReusesStableIdForSameKey() {
    auto tempDir = MakeTempDir("stable");
    auto sourcePath = tempDir / "source.glb";
    auto outputPath = tempDir / "out" / "mesh.ductmesh";
    WriteTextFile(sourcePath, "source");

    auto databaseResult = duct::asset_database::CreateAssetDatabase(tempDir);
    assert(databaseResult.IsOk());
    auto database = std::move(databaseResult).Unwrap();
    auto firstResult = database.FindOrCreateAsset(
        sourcePath, duct::resource::ManifestAssetKind::Mesh, 0,
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()),
        outputPath);
    assert(firstResult.IsOk());
    auto firstId = std::move(firstResult).Unwrap();
    assert(!firstId.IsNull());

    auto secondResult = database.FindOrCreateAsset(
        sourcePath, duct::resource::ManifestAssetKind::Mesh, 0,
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()),
        outputPath);
    assert(secondResult.IsOk());
    auto secondId = std::move(secondResult).Unwrap();
    assert(secondId == firstId);
    assert(database.GetEntries().size() == 1);

    std::filesystem::remove_all(tempDir);
}

static void TestDifferentOutputPathGetsDifferentIds() {
    auto tempDir = MakeTempDir("different_output");
    auto sourcePath = tempDir / "source.glb";
    WriteTextFile(sourcePath, "source");

    auto databaseResult = duct::asset_database::CreateAssetDatabase(tempDir);
    assert(databaseResult.IsOk());
    auto database = std::move(databaseResult).Unwrap();
    auto firstResult = database.FindOrCreateAsset(
        sourcePath, duct::resource::ManifestAssetKind::Mesh, 0,
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()),
        tempDir / "out_a" / "mesh.ductmesh");
    auto secondResult = database.FindOrCreateAsset(
        sourcePath, duct::resource::ManifestAssetKind::Mesh, 0,
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()),
        tempDir / "out_b" / "mesh.ductmesh");

    assert(firstResult.IsOk());
    assert(secondResult.IsOk());
    auto firstId = std::move(firstResult).Unwrap();
    auto secondId = std::move(secondResult).Unwrap();
    assert(firstId != secondId);
    assert(database.GetEntries().size() == 2);

    std::filesystem::remove_all(tempDir);
}

static void TestDifferentKindOrSlotGetsDifferentIds() {
    auto tempDir = MakeTempDir("different");
    auto sourcePath = tempDir / "source.glb";
    WriteTextFile(sourcePath, "source");

    auto databaseResult = duct::asset_database::CreateAssetDatabase(tempDir);
    assert(databaseResult.IsOk());
    auto database = std::move(databaseResult).Unwrap();
    auto meshResult = database.FindOrCreateAsset(
        sourcePath, duct::resource::ManifestAssetKind::Mesh, 0,
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()),
        tempDir / "mesh.ductmesh");
    auto materialResult = database.FindOrCreateAsset(
        sourcePath, duct::resource::ManifestAssetKind::Material, 0,
        std::string(
            duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName()),
        tempDir / "material.ductmaterial");
    auto slotResult = database.FindOrCreateAsset(
        sourcePath, duct::resource::ManifestAssetKind::Mesh, 1,
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()),
        tempDir / "mesh_1.ductmesh");

    assert(meshResult.IsOk());
    assert(materialResult.IsOk());
    assert(slotResult.IsOk());
    auto meshId = std::move(meshResult).Unwrap();
    auto materialId = std::move(materialResult).Unwrap();
    auto slotId = std::move(slotResult).Unwrap();
    assert(meshId != materialId);
    assert(meshId != slotId);
    assert(database.GetEntries().size() == 3);

    std::filesystem::remove_all(tempDir);
}

static void TestJsonRoundtripPreservesIds() {
    auto tempDir = MakeTempDir("roundtrip");
    auto sourcePath = tempDir / "source.glb";
    WriteTextFile(sourcePath, "source");

    auto databaseResult = duct::asset_database::CreateAssetDatabase(tempDir);
    assert(databaseResult.IsOk());
    auto database = std::move(databaseResult).Unwrap();
    auto idResult = database.FindOrCreateAsset(
        sourcePath, duct::resource::ManifestAssetKind::Mesh, 0,
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()),
        tempDir / "mesh.ductmesh");
    assert(idResult.IsOk());
    auto assetId = std::move(idResult).Unwrap();

    auto writeResult = duct::asset_database::WriteAssetDatabaseToJson(database);
    assert(writeResult.IsOk());
    auto bytes = std::move(writeResult).Unwrap();

    const std::string jsonText(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    assert(jsonText.find(duct::core::FormatGuid(assetId)) != std::string::npos);
    assert(jsonText.find(tempDir.generic_string()) == std::string::npos);
    assert(jsonText.find("source.glb") != std::string::npos);
    assert(jsonText.find("mesh.ductmesh") != std::string::npos);

    auto parseResult = duct::asset_database::ParseAssetDatabaseFromJson(bytes);
    assert(parseResult.IsOk());
    auto parsed = std::move(parseResult).Unwrap();
    assert(parsed.GetEntries().size() == 1);
    assert(parsed.GetEntries()[0].assetId == assetId);

    std::filesystem::remove_all(tempDir);
}

static void TestDuplicateAssetIdRejected() {
    auto bytes = MakeBytes(
        R"({"schemaVersion":1,"assets":[)"
        R"({"assetId":"550e8400-e29b-41d4-a716-446655440000","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"typeName":"duct.resource.MeshResource","latestOutputPath":"generated/a.ductmesh"},)"
        R"({"assetId":"550e8400-e29b-41d4-a716-446655440000","sourcePath":"assets/b.glb","kind":"mesh","slot":0,"typeName":"duct.resource.MeshResource","latestOutputPath":"generated/b.ductmesh"}]})");
    auto result = duct::asset_database::ParseAssetDatabaseFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestDuplicateSourceKindSlotOutputRejected() {
    auto bytes = MakeBytes(
        R"({"schemaVersion":1,"assets":[)"
        R"({"assetId":"550e8400-e29b-41d4-a716-446655440000","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"typeName":"duct.resource.MeshResource","latestOutputPath":"generated/a.ductmesh"},)"
        R"({"assetId":"550e8400-e29b-41d4-a716-446655440001","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"typeName":"duct.resource.MeshResource","latestOutputPath":"generated/a.ductmesh"}]})");
    auto result = duct::asset_database::ParseAssetDatabaseFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestSameSourceKindSlotDifferentOutputAccepted() {
    auto bytes = MakeBytes(
        R"({"schemaVersion":1,"assets":[)"
        R"({"assetId":"550e8400-e29b-41d4-a716-446655440000","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"typeName":"duct.resource.MeshResource","latestOutputPath":"generated/a.ductmesh"},)"
        R"({"assetId":"550e8400-e29b-41d4-a716-446655440001","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"typeName":"duct.resource.MeshResource","latestOutputPath":"generated/b.ductmesh"}]})");
    auto result = duct::asset_database::ParseAssetDatabaseFromJson(bytes);
    assert(result.IsOk());
    auto database = std::move(result).Unwrap();
    assert(database.GetEntries().size() == 2);
}

static void TestKindTypeNameMismatchRejected() {
    auto bytes = MakeBytes(
        R"({"schemaVersion":1,"assets":[)"
        R"({"assetId":"550e8400-e29b-41d4-a716-446655440000","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"typeName":"duct.resource.TextureResource","latestOutputPath":"generated/a.ductmesh"}]})");
    auto result = duct::asset_database::ParseAssetDatabaseFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestMalformedGuidRejected() {
    auto bytes = MakeBytes(
        R"({"schemaVersion":1,"assets":[{"assetId":"550e8400e29b41d4a716446655440000","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"typeName":"duct.resource.MeshResource","latestOutputPath":"generated/a.ductmesh"}]})");
    auto result = duct::asset_database::ParseAssetDatabaseFromJson(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

int main() {
    TestFindOrCreateReusesStableIdForSameKey();
    TestDifferentOutputPathGetsDifferentIds();
    TestDifferentKindOrSlotGetsDifferentIds();
    TestJsonRoundtripPreservesIds();
    TestDuplicateAssetIdRejected();
    TestDuplicateSourceKindSlotOutputRejected();
    TestSameSourceKindSlotDifferentOutputAccepted();
    TestKindTypeNameMismatchRejected();
    TestMalformedGuidRejected();
    return 0;
}
