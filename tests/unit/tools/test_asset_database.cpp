#include "tools/asset_database/asset_database.h"
#include "tools/asset_database/reflection_bake_package.h"

#include "engine/core/hash/sha256.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tests/shared/temp_dir.h"

#include <array>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <optional>
#include <span>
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

TEST(ReflectionBakeRecipe, SharedByteBudgetAcceptsItsBoundaryAndRejectsTheNextByte) {
    const auto scene = duct::core::GenerateAssetIdV4();
    const auto probe = duct::core::GenerateSceneEntityIdV4();
    auto bytes =
        MakeBytes("{\"schemaVersion\":1,\"sourceScene\":\"" + duct::core::FormatGuid(scene) +
                  "\",\"probeId\":\"" + duct::core::FormatGuid(probe) + "\"}");
    bytes.resize(duct::asset_database::kMaxReflectionBakeRecipeBytes, std::byte{' '});
    auto inspected = duct::asset_database::InspectReflectionBakeRecipe(bytes);
    ASSERT_TRUE(inspected.IsOk()) << inspected.GetError().Message();
    EXPECT_EQ(inspected.Unwrap().sourceScene, scene);
    EXPECT_EQ(inspected.Unwrap().probeId, probe);
    bytes.push_back(std::byte{' '});
    auto oversized = duct::asset_database::InspectReflectionBakeRecipe(bytes);
    ASSERT_TRUE(oversized.IsErr());
    EXPECT_NE(oversized.GetError().Message().find("1 MiB"), std::string::npos);
}

TEST(ReflectionBakeRecipe, DamagedProvenanceCannotMasqueradeAsAnEmptyReferenceSet) {
    const auto header = "{\"schemaVersion\":1,\"sourceScene\":\"" +
                        duct::core::FormatGuid(duct::core::GenerateAssetIdV4()) +
                        "\",\"probeId\":\"" +
                        duct::core::FormatGuid(duct::core::GenerateSceneEntityIdV4()) + "\"";
    for (const auto& suffix :
         {",\"sourceAssets\":[]} ", ",\"sourceRevision\":\"r\",\"cubeSize\":2,\"samples\":4,"
                                    "\"sourceAssets\":[{\"assetId\":\"not-an-id\","
                                    "\"publishedPath\":\"/project-assets/input\"}]}"}) {
        SCOPED_TRACE(suffix);
        EXPECT_TRUE(
            duct::asset_database::InspectReflectionBakeRecipe(MakeBytes(header + suffix)).IsErr());
    }
}

[[nodiscard]] auto MakeTempDir(std::string_view label) -> std::optional<duct::tests::TempDir> {
    auto result = duct::tests::TempDir::Create(label);
    if (result.IsErr()) {
        ADD_FAILURE() << result.GetError().Message();
        return std::nullopt;
    }
    return std::move(result).Unwrap();
}

void WriteTextFile(const std::filesystem::path& path, std::string_view text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    EXPECT_TRUE(file);
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    EXPECT_TRUE(file.good());
}

void PublishMetadata(duct::asset_database::AssetDatabase& database) {
    for (const auto& update : database.SourceMetadataUpdates()) {
        auto written = duct::asset_database::WriteSourceMeta(update.sourcePath, update.metadata);
        ASSERT_TRUE(written.IsOk()) << written.GetError().Message();
    }
    database.ClearSourceMetadataUpdates();
}

[[nodiscard]] auto MeshTypeName() -> std::string {
    return std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
}

[[nodiscard]] auto MaterialTypeName() -> std::string {
    return std::string(duct::resource::Traits<duct::resource::MaterialResource>::GetTypeName());
}

[[nodiscard]] auto TextureTypeName() -> std::string {
    return std::string(duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
}

[[nodiscard]] auto SourceHash(std::string_view text = "source") -> duct::core::Sha256Digest {
    const auto bytes = MakeBytes(text);
    return duct::core::Sha256(std::span<const std::byte>{bytes.data(), bytes.size()});
}

[[nodiscard]] auto ParseTestAssetId(std::string_view text) -> duct::core::AssetId {
    auto result = duct::core::ParseAssetId(text);
    if (result.IsErr()) {
        ADD_FAILURE() << result.GetError().Message();
        return {};
    }
    return std::move(result).Unwrap();
}

[[nodiscard]] auto ExpectedArtifactIdText(duct::core::AssetId assetId,
                                          const duct::core::Sha256Digest& sourceContentHash,
                                          std::string_view subassetKey,
                                          std::string_view importerProfile = "gltf-default-v1",
                                          std::string_view platform = "pc",
                                          std::string_view format = "ductmesh.v2") -> std::string {
    return duct::core::FormatGuid(duct::core::DeriveArtifactId(
        duct::core::ArtifactIdentityInput{.assetId = assetId,
                                          .sourceContentHash = sourceContentHash,
                                          .importerProfile = importerProfile,
                                          .subassetKey = subassetKey,
                                          .platform = platform,
                                          .format = format}));
}

[[nodiscard]] auto
RecordMeshArtifact(duct::asset_database::AssetDatabase& database, duct::core::AssetId assetId,
                   const std::filesystem::path& outputPath, std::string_view sourceText = "source",
                   std::string_view profile = "gltf-default-v1") -> duct::core::ArtifactId {
    auto result = database.RecordArtifact(assetId, SourceHash(sourceText), std::string(profile),
                                          "pc", "ductmesh.v2", outputPath);
    if (result.IsErr()) {
        ADD_FAILURE() << result.GetError().Message();
        return {};
    }
    return std::move(result).Unwrap();
}

} // namespace

TEST(AssetDatabase, ReservedWindowsDeviceNamesAreRecognizedLexically) {
    using duct::asset_database::IsReservedWindowsDeviceName;
    for (const auto* name : {"CON", "con", "nul.txt", "COM1", "lpt9", "AUX", "CONIN$", "CONOUT$"})
        EXPECT_TRUE(IsReservedWindowsDeviceName(name)) << name;
    EXPECT_TRUE(IsReservedWindowsDeviceName("COM\xC2\xB9"));
    for (const auto* name : {"CONS", "COM", "COM10", "LPT", "MYCON", "..foo", ""})
        EXPECT_FALSE(IsReservedWindowsDeviceName(name)) << name;
}

TEST(AssetDatabase, IdentityIndexScansTheProjectOncePerBuild) {
    auto tempDir = MakeTempDir("identity_index_once");
    ASSERT_TRUE(tempDir.has_value());
    constexpr int kSources = 8;
    std::vector<std::filesystem::path> sources;
    std::vector<duct::core::AssetId> ids;
    std::vector<duct::core::AssetId> childIds;
    sources.reserve(kSources);
    ids.reserve(kSources);
    childIds.reserve(kSources);
    for (int index = 0; index < kSources; ++index) {
        const auto source = tempDir->Subpath("source_" + std::to_string(index) + ".glb");
        WriteTextFile(source, "source");
        const auto assetId = duct::core::GenerateAssetIdV4();
        const auto childId = duct::core::GenerateAssetIdV4();
        duct::asset_database::SourceMeta meta{.assetId = assetId,
                                              .subassets = {{"material:0", childId}}};
        ASSERT_TRUE(duct::asset_database::WriteSourceMeta(source, meta).IsOk());
        sources.push_back(source);
        ids.push_back(assetId);
        childIds.push_back(childId);
    }

    auto built = duct::asset_database::IdentityIndex::Build(tempDir->Path());
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    auto index = std::move(built).Unwrap();
    const auto visits = index.VisitedEntryCount();
    EXPECT_GT(visits, 0U);
    EXPECT_LE(visits, static_cast<std::size_t>(kSources) * 3 + 8);

    std::vector<duct::asset_database::IdentityClaim> claims;
    claims.reserve(static_cast<std::size_t>(kSources) * 2);
    for (int n = 0; n < kSources; ++n) {
        ASSERT_TRUE(
            index.Validate(sources[static_cast<std::size_t>(n)], ids[static_cast<std::size_t>(n)])
                .IsOk());
        ASSERT_TRUE(index
                        .Validate(sources[static_cast<std::size_t>(n)],
                                  childIds[static_cast<std::size_t>(n)])
                        .IsOk());
        claims.push_back({sources[static_cast<std::size_t>(n)], ids[static_cast<std::size_t>(n)]});
        claims.push_back(
            {sources[static_cast<std::size_t>(n)], childIds[static_cast<std::size_t>(n)]});
    }
    EXPECT_EQ(index.VisitedEntryCount(), visits);

    auto batch = duct::asset_database::ValidateIdentities(tempDir->Path(), claims);
    ASSERT_TRUE(batch.IsOk()) << batch.GetError().Message();
}

TEST(AssetDatabase, IdentityIndexRejectsADuplicateOwner) {
    auto tempDir = MakeTempDir("identity_index_duplicate");
    ASSERT_TRUE(tempDir.has_value());
    const auto first = tempDir->Subpath("first.glb");
    const auto second = tempDir->Subpath("second.glb");
    WriteTextFile(first, "first");
    WriteTextFile(second, "second");
    const auto shared = duct::core::GenerateAssetIdV4();
    ASSERT_TRUE(duct::asset_database::WriteSourceMeta(first, {.assetId = shared}).IsOk());
    ASSERT_TRUE(duct::asset_database::WriteSourceMeta(second, {.assetId = shared}).IsOk());

    auto built = duct::asset_database::IdentityIndex::Build(tempDir->Path());
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    auto index = std::move(built).Unwrap();
    const auto firstResult = index.Validate(first, shared);
    const auto secondResult = index.Validate(second, shared);
    ASSERT_TRUE(firstResult.IsErr());
    ASSERT_TRUE(secondResult.IsErr());
    EXPECT_EQ(firstResult.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(secondResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(AssetDatabase, AssetIdAndArtifactIdAreStrongTypes) {
    static_assert(sizeof(duct::core::AssetId) == 16);
    static_assert(sizeof(duct::core::ArtifactId) == 16);
    static_assert(!std::is_convertible_v<duct::core::ArtifactId, duct::core::AssetId>);
    static_assert(!std::is_convertible_v<duct::core::AssetId, duct::core::ArtifactId>);
}

TEST(AssetDatabase, SidecarWriteDoesNotReuseAnExistingTemporaryFile) {
    auto tempDir = MakeTempDir("asset_meta_atomic_temp");
    ASSERT_TRUE(tempDir.has_value());
    const auto source = tempDir->Subpath("source.glb");
    const auto temporary = tempDir->Subpath("source.glb.ductmeta.tmp");
    WriteTextFile(temporary, "owned by another operation");
    duct::asset_database::SourceMeta meta{.assetId = duct::core::GenerateAssetIdV4()};
    auto written = duct::asset_database::WriteSourceMeta(source, meta);
    ASSERT_TRUE(written.IsOk());
    auto loaded = duct::asset_database::LoadSourceMeta(source);
    ASSERT_TRUE(loaded.IsOk());
    EXPECT_EQ(loaded.Unwrap().assetId, meta.assetId);
    std::ifstream file(temporary);
    std::string text;
    std::getline(file, text);
    EXPECT_EQ(text, "owned by another operation");
}

TEST(AssetDatabase, SidecarReplacementFailurePreservesTheDestination) {
    auto tempDir = MakeTempDir("asset_meta_atomic_failure");
    ASSERT_TRUE(tempDir.has_value());
    const auto source = tempDir->Subpath("source.glb");
    const auto destination = duct::asset_database::SourceMetaPathFor(source);
    std::filesystem::create_directory(destination);
    duct::asset_database::SourceMeta meta{.assetId = duct::core::GenerateAssetIdV4()};
    auto written = duct::asset_database::WriteSourceMeta(source, meta);
    ASSERT_TRUE(written.IsErr());
    EXPECT_TRUE(std::filesystem::is_directory(destination));
}

TEST(AssetDatabase, FailedIdentityValidationDoesNotCreateSourceMetadata) {
    auto tempDir = MakeTempDir("asset_meta_validation_failure");
    ASSERT_TRUE(tempDir.has_value());
    const auto source = tempDir->Subpath("source.glb");
    WriteTextFile(source, "source");
    WriteTextFile(tempDir->Subpath("other.glb.ductmeta"), "corrupt metadata");
    auto created = duct::asset_database::CreateDatabase(tempDir->Path());
    ASSERT_TRUE(created.IsOk());
    auto database = std::move(created).Unwrap();
    auto assigned = database.PrepareAsset(source, duct::resource::asset_kind_ids::kMesh, 0,
                                          MeshTypeName(), tempDir->Subpath("mesh.ductmesh"));
    ASSERT_TRUE(assigned.IsErr());
    EXPECT_FALSE(std::filesystem::exists(duct::asset_database::SourceMetaPathFor(source)));
    EXPECT_TRUE(database.GetEntries().empty());
}

TEST(AssetDatabase, FailedIdentityValidationDoesNotExtendSourceMetadata) {
    auto tempDir = MakeTempDir("asset_subasset_validation_failure");
    ASSERT_TRUE(tempDir.has_value());
    const auto source = tempDir->Subpath("source.glb");
    WriteTextFile(source, "source");
    duct::asset_database::SourceMeta meta{.assetId = duct::core::GenerateAssetIdV4()};
    ASSERT_TRUE(duct::asset_database::WriteSourceMeta(source, meta).IsOk());
    WriteTextFile(tempDir->Subpath("other.glb.ductmeta"), "corrupt metadata");
    auto created = duct::asset_database::CreateDatabase(tempDir->Path());
    ASSERT_TRUE(created.IsOk());
    auto database = std::move(created).Unwrap();
    auto assigned = database.PrepareAsset(source, duct::resource::asset_kind_ids::kMaterial, 0,
                                          MaterialTypeName(), tempDir->Subpath("material.ductmat"));
    ASSERT_TRUE(assigned.IsErr());
    auto loaded = duct::asset_database::LoadSourceMeta(source);
    ASSERT_TRUE(loaded.IsOk());
    EXPECT_EQ(loaded.Unwrap().assetId, meta.assetId);
    EXPECT_TRUE(loaded.Unwrap().subassets.empty());
    EXPECT_TRUE(database.GetEntries().empty());
}

TEST(AssetDatabase, ProjectDatabasePathIsCanonical) {
    const auto projectRoot = std::filesystem::path("ProjectRoot");
    EXPECT_EQ(duct::asset_database::PathForProject(projectRoot),
              projectRoot / ".duct" / "assets.json");
}

TEST(AssetDatabase, LoadOrCreateUsesProjectRoot) {
    auto tempDir = MakeTempDir("asset_db_project_root");
    ASSERT_TRUE(tempDir.has_value());
    const auto sourcePath = tempDir->Subpath("source.glb");
    const auto outputPath = tempDir->Subpath("source.ductmesh");
    WriteTextFile(sourcePath, "source");

    auto databaseResult = duct::asset_database::LoadOrCreateDatabase(tempDir->Path());
    ASSERT_TRUE(databaseResult.IsOk()) << databaseResult.GetError().Message();
    EXPECT_TRUE(std::filesystem::is_directory(tempDir->Subpath(".duct")));

    auto database = std::move(databaseResult).Unwrap();
    auto assetIdResult = database.PrepareAsset(sourcePath, duct::resource::asset_kind_ids::kMesh, 0,
                                               MeshTypeName(), outputPath);
    EXPECT_TRUE(assetIdResult.IsOk()) << assetIdResult.GetError().Message();
}

TEST(AssetDatabase, LoadOrCreateRejectsMissingProjectRoot) {
    auto tempDir = MakeTempDir("asset_db_missing_project_root");
    ASSERT_TRUE(tempDir.has_value());
    const auto missingRoot = tempDir->Subpath("MissingProject");

    auto databaseResult = duct::asset_database::LoadOrCreateDatabase(missingRoot);
    ASSERT_TRUE(databaseResult.IsErr());
    EXPECT_EQ(databaseResult.GetError().Code(), duct::ErrorCode::InvalidPath);
    EXPECT_FALSE(std::filesystem::exists(missingRoot));
}

TEST(AssetDatabase, RepeatedPreparationKeepsSourceIdentity) {
    auto tempDir = MakeTempDir("asset_db_stable");
    ASSERT_TRUE(tempDir.has_value());
    auto sourcePath = tempDir->Subpath("source.glb");
    WriteTextFile(sourcePath, "source");

    auto databaseResult = duct::asset_database::CreateDatabase(tempDir->Path());
    ASSERT_TRUE(databaseResult.IsOk());
    auto database = std::move(databaseResult).Unwrap();

    auto firstResult = database.PrepareAsset(sourcePath, duct::resource::asset_kind_ids::kMesh, 0,
                                             MeshTypeName(), tempDir->Subpath("a.ductmesh"));
    ASSERT_TRUE(firstResult.IsOk());
    const auto firstId = std::move(firstResult).Unwrap();
    EXPECT_TRUE(!firstId.IsNull());

    auto secondResult = database.PrepareAsset(sourcePath, duct::resource::asset_kind_ids::kMesh, 0,
                                              MeshTypeName(), tempDir->Subpath("a.ductmesh"));
    ASSERT_TRUE(secondResult.IsOk());
    const auto secondId = std::move(secondResult).Unwrap();
    EXPECT_TRUE(secondId == firstId);
    EXPECT_TRUE(database.GetEntries().size() == 1);
    EXPECT_FALSE(std::filesystem::exists(duct::asset_database::SourceMetaPathFor(sourcePath)));
    ASSERT_EQ(database.SourceMetadataUpdates().size(), 1U);
    EXPECT_EQ(database.SourceMetadataUpdates().front().metadata.assetId, firstId);
}

TEST(AssetDatabase, DifferentOutputPathKeepsAssetId) {
    auto tempDir = MakeTempDir("asset_db_output_metadata");
    ASSERT_TRUE(tempDir.has_value());
    auto sourcePath = tempDir->Subpath("source.glb");
    WriteTextFile(sourcePath, "source");

    auto databaseResult = duct::asset_database::CreateDatabase(tempDir->Path());
    ASSERT_TRUE(databaseResult.IsOk());
    auto database = std::move(databaseResult).Unwrap();

    auto firstResult =
        database.PrepareAsset(sourcePath, duct::resource::asset_kind_ids::kMesh, 0, MeshTypeName(),
                              tempDir->Subpath("out_a/mesh.ductmesh"));
    auto secondResult =
        database.PrepareAsset(sourcePath, duct::resource::asset_kind_ids::kMesh, 0, MeshTypeName(),
                              tempDir->Subpath("out_b/mesh.ductmesh"));

    ASSERT_TRUE(firstResult.IsOk());
    ASSERT_TRUE(secondResult.IsOk());
    const auto firstId = std::move(firstResult).Unwrap();
    const auto secondId = std::move(secondResult).Unwrap();
    EXPECT_TRUE(firstId == secondId);
    EXPECT_TRUE(database.GetEntries().size() == 1);
    EXPECT_TRUE(database.GetEntries()[0].latestOutputPath == "out_b/mesh.ductmesh");
}

TEST(AssetDatabase, DifferentKindOrSlotGetsSubassetIds) {
    auto tempDir = MakeTempDir("asset_db_subassets");
    ASSERT_TRUE(tempDir.has_value());
    auto sourcePath = tempDir->Subpath("source.glb");
    WriteTextFile(sourcePath, "source");

    auto databaseResult = duct::asset_database::CreateDatabase(tempDir->Path());
    ASSERT_TRUE(databaseResult.IsOk());
    auto database = std::move(databaseResult).Unwrap();
    auto meshResult = database.PrepareAsset(sourcePath, duct::resource::asset_kind_ids::kMesh, 0,
                                            MeshTypeName(), tempDir->Subpath("mesh.ductmesh"));
    auto materialResult =
        database.PrepareAsset(sourcePath, duct::resource::asset_kind_ids::kMaterial, 0,
                              MaterialTypeName(), tempDir->Subpath("material.ductmat"));
    auto slotResult =
        database.PrepareAsset(sourcePath, duct::resource::asset_kind_ids::kMaterial, 1,
                              MaterialTypeName(), tempDir->Subpath("material_1.ductmat"));

    ASSERT_TRUE(meshResult.IsOk());
    ASSERT_TRUE(materialResult.IsOk());
    ASSERT_TRUE(slotResult.IsOk());
    const auto meshId = std::move(meshResult).Unwrap();
    const auto materialId = std::move(materialResult).Unwrap();
    const auto slotId = std::move(slotResult).Unwrap();
    EXPECT_TRUE(meshId != materialId);
    EXPECT_TRUE(materialId != slotId);
    EXPECT_TRUE(database.GetEntries().size() == 3);

    PublishMetadata(database);
    auto metaResult = duct::asset_database::LoadSourceMeta(sourcePath);
    ASSERT_TRUE(metaResult.IsOk());
    auto meta = std::move(metaResult).Unwrap();
    EXPECT_TRUE(meta.assetId == meshId);
    EXPECT_TRUE(meta.subassets.at("material:0") == materialId);
    EXPECT_TRUE(meta.subassets.at("material:1") == slotId);
}

TEST(AssetDatabase, TextureRolesUseStableSemanticSubassetKeys) {
    auto tempDir = MakeTempDir("asset_db_texture_roles");
    ASSERT_TRUE(tempDir.has_value());
    auto sourcePath = tempDir->Subpath("source.glb");
    WriteTextFile(sourcePath, "source");

    auto databaseResult = duct::asset_database::CreateDatabase(tempDir->Path());
    ASSERT_TRUE(databaseResult.IsOk());
    auto database = std::move(databaseResult).Unwrap();

    struct RoleCase {
        duct::resource::AssetKindId kind{};
        const char* expectedKindName = "";
        const char* expectedSubassetKey = "";
        const char* outputName = "";
    };
    const std::array roles{
        RoleCase{duct::resource::asset_kind_ids::kBaseColorTexture, "albedo_texture", "albedo:0",
                 "model_0_albedo.ducttex"},
        RoleCase{duct::resource::asset_kind_ids::kNormalTexture, "normal_texture", "normal:0",
                 "model_0_normal.ducttex"},
        RoleCase{duct::resource::asset_kind_ids::kMetallicRoughnessTexture,
                 "metallic_roughness_texture", "metallic_roughness:0",
                 "model_0_metallic_roughness.ducttex"},
        RoleCase{duct::resource::asset_kind_ids::kEmissiveTexture, "emissive_texture", "emissive:0",
                 "model_0_emissive.ducttex"},
    };

    for (const auto& role : roles) {
        auto assetResult = database.PrepareAsset(sourcePath, role.kind, 0, TextureTypeName(),
                                                 tempDir->Subpath(role.outputName));
        ASSERT_TRUE(assetResult.IsOk());
        const auto assetId = std::move(assetResult).Unwrap();
        auto artifactResult =
            database.RecordArtifact(assetId, SourceHash(role.outputName), "gltf-default-v1", "pc",
                                    "ducttex.v1", tempDir->Subpath(role.outputName));
        ASSERT_TRUE(artifactResult.IsOk());
    }

    PublishMetadata(database);
    auto metaResult = duct::asset_database::LoadSourceMeta(sourcePath);
    ASSERT_TRUE(metaResult.IsOk());
    auto meta = std::move(metaResult).Unwrap();
    for (const auto& role : roles) {
        EXPECT_TRUE(meta.subassets.contains(role.expectedSubassetKey));
    }

    auto writeResult = duct::asset_database::WriteDatabaseToJson(database);
    ASSERT_TRUE(writeResult.IsOk());
    auto bytes = std::move(writeResult).Unwrap();
    const std::string jsonText(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    for (const auto& role : roles) {
        EXPECT_TRUE(jsonText.find(std::string("\"kind\": \"") + role.expectedKindName + "\"") !=
                    std::string::npos);
        EXPECT_TRUE(jsonText.find(std::string("\"subassetKey\": \"") + role.expectedSubassetKey +
                                  "\"") != std::string::npos);
    }

    auto parseResult = duct::asset_database::ParseDatabaseFromJson(bytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto parsed = std::move(parseResult).Unwrap();
    EXPECT_TRUE(parsed.GetEntries().size() == roles.size());
    for (const auto& role : roles) {
        bool found = false;
        for (const auto& entry : parsed.GetEntries()) {
            if (entry.kind == role.kind && entry.subassetKey == role.expectedSubassetKey) {
                found = true;
                EXPECT_TRUE(entry.format == "ducttex.v1");
                break;
            }
        }
        EXPECT_TRUE(found);
    }
}

TEST(AssetDatabase, DbRebuildKeepsSidecarAssetId) {
    auto tempDir = MakeTempDir("asset_db_rebuild");
    ASSERT_TRUE(tempDir.has_value());
    auto sourcePath = tempDir->Subpath("source.glb");
    WriteTextFile(sourcePath, "source");

    auto firstDatabaseResult = duct::asset_database::CreateDatabase(tempDir->Path());
    ASSERT_TRUE(firstDatabaseResult.IsOk());
    auto firstDatabase = std::move(firstDatabaseResult).Unwrap();
    auto firstIdResult =
        firstDatabase.PrepareAsset(sourcePath, duct::resource::asset_kind_ids::kMesh, 0,
                                   MeshTypeName(), tempDir->Subpath("first.ductmesh"));
    ASSERT_TRUE(firstIdResult.IsOk());
    const auto firstId = std::move(firstIdResult).Unwrap();

    PublishMetadata(firstDatabase);
    auto rebuiltDatabaseResult = duct::asset_database::CreateDatabase(tempDir->Path());
    ASSERT_TRUE(rebuiltDatabaseResult.IsOk());
    auto rebuiltDatabase = std::move(rebuiltDatabaseResult).Unwrap();
    auto rebuiltIdResult =
        rebuiltDatabase.PrepareAsset(sourcePath, duct::resource::asset_kind_ids::kMesh, 0,
                                     MeshTypeName(), tempDir->Subpath("rebuilt.ductmesh"));
    ASSERT_TRUE(rebuiltIdResult.IsOk());
    EXPECT_TRUE(std::move(rebuiltIdResult).Unwrap() == firstId);
}

TEST(AssetDatabase, MoveSourceAndMetaUpdatesLocatorForExistingDb) {
    auto tempDir = MakeTempDir("asset_db_move_stability");
    ASSERT_TRUE(tempDir.has_value());
    auto oldSourcePath = tempDir->Subpath("old/source.glb");
    auto newSourcePath = tempDir->Subpath("new/source_renamed.glb");
    WriteTextFile(oldSourcePath, "source");

    auto databaseResult = duct::asset_database::CreateDatabase(tempDir->Path());
    ASSERT_TRUE(databaseResult.IsOk());
    auto database = std::move(databaseResult).Unwrap();

    auto firstResult =
        database.PrepareAsset(oldSourcePath, duct::resource::asset_kind_ids::kMesh, 0,
                              MeshTypeName(), tempDir->Subpath("old_output.ductmesh"));
    ASSERT_TRUE(firstResult.IsOk());
    const auto firstId = std::move(firstResult).Unwrap();
    const auto firstArtifactId =
        RecordMeshArtifact(database, firstId, tempDir->Subpath("old_output.ductmesh"));
    EXPECT_TRUE(!firstArtifactId.IsNull());

    PublishMetadata(database);
    std::filesystem::create_directories(newSourcePath.parent_path());
    std::filesystem::rename(oldSourcePath, newSourcePath);
    std::filesystem::rename(duct::asset_database::SourceMetaPathFor(oldSourcePath),
                            duct::asset_database::SourceMetaPathFor(newSourcePath));

    auto secondResult =
        database.PrepareAsset(newSourcePath, duct::resource::asset_kind_ids::kMesh, 0,
                              MeshTypeName(), tempDir->Subpath("new_output.ductmesh"));
    ASSERT_TRUE(secondResult.IsOk());
    const auto secondId = std::move(secondResult).Unwrap();
    EXPECT_TRUE(secondId == firstId);
    EXPECT_TRUE(database.GetEntries().size() == 1);
    EXPECT_TRUE(database.GetEntries()[0].sourcePath == "new/source_renamed.glb");
    EXPECT_TRUE(database.GetEntries()[0].latestOutputPath == "new_output.ductmesh");
}

TEST(AssetDatabase, JsonRoundtripPreservesV3Index) {
    auto tempDir = MakeTempDir("asset_db_roundtrip");
    ASSERT_TRUE(tempDir.has_value());
    auto sourcePath = tempDir->Subpath("source.glb");
    WriteTextFile(sourcePath, "source");

    auto databaseResult = duct::asset_database::CreateDatabase(tempDir->Path());
    ASSERT_TRUE(databaseResult.IsOk());
    auto database = std::move(databaseResult).Unwrap();
    auto idResult = database.PrepareAsset(sourcePath, duct::resource::asset_kind_ids::kMesh, 0,
                                          MeshTypeName(), tempDir->Subpath("mesh.ductmesh"));
    ASSERT_TRUE(idResult.IsOk());
    const auto assetId = std::move(idResult).Unwrap();
    const auto artifactId =
        RecordMeshArtifact(database, assetId, tempDir->Subpath("mesh.ductmesh"));

    auto writeResult = duct::asset_database::WriteDatabaseToJson(database);
    ASSERT_TRUE(writeResult.IsOk());
    auto bytes = std::move(writeResult).Unwrap();

    const std::string jsonText(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    EXPECT_TRUE(jsonText.find("\"schemaVersion\": 3") != std::string::npos);
    EXPECT_TRUE(jsonText.find(duct::core::FormatGuid(assetId)) != std::string::npos);
    EXPECT_TRUE(jsonText.find(tempDir->Path().generic_string()) == std::string::npos);
    EXPECT_TRUE(jsonText.find("source.glb") != std::string::npos);
    EXPECT_TRUE(jsonText.find("latestOutputPath") != std::string::npos);
    EXPECT_TRUE(jsonText.find("\"artifactId\"") != std::string::npos);
    EXPECT_TRUE(jsonText.find(duct::core::FormatGuid(artifactId)) != std::string::npos);
    EXPECT_TRUE(jsonText.find("\"sourceContentHash\"") != std::string::npos);
    EXPECT_TRUE(jsonText.find("\"importerProfile\": \"gltf-default-v1\"") != std::string::npos);
    EXPECT_TRUE(jsonText.find("\"platform\": \"pc\"") != std::string::npos);
    EXPECT_TRUE(jsonText.find("\"format\": \"ductmesh.v2\"") != std::string::npos);

    auto parseResult = duct::asset_database::ParseDatabaseFromJson(bytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto parsed = std::move(parseResult).Unwrap();
    EXPECT_TRUE(parsed.GetEntries().size() == 1);
    EXPECT_TRUE(parsed.GetEntries()[0].assetId == assetId);
    EXPECT_TRUE(parsed.GetEntries()[0].artifactId == artifactId);
    EXPECT_TRUE(parsed.GetEntries()[0].sourceContentHash == SourceHash());
}

TEST(AssetDatabase, RecordArtifactSensitivityKeepsAssetIdStable) {
    auto tempDir = MakeTempDir("asset_db_artifact_sensitivity");
    ASSERT_TRUE(tempDir.has_value());
    auto sourcePath = tempDir->Subpath("source.glb");
    WriteTextFile(sourcePath, "source");

    auto databaseResult = duct::asset_database::CreateDatabase(tempDir->Path());
    ASSERT_TRUE(databaseResult.IsOk());
    auto database = std::move(databaseResult).Unwrap();

    auto assetResult = database.PrepareAsset(sourcePath, duct::resource::asset_kind_ids::kMesh, 0,
                                             MeshTypeName(), tempDir->Subpath("mesh.ductmesh"));
    ASSERT_TRUE(assetResult.IsOk());
    const auto assetId = std::move(assetResult).Unwrap();

    const auto first = RecordMeshArtifact(database, assetId, tempDir->Subpath("mesh.ductmesh"));
    const auto changedProfile = RecordMeshArtifact(
        database, assetId, tempDir->Subpath("mesh.ductmesh"), "source", "custom");
    const auto changedSource =
        RecordMeshArtifact(database, assetId, tempDir->Subpath("mesh.ductmesh"), "source2");

    EXPECT_TRUE(changedProfile != first);
    EXPECT_TRUE(changedSource != first);
    EXPECT_TRUE(database.GetEntries()[0].assetId == assetId);
}

TEST(AssetDatabase, V1AssetDatabaseRejected) {
    auto bytes = MakeBytes(
        R"({"schemaVersion":1,"assets":[)"
        R"({"assetId":"550e8400-e29b-41d4-a716-446655440000","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"typeName":"duct.resource.MeshResource","latestOutputPath":"generated/a.ductmesh"}]})");
    auto result = duct::asset_database::ParseDatabaseFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(AssetDatabase, LegacySchema2AssetDatabaseRejected) {
    auto bytes = MakeBytes(
        R"({"schemaVersion":2,"assets":[)"
        R"({"assetId":"550e8400-e29b-41d4-a716-446655440000","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"subassetKey":"","typeName":"duct.resource.MeshResource","latestOutputPath":"generated/a.ductmesh"}]})");
    auto result = duct::asset_database::ParseDatabaseFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(AssetDatabase, DuplicateSourceSubassetRejected) {
    const auto firstAssetId = ParseTestAssetId("550e8400-e29b-41d4-a716-446655440000");
    const auto secondAssetId = ParseTestAssetId("550e8400-e29b-41d4-a716-446655440001");
    const auto sourceHash = SourceHash();
    const auto sourceHashText = duct::core::FormatSha256Hex(sourceHash);
    const auto firstArtifactId = ExpectedArtifactIdText(firstAssetId, sourceHash, "");
    const auto secondArtifactId = ExpectedArtifactIdText(secondAssetId, sourceHash, "");

    auto bytes = MakeBytes(
        std::string(R"({"schemaVersion":3,"assets":[)") + R"({"assetId":")" +
        duct::core::FormatGuid(firstAssetId) +
        R"(","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"subassetKey":"","typeName":")" +
        MeshTypeName() + R"(","latestOutputPath":"generated/a.ductmesh","artifactId":")" +
        firstArtifactId + R"(","sourceContentHash":")" + sourceHashText +
        R"(","importerProfile":"gltf-default-v1","platform":"pc","format":"ductmesh.v2"},)" +
        R"({"assetId":")" + duct::core::FormatGuid(secondAssetId) +
        R"(","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"subassetKey":"","typeName":")" +
        MeshTypeName() + R"(","latestOutputPath":"generated/b.ductmesh","artifactId":")" +
        secondArtifactId + R"(","sourceContentHash":")" + sourceHashText +
        R"(","importerProfile":"gltf-default-v1","platform":"pc","format":"ductmesh.v2"}]})");
    auto result = duct::asset_database::ParseDatabaseFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(AssetDatabase, ArtifactIdMismatchRejected) {
    const auto assetId = ParseTestAssetId("550e8400-e29b-41d4-a716-446655440000");
    const auto sourceHash = SourceHash();
    const auto badArtifactId = duct::core::FormatGuid(
        duct::core::ArtifactId{0x1111111111111111ULL, 0x9111111111111111ULL});
    EXPECT_TRUE(badArtifactId != ExpectedArtifactIdText(assetId, sourceHash, ""));

    auto bytes = MakeBytes(
        std::string(R"({"schemaVersion":3,"assets":[)") + R"({"assetId":")" +
        duct::core::FormatGuid(assetId) +
        R"(","sourcePath":"assets/a.glb","kind":"mesh","slot":0,"subassetKey":"","typeName":")" +
        MeshTypeName() + R"(","latestOutputPath":"generated/a.ductmesh","artifactId":")" +
        badArtifactId + R"(","sourceContentHash":")" + duct::core::FormatSha256Hex(sourceHash) +
        R"(","importerProfile":"gltf-default-v1","platform":"pc","format":"ductmesh.v2"}]})");

    auto result = duct::asset_database::ParseDatabaseFromJson(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    EXPECT_TRUE(std::string(result.GetError().Message()).find("artifactId") != std::string::npos);
}

TEST(AssetDatabase, SourceMetaGoldenRead) {
    auto tempDir = MakeTempDir("source_meta_golden");
    ASSERT_TRUE(tempDir.has_value());
    auto sourcePath = tempDir->Subpath("asset.glb");
    WriteTextFile(sourcePath, "source");
    WriteTextFile(
        duct::asset_database::SourceMetaPathFor(sourcePath),
        R"({"metaVersion":1,"assetId":"550e8400-e29b-41d4-a716-446655440000","subassets":{"albedo:0":"550e8400-e29b-41d4-a716-446655440002","material:0":"550e8400-e29b-41d4-a716-446655440001"},"checksum":"crc32:808cf832"})");

    auto metaResult = duct::asset_database::LoadSourceMeta(sourcePath);
    ASSERT_TRUE(metaResult.IsOk());
    auto meta = std::move(metaResult).Unwrap();
    EXPECT_TRUE(meta.attachedFiles.empty());
    EXPECT_TRUE(duct::core::FormatGuid(meta.assetId) == "550e8400-e29b-41d4-a716-446655440000");
    EXPECT_TRUE(duct::core::FormatGuid(meta.subassets.at("material:0")) ==
                "550e8400-e29b-41d4-a716-446655440001");
}

TEST(AssetDatabase, SourceMetaVersionTwoDoesNotInferAttachmentOwnership) {
    constexpr std::string_view bytes =
        R"({"metaVersion":2,"assetId":"550e8400-e29b-41d4-a716-446655440000","subassets":{},"imported":{"importerProfile":"gltf-default-v1","inputFingerprints":{"asset.gltf":"0000000000000000000000000000000000000000000000000000000000000000","mesh.bin":"1111111111111111111111111111111111111111111111111111111111111111"},"materialSlots":[]},"checksum":"crc32:369ff58d"})";
    auto result = duct::asset_database::ParseSourceMeta(MakeBytes(bytes));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(result.Unwrap().attachedFiles.empty());
    ASSERT_TRUE(result.Unwrap().imported.has_value());
    EXPECT_TRUE(result.Unwrap().imported->inputFingerprints.contains("mesh.bin"));
}

TEST(AssetDatabase, SourceMetaRoundTripsOwnedAttachmentsAndProtectsTheirChecksum) {
    duct::asset_database::SourceMeta metadata;
    metadata.assetId = duct::core::GenerateAssetIdV4();
    metadata.attachedFiles = {"mesh.bin", "textures/base.png"};
    auto bytes = duct::asset_database::SerializeSourceMeta(metadata);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    auto parsed = duct::asset_database::ParseSourceMeta(bytes.Unwrap());
    ASSERT_TRUE(parsed.IsOk()) << parsed.GetError().Message();
    EXPECT_EQ(parsed.Unwrap().assetId, metadata.assetId);
    EXPECT_EQ(parsed.Unwrap().attachedFiles, metadata.attachedFiles);
    std::string text(reinterpret_cast<const char*>(bytes.Unwrap().data()), bytes.Unwrap().size());
    const auto offset = text.find("mesh.bin");
    ASSERT_NE(offset, std::string::npos);
    text[offset] = 'x';
    auto corrupt = duct::asset_database::ParseSourceMeta(MakeBytes(text));
    ASSERT_TRUE(corrupt.IsErr());
    EXPECT_NE(corrupt.GetError().Message().find("checksum"), std::string_view::npos);
}

TEST(AssetDatabase, SourceMetaUnknownVersionRejected) {
    auto tempDir = MakeTempDir("source_meta_version");
    ASSERT_TRUE(tempDir.has_value());
    auto sourcePath = tempDir->Subpath("asset.glb");
    WriteTextFile(sourcePath, "source");
    WriteTextFile(
        duct::asset_database::SourceMetaPathFor(sourcePath),
        R"({"metaVersion":99,"assetId":"550e8400-e29b-41d4-a716-446655440000","subassets":{},"checksum":"crc32:00000000"})");
    auto result = duct::asset_database::LoadSourceMeta(sourcePath);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(AssetDatabase, SourceMetaChecksumMismatchRejected) {
    auto tempDir = MakeTempDir("source_meta_checksum");
    ASSERT_TRUE(tempDir.has_value());
    auto sourcePath = tempDir->Subpath("asset.glb");
    WriteTextFile(sourcePath, "source");
    WriteTextFile(
        duct::asset_database::SourceMetaPathFor(sourcePath),
        R"({"metaVersion":1,"assetId":"550e8400-e29b-41d4-a716-446655440000","subassets":{},"checksum":"crc32:00000000"})");
    auto result = duct::asset_database::LoadSourceMeta(sourcePath);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(AssetDatabase, ReflectionKindRegistrationDoesNotInventImportedSlotIdentity) {
    auto temporary = MakeTempDir("reflection_identity");
    ASSERT_TRUE(temporary);
    const auto source = temporary->Subpath("Scene.ductscene");
    WriteTextFile(source, "source");
    auto database = duct::asset_database::CreateDatabase(temporary->Path());
    ASSERT_TRUE(database.IsOk());
    auto prepared = database.Unwrap().PrepareAsset(
        source, duct::resource::asset_kind_ids::kReflectionProbe, 0,
        std::string(duct::resource::Traits<duct::resource::ReflectionProbeResource>::GetTypeName()),
        temporary->Subpath("Probe.ductreflection"));
    ASSERT_TRUE(prepared.IsErr());
    EXPECT_EQ(prepared.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_TRUE(database.Unwrap().GetEntries().empty());
    EXPECT_TRUE(database.Unwrap().SourceMetadataUpdates().empty());
    EXPECT_FALSE(std::filesystem::exists(duct::asset_database::SourceMetaPathFor(source)));
}
