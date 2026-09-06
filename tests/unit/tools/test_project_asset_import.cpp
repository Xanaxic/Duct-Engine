#include "engine/core/hash/sha256.h"
#include "engine/core/io/atomic_file.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_database/project_asset_write_session.h"
#include "tools/asset_importer/project_asset_files.h"
#include "tools/asset_importer/project_asset_import.h"
#include "tools/asset_importer/source_package.h"

#include <array>
#include <cstring>
#include <fstream>
#include <gtest/gtest.h>
#include <span>
#include <string>
#include <vector>

namespace {
using namespace duct;
using namespace duct::asset_importer;

auto ReadBytes(const std::filesystem::path& path) -> std::string {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

class ProjectAssetImportTest : public testing::Test {
  protected:
    void SetUp() override {
        auto created = tests::TempDir::Create("project_asset_import");
        ASSERT_TRUE(created.IsOk());
        directory.emplace(std::move(created).Unwrap());
        WriteSource("Surface");
        std::array<std::byte, 48> bytes{};
        const float one = 1.0f;
        std::memcpy(bytes.data() + 12, &one, sizeof(one));
        std::memcpy(bytes.data() + 32, &one, sizeof(one));
        bytes[40] = std::byte{1};
        bytes[44] = std::byte{2};
        ASSERT_TRUE(
            io::WriteBinaryFileAtomic(directory->Subpath("Content/mesh.bin"), bytes).IsOk());
    }

    void WriteSource(std::string_view material) {
        const std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
            "nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]}],
            "buffers":[{"uri":"mesh.bin","byteLength":48}],
            "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":12}],
            "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,0,1]},
                         {"bufferView":1,"componentType":5125,"count":3,"type":"SCALAR"}],
            "materials":[{"name":")" +
                                 std::string(material) + R"("}]})";
        ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/mesh.gltf"), json).IsOk());
    }

    auto Request() const -> ProjectAssetImportRequest {
        return {directory->Path(), "Content/mesh.gltf", "Generated/mesh.ductmesh",
                std::string(kDefaultImporterProfile), false};
    }
    const std::atomic_bool cancelled = false;
    std::optional<tests::TempDir> directory;
};

TEST_F(ProjectAssetImportTest, ExternalBufferMutationInvalidatesCapturedPackage) {
    auto package = CaptureSourcePackage(directory->Subpath("Content/mesh.gltf"),
                                        directory->Subpath("staging"), cancelled);
    ASSERT_TRUE(package.IsOk()) << package.GetError().Message();
    ASSERT_EQ(package.Unwrap().files.size(), 2U);
    const auto hash = package.Unwrap().contentHash;
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/mesh.bin"), "changed").IsOk());
    EXPECT_TRUE(ValidateSourcePackage(package.Unwrap(), cancelled).IsErr());
    auto capturedAgain = CaptureSourcePackage(directory->Subpath("Content/mesh.gltf"),
                                              directory->Subpath("staging-again"), cancelled);
    ASSERT_TRUE(capturedAgain.IsOk());
    EXPECT_NE(hash, capturedAgain.Unwrap().contentHash);
}

TEST_F(ProjectAssetImportTest, MissingDependencyDoesNotPublishIdentityOrIndex) {
    ASSERT_TRUE(std::filesystem::remove(directory->Subpath("Content/mesh.bin")));
    auto imported = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(imported.IsErr());
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/mesh.gltf.ductmeta")));
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct/assets.json")));
}

TEST_F(ProjectAssetImportTest, CancellationDoesNotPublishSourceMetadata) {
    const std::atomic_bool stop = true;
    auto imported = ImportProjectAsset(Request(), stop);
    ASSERT_TRUE(imported.IsErr());
    EXPECT_EQ(imported.GetError().Code(), ErrorCode::OperationCancelled);
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/mesh.gltf.ductmeta")));
}

TEST_F(ProjectAssetImportTest, ImportPublishesCompletePackageProvenance) {
    auto imported = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    ASSERT_GE(imported.Unwrap().assets.size(), 2U);
    for (const auto& asset : imported.Unwrap().assets)
        EXPECT_TRUE(std::filesystem::exists(asset.outputPath));
    auto metadata = asset_database::LoadSourceMeta(directory->Subpath("Content/mesh.gltf"));
    ASSERT_TRUE(metadata.IsOk());
    ASSERT_TRUE(metadata.Unwrap().imported.has_value());
    EXPECT_EQ(metadata.Unwrap().assetId, imported.Unwrap().assets.front().assetId);
    EXPECT_EQ(metadata.Unwrap().imported->inputFingerprints.size(), 2U);
    EXPECT_EQ(metadata.Unwrap().imported->materialSlots.size(),
              imported.Unwrap().imported.materialSlots.size());
    EXPECT_TRUE(std::filesystem::exists(imported.Unwrap().manifestPath));
}

TEST_F(ProjectAssetImportTest, ReimportPreservesIdentityAndPreviouslyPublishedFiles) {
    auto first = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto previousBytes = ReadBytes(first.Unwrap().outputPath);
    auto request = Request();
    request.useArtifactCache = true;
    auto second = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_NE(first.Unwrap().outputPath, second.Unwrap().outputPath);
    EXPECT_EQ(previousBytes, ReadBytes(first.Unwrap().outputPath));
    ASSERT_EQ(first.Unwrap().assets.size(), second.Unwrap().assets.size());
    for (std::size_t index = 0; index < first.Unwrap().assets.size(); ++index) {
        EXPECT_EQ(first.Unwrap().assets[index].assetId, second.Unwrap().assets[index].assetId);
        EXPECT_EQ(first.Unwrap().assets[index].artifactId,
                  second.Unwrap().assets[index].artifactId);
    }
}

TEST_F(ProjectAssetImportTest, ChangedMaterialIdentityRequiresRemapAndPreservesLastPublication) {
    auto first = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto metadataBefore = ReadBytes(directory->Subpath("Content/mesh.gltf.ductmeta"));
    const auto indexBefore = ReadBytes(directory->Subpath(".duct/assets.json"));
    WriteSource("Replacement");
    auto request = Request();
    request.useArtifactCache = true;
    auto second = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(second.IsErr());
    EXPECT_NE(second.GetError().Message().find("NeedsRemap"), std::string_view::npos);
    EXPECT_EQ(metadataBefore, ReadBytes(directory->Subpath("Content/mesh.gltf.ductmeta")));
    EXPECT_EQ(indexBefore, ReadBytes(directory->Subpath(".duct/assets.json")));
}

TEST_F(ProjectAssetImportTest, MaterialValueChangeKeepsIdentityAndChangesArtifact) {
    auto first = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto sourcePath = directory->Subpath("Content/mesh.gltf");
    auto source = ReadBytes(sourcePath);
    const auto name = source.find(R"("name":"Surface")");
    ASSERT_NE(name, std::string::npos);
    source.replace(name, std::string_view(R"("name":"Surface")").size(),
                   R"("name":"Surface","pbrMetallicRoughness":{"roughnessFactor":0.25})");
    ASSERT_TRUE(io::WriteTextFileAtomic(sourcePath, source).IsOk());
    auto request = Request();
    request.useArtifactCache = true;
    auto second = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_EQ(first.Unwrap().assets.front().assetId, second.Unwrap().assets.front().assetId);
    EXPECT_NE(first.Unwrap().assets.front().artifactId, second.Unwrap().assets.front().artifactId);
}

TEST_F(ProjectAssetImportTest, OutputConflictDoesNotPublishPreparedSourceIdentity) {
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Generated/mesh.ductmesh"), "retain").IsOk());
    auto imported = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(imported.IsErr());
    EXPECT_EQ(ReadBytes(directory->Subpath("Generated/mesh.ductmesh")), "retain");
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/mesh.gltf.ductmeta")));
}

TEST_F(ProjectAssetImportTest, CopyPackagePreservesSourceAndSubassetIdentities) {
    auto first = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    auto target = tests::TempDir::Create("asset_copy_destination");
    ASSERT_TRUE(target.IsOk());
    ProjectAssetImportRequest request;
    request.projectRoot = target.Unwrap().Path();
    request.inputPath = directory->Subpath("Content/mesh.gltf");
    request.outputPath = "mesh.ductmesh";
    request.useArtifactCache = true;
    request.destinationSourcePath = "Content/Imported/mesh.gltf";
    auto copied = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(copied.IsOk()) << copied.GetError().Message();
    ASSERT_EQ(first.Unwrap().assets.size(), copied.Unwrap().assets.size());
    for (std::size_t index = 0; index < first.Unwrap().assets.size(); ++index)
        EXPECT_EQ(first.Unwrap().assets[index].assetId, copied.Unwrap().assets[index].assetId);
    EXPECT_EQ(ReadBytes(directory->Subpath("Content/mesh.bin")),
              ReadBytes(target.Unwrap().Subpath("Content/Imported/mesh.bin")));
}

TEST_F(ProjectAssetImportTest, DependencyDestinationConflictPreservesTheCompleteProject) {
    auto target = tests::TempDir::Create("asset_copy_conflict");
    ASSERT_TRUE(target.IsOk());
    ASSERT_TRUE(
        io::WriteTextFileAtomic(target.Unwrap().Subpath("Content/mesh.bin"), "retain").IsOk());
    auto request = Request();
    request.projectRoot = target.Unwrap().Path();
    request.inputPath = directory->Subpath("Content/mesh.gltf");
    request.destinationSourcePath = "Content/mesh.gltf";
    auto copied = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(copied.IsErr());
    EXPECT_FALSE(std::filesystem::exists(target.Unwrap().Subpath("Content/mesh.gltf")));
    EXPECT_FALSE(std::filesystem::exists(target.Unwrap().Subpath("Content/mesh.gltf.ductmeta")));
    EXPECT_FALSE(std::filesystem::exists(target.Unwrap().Subpath(".duct/assets.json")));
    EXPECT_EQ(ReadBytes(target.Unwrap().Subpath("Content/mesh.bin")), "retain");
}
TEST_F(ProjectAssetImportTest, ReimportRejectsReplacedSourceIdentity) {
    auto imported = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(imported.IsOk());
    const auto before = ReadBytes(directory->Subpath(".duct/assets.json"));
    auto request = Request();
    request.useArtifactCache = true;
    request.expectedSourceId = core::GenerateAssetIdV4();
    auto reimported = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(reimported.IsErr());
    EXPECT_EQ(reimported.GetError().Code(), ErrorCode::InvalidState);
    EXPECT_EQ(ReadBytes(directory->Subpath(".duct/assets.json")), before);
}

TEST_F(ProjectAssetImportTest, ReimportDoesNotRecreateMissingSourceIdentity) {
    auto request = Request();
    request.expectedSourceId = core::GenerateAssetIdV4();
    auto reimported = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(reimported.IsErr());
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/mesh.gltf.ductmeta")));
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct/assets.json")));
}
TEST_F(ProjectAssetImportTest, MovePreservesIdentityArtifactsAndRelativeInputs) {
    auto imported = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(imported.IsOk());
    auto before = asset_database::LoadSourceMeta(directory->Subpath("Content/mesh.gltf"));
    ASSERT_TRUE(before.IsOk());
    const auto oldOutput = imported.Unwrap().outputPath;
    auto moved = MoveProjectAsset({directory->Path(), "Content", "Content/mesh.gltf",
                                   "Content/Models/renamed.gltf", before.Unwrap().assetId},
                                  cancelled);
    ASSERT_TRUE(moved.IsOk()) << moved.GetError().Message();
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/mesh.gltf")));
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/mesh.gltf.ductmeta")));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Models/mesh.bin")));
    EXPECT_TRUE(std::filesystem::exists(oldOutput));
    auto after = asset_database::LoadSourceMeta(directory->Subpath("Content/Models/renamed.gltf"));
    ASSERT_TRUE(after.IsOk());
    EXPECT_EQ(after.Unwrap().assetId, before.Unwrap().assetId);
    EXPECT_EQ(after.Unwrap().subassets, before.Unwrap().subassets);
    ASSERT_TRUE(after.Unwrap().imported);
    EXPECT_TRUE(after.Unwrap().imported->inputFingerprints.contains("renamed.gltf"));
    auto database = asset_database::LoadOrCreateProjectAssetDatabase(directory->Path());
    ASSERT_TRUE(database.IsOk());
    for (const auto& entry : database.Unwrap().GetEntries())
        EXPECT_EQ(entry.sourcePath, "Content/Models/renamed.gltf");
    auto request = Request();
    request.inputPath = "Content/Models/renamed.gltf";
    request.useArtifactCache = true;
    auto reimported = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(reimported.IsOk()) << reimported.GetError().Message();
}

TEST_F(ProjectAssetImportTest, MoveCollisionPreservesSourceAndIndex) {
    auto imported = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(imported.IsOk());
    auto meta = asset_database::LoadSourceMeta(directory->Subpath("Content/mesh.gltf"));
    ASSERT_TRUE(meta.IsOk());
    const auto before = ReadBytes(directory->Subpath(".duct/assets.json"));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Models/mesh.bin"), "retain").IsOk());
    auto moved = MoveProjectAsset({directory->Path(), "Content", "Content/mesh.gltf",
                                   "Content/Models/mesh.gltf", meta.Unwrap().assetId},
                                  cancelled);
    ASSERT_TRUE(moved.IsErr());
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/mesh.gltf")));
    EXPECT_EQ(ReadBytes(directory->Subpath(".duct/assets.json")), before);
    EXPECT_EQ(ReadBytes(directory->Subpath("Content/Models/mesh.bin")), "retain");
}

#if defined(_WIN32)
TEST_F(ProjectAssetImportTest, CaseOnlyRenamePreservesSourceAndSubassetIdentities) {
    auto imported = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(imported.IsOk());
    auto before = asset_database::LoadSourceMeta(directory->Subpath("Content/mesh.gltf"));
    ASSERT_TRUE(before.IsOk());
    auto moved = MoveProjectAsset({directory->Path(), "Content", "Content/mesh.gltf",
                                   "Content/Mesh.gltf", before.Unwrap().assetId},
                                  cancelled);
    ASSERT_TRUE(moved.IsOk()) << moved.GetError().Message();
    EXPECT_TRUE(moved.Unwrap().cleanupDiagnostic.empty());
    auto after = asset_database::LoadSourceMeta(directory->Subpath("Content/Mesh.gltf"));
    ASSERT_TRUE(after.IsOk());
    EXPECT_EQ(after.Unwrap().assetId, before.Unwrap().assetId);
    EXPECT_EQ(after.Unwrap().subassets, before.Unwrap().subassets);
    bool requestedSpelling = false;
    for (const auto& entry : std::filesystem::directory_iterator(directory->Subpath("Content")))
        if (entry.path().filename().string() == "Mesh.gltf")
            requestedSpelling = true;
    EXPECT_TRUE(requestedSpelling);
}
#endif

TEST_F(ProjectAssetImportTest, RenameFolderPreservesIdentityAndUpdatesLocators) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Meshes")));
    std::filesystem::rename(directory->Subpath("Content/mesh.gltf"),
                            directory->Subpath("Content/Meshes/mesh.gltf"));
    std::filesystem::rename(directory->Subpath("Content/mesh.bin"),
                            directory->Subpath("Content/Meshes/mesh.bin"));
    auto request = Request();
    request.inputPath = "Content/Meshes/mesh.gltf";
    auto imported = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    auto before = asset_database::LoadSourceMeta(directory->Subpath("Content/Meshes/mesh.gltf"));
    ASSERT_TRUE(before.IsOk());
    auto renamed =
        RenameProjectFolder({directory->Path(), "Content", "Content/Meshes", "Models"}, cancelled);
    ASSERT_TRUE(renamed.IsOk()) << renamed.GetError().Message();
    EXPECT_TRUE(renamed.Unwrap().cleanupDiagnostic.empty());
    EXPECT_EQ(renamed.Unwrap().unregisteredFileCount, 1U);
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Meshes")));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Models/mesh.gltf")));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Models/mesh.bin")));
    auto after = asset_database::LoadSourceMeta(directory->Subpath("Content/Models/mesh.gltf"));
    ASSERT_TRUE(after.IsOk());
    EXPECT_EQ(after.Unwrap().assetId, before.Unwrap().assetId);
    EXPECT_EQ(after.Unwrap().subassets, before.Unwrap().subassets);
    auto database = asset_database::LoadOrCreateProjectAssetDatabase(directory->Path());
    ASSERT_TRUE(database.IsOk());
    for (const auto& entry : database.Unwrap().GetEntries())
        EXPECT_EQ(entry.sourcePath, "Content/Models/mesh.gltf");
}

TEST_F(ProjectAssetImportTest, RenameFolderCollisionPreservesSourceAndIndex) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Meshes")));
    std::filesystem::rename(directory->Subpath("Content/mesh.gltf"),
                            directory->Subpath("Content/Meshes/mesh.gltf"));
    std::filesystem::rename(directory->Subpath("Content/mesh.bin"),
                            directory->Subpath("Content/Meshes/mesh.bin"));
    auto request = Request();
    request.inputPath = "Content/Meshes/mesh.gltf";
    auto imported = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    const auto before = ReadBytes(directory->Subpath(".duct/assets.json"));
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Models")));
    auto renamed =
        RenameProjectFolder({directory->Path(), "Content", "Content/Meshes", "Models"}, cancelled);
    ASSERT_TRUE(renamed.IsErr());
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Meshes/mesh.gltf")));
    EXPECT_EQ(ReadBytes(directory->Subpath(".duct/assets.json")), before);
    EXPECT_TRUE(std::filesystem::is_empty(directory->Subpath("Content/Models")));
}

TEST_F(ProjectAssetImportTest, RenameFolderRejectsContentRootIllegalNameAndEmptyName) {
    EXPECT_TRUE(RenameProjectFolder({directory->Path(), "Content", "Content", "Models"}, cancelled)
                    .IsErr());
    EXPECT_TRUE(
        RenameProjectFolder({directory->Path(), "Content", "Content/Meshes", ".."}, cancelled)
            .IsErr());
    EXPECT_TRUE(
        RenameProjectFolder({directory->Path(), "Content", "Content/Meshes", "a/b"}, cancelled)
            .IsErr());
    EXPECT_TRUE(
        RenameProjectFolder({directory->Path(), "Content", "", "Models"}, cancelled).IsErr());
}

TEST_F(ProjectAssetImportTest, RenameFolderPublishesEmptyDirectoryRelocation) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Empty")));
    auto renamed =
        RenameProjectFolder({directory->Path(), "Content", "Content/Empty", "Renamed"}, cancelled);
    ASSERT_TRUE(renamed.IsOk()) << renamed.GetError().Message();
    EXPECT_EQ(renamed.Unwrap().unregisteredFileCount, 0U);
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Empty")));
    EXPECT_TRUE(std::filesystem::is_directory(directory->Subpath("Content/Renamed")));
    EXPECT_TRUE(std::filesystem::is_empty(directory->Subpath("Content/Renamed")));
}

TEST_F(ProjectAssetImportTest, TrashFolderPublishesRegisteredSourcesAndRemovesEmptyDirectory) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Meshes")));
    std::filesystem::rename(directory->Subpath("Content/mesh.gltf"),
                            directory->Subpath("Content/Meshes/mesh.gltf"));
    std::filesystem::rename(directory->Subpath("Content/mesh.bin"),
                            directory->Subpath("Content/Meshes/mesh.bin"));
    auto request = Request();
    request.inputPath = "Content/Meshes/mesh.gltf";
    auto imported = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    auto meta = asset_database::LoadSourceMeta(directory->Subpath("Content/Meshes/mesh.gltf"));
    ASSERT_TRUE(meta.IsOk());
    const auto id = meta.Unwrap().assetId;
    auto allow = [](std::span<const core::AssetId>, std::span<const std::filesystem::path>) {
        return Result<void>::Ok();
    };
    auto trashed =
        TrashProjectFolder({directory->Path(), "Content", "Content/Meshes"}, allow, cancelled);
    ASSERT_TRUE(trashed.IsOk()) << trashed.GetError().Message();
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Meshes")));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath(".duct/trash") / core::FormatGuid(id) /
                                        "record.json"));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath(".duct/trash") / core::FormatGuid(id) /
                                        "package" / "mesh.gltf"));
}

TEST_F(ProjectAssetImportTest, TrashFolderUnregisteredFileLeavesDiskUnchanged) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Meshes")));
    std::filesystem::rename(directory->Subpath("Content/mesh.gltf"),
                            directory->Subpath("Content/Meshes/mesh.gltf"));
    std::filesystem::rename(directory->Subpath("Content/mesh.bin"),
                            directory->Subpath("Content/Meshes/mesh.bin"));
    auto request = Request();
    request.inputPath = "Content/Meshes/mesh.gltf";
    auto imported = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Meshes/loose.glb"), "{}").IsOk());
    auto allow = [](std::span<const core::AssetId>, std::span<const std::filesystem::path>) {
        return Result<void>::Ok();
    };
    auto trashed =
        TrashProjectFolder({directory->Path(), "Content", "Content/Meshes"}, allow, cancelled);
    ASSERT_TRUE(trashed.IsErr());
    EXPECT_NE(std::string(trashed.GetError().Message()).find("loose.glb"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Meshes/mesh.gltf")));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Meshes/loose.glb")));
}

TEST_F(ProjectAssetImportTest, TrashFolderRejectsContentRootAndDeletesEmptyDirectory) {
    auto allow = [](std::span<const core::AssetId>, std::span<const std::filesystem::path>) {
        return Result<void>::Ok();
    };
    EXPECT_TRUE(
        TrashProjectFolder({directory->Path(), "Content", "Content"}, allow, cancelled).IsErr());
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Empty")));
    auto trashed =
        TrashProjectFolder({directory->Path(), "Content", "Content/Empty"}, allow, cancelled);
    ASSERT_TRUE(trashed.IsOk()) << trashed.GetError().Message();
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Empty")));
}

TEST_F(ProjectAssetImportTest, TrashFolderInterruptedJournalRecoversOnBegin) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Meshes")));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Meshes/keep.txt"), "keep").IsOk());
    auto acquired = asset_database::ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk()) << acquired.GetError().Message();
    auto writer = std::move(acquired).Unwrap();
    const auto staging = writer->StagingRoot();
    std::vector<std::byte> keep{std::byte{'k'}, std::byte{'e'}, std::byte{'e'}, std::byte{'p'}};
    const auto hash = core::FormatSha256Hex(core::Sha256(keep));
    ASSERT_TRUE(io::WriteTextFileAtomic(staging / "before/0", "keep").IsOk());
    ASSERT_TRUE(std::filesystem::remove(directory->Subpath("Content/Meshes/keep.txt")));
    const auto journal =
        std::string(R"({"schemaVersion":2,"operation":")") + staging.filename().string() +
        R"(","committed":false,"files":[{"path":"Content/Meshes/keep.txt","beforeHash":")" + hash +
        R"(","afterHash":""}],"newDirectories":[],"directories":[]})";
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath(".duct/asset-transaction.json"), journal)
                    .IsOk());
    writer.reset();
    auto recovered = asset_database::ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(recovered.IsOk()) << recovered.GetError().Message();
    EXPECT_EQ(ReadBytes(directory->Subpath("Content/Meshes/keep.txt")), "keep");
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct/asset-transaction.json")));
}

} // namespace
