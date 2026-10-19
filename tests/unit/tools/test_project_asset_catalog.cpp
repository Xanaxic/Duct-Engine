#include "engine/resource/resource_types/mesh_resource.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_database/project_asset_catalog.h"

#include "engine/core/hash/sha256.h"
#include "engine/core/io/atomic_file.h"
#include "tools/asset_database/project_asset_trash.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <gtest/gtest.h>
#include <map>
#include <span>
#include <string>
#include <string_view>

namespace duct::asset_database {
namespace {

class ProjectAssetQueryTest : public testing::Test {
  protected:
    void SetUp() override {
        auto created = tests::TempDir::Create("asset_catalog");
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        directory.emplace(std::move(created).Unwrap());
        query = {directory->Path(), directory->Subpath("Content")};
        ASSERT_TRUE(std::filesystem::create_directory(query.contentRoot));
    }
    void Write(std::string_view name, std::string_view bytes = "source") {
        const auto path = query.contentRoot / name;
        std::filesystem::create_directories(path.parent_path());
        std::ofstream stream(path, std::ios::binary);
        stream << bytes;
        ASSERT_TRUE(stream.good());
    }
    void Archive(core::AssetId id, std::string_view relative, std::string_view bytes,
                 const SourceMeta& metadata) {
        const auto archive = TrashRoot(query.projectRoot, id);
        const auto fileName = std::filesystem::path(relative).filename();
        const auto source = archive / "package" / fileName;
        ASSERT_TRUE(io::WriteTextFileAtomic(source, bytes).IsOk());
        ASSERT_TRUE(WriteSourceMeta(source, metadata).IsOk());
        auto metaBytes = SerializeSourceMeta(metadata);
        ASSERT_TRUE(metaBytes.IsOk());
        const auto content = std::span<const char>(bytes.data(), bytes.size());
        TrashRecord record{
            id,
            std::string(relative),
            {{fileName.string(), core::FormatSha256Hex(core::Sha256(std::as_bytes(content)))}},
            core::FormatSha256Hex(core::Sha256(metaBytes.Unwrap()))};
        auto serialized = SerializeTrashRecord(record);
        ASSERT_TRUE(serialized.IsOk());
        ASSERT_TRUE(io::WriteBinaryFileAtomic(archive / "record.json", serialized.Unwrap()).IsOk());
    }
    auto Read() -> Result<Catalog> { return QueryAssets(query, cancelled); }
    auto Find(const Catalog& catalog, core::AssetId id) const -> const CatalogRecord* {
        const auto found =
            std::ranges::find(catalog.assets, std::optional{id}, &CatalogRecord::assetId);
        return found == catalog.assets.end() ? nullptr : &*found;
    }
    auto HashText(std::string_view text) const -> std::string {
        const auto content = std::span<const char>(text.data(), text.size());
        return core::FormatSha256Hex(core::Sha256(std::as_bytes(content)));
    }
    auto PackageDigest(std::string_view sourceName,
                       const std::map<std::string, std::string>& fingerprints) const
        -> core::Sha256Digest {
        std::string fingerprint = "duct.gltf-source-package.v1\n";
        fingerprint += "0::" + fingerprints.at(std::string(sourceName)) + "\n";
        for (const auto& [locator, hash] : fingerprints) {
            if (locator == sourceName) {
                continue;
            }
            fingerprint += std::to_string(locator.size()) + ":" + locator + ":" + hash + "\n";
        }
        return core::Sha256(std::as_bytes(std::span(fingerprint.data(), fingerprint.size())));
    }
    void PublishImportedSource(const core::Sha256Digest& sourceContentHash, core::AssetId& id) {
        constexpr std::string_view kGltf = "gltf-source";
        constexpr std::string_view kBin = "bin-source";
        Write("box.gltf", kGltf);
        Write("mesh.bin", kBin);
        auto database = CreateDatabase(query.projectRoot);
        ASSERT_TRUE(database.IsOk()) << database.GetError().Message();
        const auto output = directory->Subpath("Cooked/box.ductmesh");
        std::filesystem::create_directories(output.parent_path());
        {
            std::ofstream stream(output, std::ios::binary);
            stream << "last-good";
            ASSERT_TRUE(stream.good());
        }
        auto prepared = database.Unwrap().PrepareAsset(
            query.contentRoot / "box.gltf", duct::resource::asset_kind_ids::kMesh, 0,
            std::string(resource::Traits<resource::MeshResource>::GetTypeName()), output);
        ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
        id = prepared.Unwrap();
        SourceImportRecord imported;
        imported.importerProfile = "gltf-default-v1";
        imported.inputFingerprints.emplace("box.gltf", HashText(kGltf));
        imported.inputFingerprints.emplace("mesh.bin", HashText(kBin));
        ASSERT_TRUE(database.Unwrap()
                        .RecordSourceImport(query.contentRoot / "box.gltf", std::move(imported))
                        .IsOk());
        auto artifact = database.Unwrap().RecordArtifact(id, sourceContentHash, "gltf-default-v1",
                                                         "pc", "ductmesh.v2", output);
        ASSERT_TRUE(artifact.IsOk()) << artifact.GetError().Message();
        for (const auto& update : database.Unwrap().SourceMetadataUpdates()) {
            ASSERT_TRUE(WriteSourceMeta(update.sourcePath, update.metadata).IsOk());
        }
        auto bytes = WriteDatabaseToJson(database.Unwrap());
        ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
        std::filesystem::create_directory(directory->Subpath(".duct"));
        {
            std::ofstream stream(PathForProject(query.projectRoot), std::ios::binary);
            stream.write(reinterpret_cast<const char*>(bytes.Unwrap().data()),
                         static_cast<std::streamsize>(bytes.Unwrap().size()));
            ASSERT_TRUE(stream.good());
        }
    }
    std::optional<tests::TempDir> directory;
    CatalogQuery query;
    std::atomic_bool cancelled = false;
};

TEST_F(ProjectAssetQueryTest, UntrackedReadDoesNotCreateMetadataOrIndex) {
    Write("box.gltf");
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().assets.size(), 1U);
    const auto& asset = read.Unwrap().assets.front();
    EXPECT_EQ(asset.identity, AssetIdentityState::Untracked);
    EXPECT_FALSE(asset.nativeAuthoredSource);
    EXPECT_FALSE(asset.assetId.has_value());
    EXPECT_EQ(asset.artifactState, AssetArtifactState::Unrecorded);
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct")));
    EXPECT_FALSE(std::filesystem::exists(query.contentRoot / "box.gltf.ductmeta"));
}

TEST_F(ProjectAssetQueryTest, UnregisteredSceneIsNativeWithoutAllocatingIdentity) {
    Write("Main.ductscene");
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().assets.size(), 1U);
    const auto& asset = read.Unwrap().assets.front();
    EXPECT_EQ(asset.identity, AssetIdentityState::Untracked);
    EXPECT_TRUE(asset.nativeAuthoredSource);
    EXPECT_FALSE(asset.assetId.has_value());
    EXPECT_EQ(asset.artifactState, AssetArtifactState::NotApplicable);
    EXPECT_FALSE(std::filesystem::exists(query.contentRoot / "Main.ductscene.ductmeta"));
}

TEST_F(ProjectAssetQueryTest, RegisteredSceneSidecarIsValidNativeSource) {
    Write("Main.ductscene");
    const SourceMeta meta{core::GenerateAssetIdV4(), {}};
    ASSERT_TRUE(WriteSourceMeta(query.contentRoot / "Main.ductscene", meta).IsOk());
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().assets.size(), 1U);
    const auto& asset = read.Unwrap().assets.front();
    EXPECT_EQ(asset.identity, AssetIdentityState::Valid);
    EXPECT_TRUE(asset.nativeAuthoredSource);
    EXPECT_EQ(asset.assetId, meta.assetId);
    EXPECT_EQ(asset.artifactState, AssetArtifactState::NotApplicable);
    EXPECT_FALSE(asset.artifact.has_value());
}

TEST_F(ProjectAssetQueryTest, SidecarIdentifiesSourceAndSubassetsWithoutArtifacts) {
    Write("box.gltf");
    const SourceMeta meta{core::GenerateAssetIdV4(), {{"material:0", core::GenerateAssetIdV4()}}};
    ASSERT_TRUE(WriteSourceMeta(query.contentRoot / "box.gltf", meta).IsOk());
    const auto stamp = std::filesystem::last_write_time(query.contentRoot / "box.gltf.ductmeta");
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().assets.size(), 2U);
    for (const auto& asset : read.Unwrap().assets) {
        EXPECT_EQ(asset.identity, AssetIdentityState::Valid);
        EXPECT_EQ(asset.artifactState, AssetArtifactState::Unrecorded);
    }
    EXPECT_EQ(std::filesystem::last_write_time(query.contentRoot / "box.gltf.ductmeta"), stamp);
}

TEST_F(ProjectAssetQueryTest, OrphanSidecarRetainsMissingSourceIdentity) {
    const SourceMeta meta{core::GenerateAssetIdV4(), {}};
    ASSERT_TRUE(WriteSourceMeta(query.contentRoot / "missing.gltf", meta).IsOk());
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().assets.size(), 1U);
    EXPECT_EQ(read.Unwrap().assets.front().presence, AssetSourcePresence::Missing);
    EXPECT_EQ(read.Unwrap().assets.front().assetId, meta.assetId);
}

TEST_F(ProjectAssetQueryTest, CorruptSidecarRemainsAnUnidentifiedDiagnosticRow) {
    Write("box.gltf");
    Write("box.gltf.ductmeta", "broken");
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().assets.size(), 1U);
    EXPECT_EQ(read.Unwrap().assets.front().identity, AssetIdentityState::Corrupt);
    EXPECT_FALSE(read.Unwrap().assets.front().assetId.has_value());
    EXPECT_FALSE(read.Unwrap().assets.front().diagnostic.empty());
}

TEST_F(ProjectAssetQueryTest, DuplicateSourceIdentityMarksBothOwnersInConflict) {
    const SourceMeta meta{core::GenerateAssetIdV4(), {}};
    Write("one.gltf");
    Write("two.gltf");
    ASSERT_TRUE(WriteSourceMeta(query.contentRoot / "one.gltf", meta).IsOk());
    ASSERT_TRUE(WriteSourceMeta(query.contentRoot / "two.gltf", meta).IsOk());
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().assets.size(), 2U);
    EXPECT_EQ(read.Unwrap().assets[0].identity, AssetIdentityState::Conflict);
    EXPECT_EQ(read.Unwrap().assets[1].identity, AssetIdentityState::Conflict);
}

TEST_F(ProjectAssetQueryTest, SidecarsOutsideContentParticipateInIdentityConflicts) {
    const SourceMeta meta{core::GenerateAssetIdV4(), {}};
    Write("box.gltf");
    ASSERT_TRUE(WriteSourceMeta(query.contentRoot / "box.gltf", meta).IsOk());
    ASSERT_TRUE(WriteSourceMeta(directory->Subpath("outside.gltf"), meta).IsOk());
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().assets.size(), 2U);
    EXPECT_EQ(read.Unwrap().assets[0].identity, AssetIdentityState::Conflict);
    EXPECT_EQ(read.Unwrap().assets[1].identity, AssetIdentityState::Conflict);
}

TEST_F(ProjectAssetQueryTest, DuplicateSourceAndSubassetIdentityCannotAlias) {
    const auto id = core::GenerateAssetIdV4();
    Write("box.gltf");
    ASSERT_TRUE(WriteSourceMeta(query.contentRoot / "box.gltf", {id, {{"material:0", id}}}).IsOk());
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().assets.size(), 2U);
    EXPECT_EQ(read.Unwrap().assets[0].identity, AssetIdentityState::Conflict);
    EXPECT_EQ(read.Unwrap().assets[1].identity, AssetIdentityState::Conflict);
}

TEST_F(ProjectAssetQueryTest, CorruptIndexDoesNotHideSourceCatalog) {
    Write("box.gltf");
    std::filesystem::create_directory(directory->Subpath(".duct"));
    {
        std::ofstream stream(PathForProject(query.projectRoot));
        stream << "broken";
    }
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    EXPECT_EQ(read.Unwrap().assets.size(), 1U);
    EXPECT_FALSE(read.Unwrap().indexDiagnostic.empty());
    EXPECT_EQ(read.Unwrap().assets.front().artifactState, AssetArtifactState::Unknown);
}

TEST_F(ProjectAssetQueryTest, EmptyDirectoriesAreCatalogued) {
    ASSERT_TRUE(std::filesystem::create_directory(query.contentRoot / "Empty"));
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    EXPECT_TRUE(read.Unwrap().assets.empty());
    EXPECT_EQ(read.Unwrap().folders, (std::vector<std::string>{"", "Empty"}));
}

TEST_F(ProjectAssetQueryTest, CancelledQueryCannotPublishPartialCatalog) {
    cancelled = true;
    auto read = Read();
    ASSERT_TRUE(read.IsErr());
    EXPECT_EQ(read.GetError().Code(), ErrorCode::OperationCancelled);
}

TEST_F(ProjectAssetQueryTest, EntryLimitFailsExplicitly) {
    Write("one");
    Write("two");
    query.maxEntries = 1;
    auto read = Read();
    ASSERT_TRUE(read.IsErr());
    EXPECT_EQ(read.GetError().Code(), ErrorCode::PoolExhausted);
}

TEST_F(ProjectAssetQueryTest, ContentRootEscapeIsRejected) {
    query.projectRoot = query.contentRoot;
    query.contentRoot = directory->Path();
    auto read = Read();
    ASSERT_TRUE(read.IsErr());
    EXPECT_EQ(read.GetError().Code(), ErrorCode::InvalidPath);
}

TEST_F(ProjectAssetQueryTest, SymlinkedDirectoryEscapeIsRejected) {
    auto outside = tests::TempDir::Create("asset_catalog_outside").Unwrap();
    {
        std::ofstream stream(outside.Subpath("secret.gltf"), std::ios::binary);
        stream << "outside";
    }
    std::error_code ec;
    std::filesystem::create_directory_symlink(outside.Path(), query.contentRoot / "linked", ec);
    if (ec) {
        GTEST_SKIP() << "Directory symlink creation is unavailable on this platform: "
                     << ec.message();
    }
    auto read = Read();
    ASSERT_TRUE(read.IsErr());
    EXPECT_EQ(read.GetError().Code(), ErrorCode::InvalidPath);
}

TEST_F(ProjectAssetQueryTest, MissingArtifactRetainsRecordedVersion) {
    Write("box.gltf");
    auto database = CreateDatabase(query.projectRoot);
    ASSERT_TRUE(database.IsOk());
    const auto output = directory->Subpath("Cooked/box.ductmesh");
    auto id = database.Unwrap().PrepareAsset(
        query.contentRoot / "box.gltf", duct::resource::asset_kind_ids::kMesh, 0,
        std::string(resource::Traits<resource::MeshResource>::GetTypeName()), output);
    ASSERT_TRUE(id.IsOk()) << id.GetError().Message();
    auto artifact = database.Unwrap().RecordArtifact(
        id.Unwrap(), core::Sha256Digest{}, "gltf-default-v1", "pc", "ductmesh.v2", output);
    ASSERT_TRUE(artifact.IsOk()) << artifact.GetError().Message();
    for (const auto& update : database.Unwrap().SourceMetadataUpdates()) {
        ASSERT_TRUE(WriteSourceMeta(update.sourcePath, update.metadata).IsOk());
    }
    auto bytes = WriteDatabaseToJson(database.Unwrap());
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    std::filesystem::create_directory(directory->Subpath(".duct"));
    {
        std::ofstream stream(PathForProject(query.projectRoot), std::ios::binary);
        stream.write(reinterpret_cast<const char*>(bytes.Unwrap().data()),
                     static_cast<std::streamsize>(bytes.Unwrap().size()));
        ASSERT_TRUE(stream.good());
    }
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().assets.size(), 1U);
    const auto& record = read.Unwrap().assets.front();
    EXPECT_EQ(record.artifactState, AssetArtifactState::Missing);
    ASSERT_TRUE(record.artifact.has_value());
    EXPECT_EQ(record.artifact->artifactId, artifact.Unwrap());
}

TEST_F(ProjectAssetQueryTest, KeepsLiveAndMultipleTrashedIdentitiesAtTheSameLocator) {
    Write("Main.ductscene", "live");
    const auto liveId = core::GenerateAssetIdV4();
    ASSERT_TRUE(
        WriteSourceMeta(query.contentRoot / "Main.ductscene", SourceMeta{liveId, {}}).IsOk());
    const std::array archivedIds{core::GenerateAssetIdV4(), core::GenerateAssetIdV4()};
    for (const auto id : archivedIds) {
        Archive(id, "Content/Main.ductscene", "saved", SourceMeta{id, {}});
    }
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().assets.size(), 3U);
    const auto* live = Find(read.Unwrap(), liveId);
    ASSERT_NE(live, nullptr);
    EXPECT_EQ(live->presence, AssetSourcePresence::Present);
    EXPECT_EQ(live->identity, AssetIdentityState::Valid);
    EXPECT_EQ(live->sourceAssetId, liveId);
    EXPECT_EQ(live->sourcePath, "Content/Main.ductscene");
    EXPECT_EQ(live->diagnostic.find("restore conflict"), std::string::npos);
    auto liveMeta = LoadSourceMeta(query.contentRoot / "Main.ductscene");
    ASSERT_TRUE(liveMeta.IsOk()) << liveMeta.GetError().Message();
    EXPECT_EQ(liveMeta.Unwrap().assetId, liveId);
    for (const auto id : archivedIds) {
        const auto* found = Find(read.Unwrap(), id);
        ASSERT_NE(found, nullptr);
        EXPECT_EQ(found->presence, AssetSourcePresence::Trashed);
        EXPECT_EQ(found->identity, AssetIdentityState::Valid);
        EXPECT_EQ(found->sourceAssetId, id);
        EXPECT_EQ(found->sourcePath, "Content/Main.ductscene");
        EXPECT_NE(found->diagnostic.find("restore conflict"), std::string::npos);
        auto archived = LoadSourceMeta(TrashRoot(query.projectRoot, id) / "package/Main.ductscene");
        ASSERT_TRUE(archived.IsOk()) << archived.GetError().Message();
        EXPECT_EQ(archived.Unwrap().assetId, id);
    }
}

TEST_F(ProjectAssetQueryTest, VacatedLocatorKeepsMultipleTrashedIdentities) {
    const std::array archivedIds{core::GenerateAssetIdV4(), core::GenerateAssetIdV4()};
    for (const auto id : archivedIds) {
        Archive(id, "Content/Main.ductscene", "saved", SourceMeta{id, {}});
    }
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().assets.size(), 2U);
    for (const auto id : archivedIds) {
        const auto* found = Find(read.Unwrap(), id);
        ASSERT_NE(found, nullptr);
        EXPECT_EQ(found->presence, AssetSourcePresence::Trashed);
        EXPECT_EQ(found->identity, AssetIdentityState::Valid);
        EXPECT_EQ(found->sourceAssetId, id);
        EXPECT_EQ(found->sourcePath, "Content/Main.ductscene");
        EXPECT_EQ(found->diagnostic, "Asset is in Trash.");
        auto archived = LoadSourceMeta(TrashRoot(query.projectRoot, id) / "package/Main.ductscene");
        ASSERT_TRUE(archived.IsOk()) << archived.GetError().Message();
        EXPECT_EQ(archived.Unwrap().assetId, id);
    }
}

TEST_F(ProjectAssetQueryTest, RestoreConflictLeavesOccupyingIdentityVisible) {
    Write("Main.ductscene", "live");
    const auto liveId = core::GenerateAssetIdV4();
    const auto trashedId = core::GenerateAssetIdV4();
    ASSERT_TRUE(
        WriteSourceMeta(query.contentRoot / "Main.ductscene", SourceMeta{liveId, {}}).IsOk());
    Archive(trashedId, "Content/Main.ductscene", "saved", SourceMeta{trashedId, {}});
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().assets.size(), 2U);
    const auto* live = Find(read.Unwrap(), liveId);
    const auto* trashed = Find(read.Unwrap(), trashedId);
    ASSERT_NE(live, nullptr);
    ASSERT_NE(trashed, nullptr);
    EXPECT_EQ(live->presence, AssetSourcePresence::Present);
    EXPECT_EQ(live->identity, AssetIdentityState::Valid);
    EXPECT_EQ(live->sourceAssetId, liveId);
    EXPECT_EQ(trashed->presence, AssetSourcePresence::Trashed);
    EXPECT_EQ(trashed->identity, AssetIdentityState::Valid);
    EXPECT_NE(trashed->diagnostic.find("restore conflict"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(query.contentRoot / "Main.ductscene"));
    auto liveMeta = LoadSourceMeta(query.contentRoot / "Main.ductscene");
    ASSERT_TRUE(liveMeta.IsOk()) << liveMeta.GetError().Message();
    EXPECT_EQ(liveMeta.Unwrap().assetId, liveId);
    auto archived =
        LoadSourceMeta(TrashRoot(query.projectRoot, trashedId) / "package/Main.ductscene");
    ASSERT_TRUE(archived.IsOk()) << archived.GetError().Message();
    EXPECT_EQ(archived.Unwrap().assetId, trashedId);
}

TEST_F(ProjectAssetQueryTest, OrphanSidecarAtOriginalPathIsARestoreConflict) {
    const auto liveId = core::GenerateAssetIdV4();
    const auto trashedId = core::GenerateAssetIdV4();
    ASSERT_TRUE(
        WriteSourceMeta(query.contentRoot / "Main.ductscene", SourceMeta{liveId, {}}).IsOk());
    Archive(trashedId, "Content/Main.ductscene", "saved", SourceMeta{trashedId, {}});
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().assets.size(), 2U);
    const auto* live = Find(read.Unwrap(), liveId);
    const auto* trashed = Find(read.Unwrap(), trashedId);
    ASSERT_NE(live, nullptr);
    ASSERT_NE(trashed, nullptr);
    EXPECT_EQ(live->presence, AssetSourcePresence::Missing);
    EXPECT_EQ(live->identity, AssetIdentityState::Valid);
    EXPECT_EQ(live->sourceAssetId, liveId);
    EXPECT_EQ(trashed->presence, AssetSourcePresence::Trashed);
    EXPECT_NE(trashed->diagnostic.find("restore conflict"), std::string::npos);
}

TEST_F(ProjectAssetQueryTest, SubassetsStayBoundToSourceAssetIdAcrossLocatorReuse) {
    Write("box.gltf", "live");
    const auto liveId = core::GenerateAssetIdV4();
    const auto liveChild = core::GenerateAssetIdV4();
    const auto trashedId = core::GenerateAssetIdV4();
    const auto trashedChild = core::GenerateAssetIdV4();
    ASSERT_TRUE(WriteSourceMeta(query.contentRoot / "box.gltf",
                                SourceMeta{liveId, {{"material:0", liveChild}}})
                    .IsOk());
    Archive(trashedId, "Content/box.gltf", "saved",
            SourceMeta{trashedId, {{"material:0", trashedChild}}});
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().assets.size(), 4U);
    const auto* liveSource = Find(read.Unwrap(), liveId);
    const auto* liveSubasset = Find(read.Unwrap(), liveChild);
    const auto* trashedSource = Find(read.Unwrap(), trashedId);
    const auto* trashedSubasset = Find(read.Unwrap(), trashedChild);
    ASSERT_NE(liveSource, nullptr);
    ASSERT_NE(liveSubasset, nullptr);
    ASSERT_NE(trashedSource, nullptr);
    ASSERT_NE(trashedSubasset, nullptr);
    EXPECT_EQ(liveSource->presence, AssetSourcePresence::Present);
    EXPECT_EQ(liveSource->sourceAssetId, liveId);
    EXPECT_TRUE(liveSource->subassetKey.empty());
    EXPECT_EQ(liveSubasset->sourceAssetId, liveId);
    EXPECT_EQ(liveSubasset->subassetKey, "material:0");
    EXPECT_EQ(liveSubasset->presence, AssetSourcePresence::Present);
    EXPECT_EQ(trashedSource->presence, AssetSourcePresence::Trashed);
    EXPECT_EQ(trashedSource->sourceAssetId, trashedId);
    EXPECT_EQ(trashedSubasset->sourceAssetId, trashedId);
    EXPECT_EQ(trashedSubasset->subassetKey, "material:0");
    EXPECT_EQ(trashedSubasset->presence, AssetSourcePresence::Trashed);
}

TEST_F(ProjectAssetQueryTest, LiveAndTrashSidecarsWithTheSameAssetIdAreAnIdentityConflict) {
    Write("Main.ductscene", "live");
    const auto id = core::GenerateAssetIdV4();
    ASSERT_TRUE(WriteSourceMeta(query.contentRoot / "Main.ductscene", SourceMeta{id, {}}).IsOk());
    Archive(id, "Content/Main.ductscene", "saved", SourceMeta{id, {}});
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().assets.size(), 2U);
    std::size_t matched = 0;
    for (const auto& asset : read.Unwrap().assets) {
        ASSERT_EQ(asset.assetId, id);
        EXPECT_EQ(asset.sourceAssetId, id);
        EXPECT_EQ(asset.identity, AssetIdentityState::Conflict);
        EXPECT_NE(asset.diagnostic.find("authoritative sidecars"), std::string::npos);
        ++matched;
    }
    EXPECT_EQ(matched, 2U);
    auto liveMeta = LoadSourceMeta(query.contentRoot / "Main.ductscene");
    ASSERT_TRUE(liveMeta.IsOk()) << liveMeta.GetError().Message();
    EXPECT_EQ(liveMeta.Unwrap().assetId, id);
    auto archived = LoadSourceMeta(TrashRoot(query.projectRoot, id) / "package/Main.ductscene");
    ASSERT_TRUE(archived.IsOk()) << archived.GetError().Message();
    EXPECT_EQ(archived.Unwrap().assetId, id);
}

TEST_F(ProjectAssetQueryTest, UntrackedOccupantDoesNotHideTrashedIdentity) {
    Write("Main.ductscene", "live");
    const auto trashedId = core::GenerateAssetIdV4();
    Archive(trashedId, "Content/Main.ductscene", "saved", SourceMeta{trashedId, {}});
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().assets.size(), 2U);
    const auto* trashed = Find(read.Unwrap(), trashedId);
    ASSERT_NE(trashed, nullptr);
    EXPECT_EQ(trashed->presence, AssetSourcePresence::Trashed);
    EXPECT_NE(trashed->diagnostic.find("restore conflict"), std::string::npos);
    const auto live = std::ranges::find_if(
        read.Unwrap().assets, [](const auto& asset) { return !asset.assetId.has_value(); });
    ASSERT_NE(live, read.Unwrap().assets.end());
    EXPECT_EQ(live->presence, AssetSourcePresence::Present);
    EXPECT_EQ(live->identity, AssetIdentityState::Untracked);
    EXPECT_EQ(live->sourcePath, "Content/Main.ductscene");
}

TEST_F(ProjectAssetQueryTest, ImportedInputFingerprintsReportCurrentAndChanged) {
    const std::string currentBytes = "current";
    const std::string originalBytes = "original";
    Write("alpha.gltf", currentBytes);
    Write("beta.gltf", "changed");
    const auto currentHash = core::FormatSha256Hex(core::Sha256(
        std::as_bytes(std::span<const char>{currentBytes.data(), currentBytes.size()})));
    const auto originalHash = core::FormatSha256Hex(core::Sha256(
        std::as_bytes(std::span<const char>{originalBytes.data(), originalBytes.size()})));
    SourceMeta currentMeta{core::GenerateAssetIdV4(), {}};
    currentMeta.imported = SourceImportRecord{"gltf-default-v1", {{"alpha.gltf", currentHash}}, {}};
    SourceMeta changedMeta{core::GenerateAssetIdV4(), {}};
    changedMeta.imported = SourceImportRecord{"gltf-default-v1", {{"beta.gltf", originalHash}}, {}};
    ASSERT_TRUE(WriteSourceMeta(query.contentRoot / "alpha.gltf", currentMeta).IsOk());
    ASSERT_TRUE(WriteSourceMeta(query.contentRoot / "beta.gltf", changedMeta).IsOk());
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().assets.size(), 2U);
    const auto* current = Find(read.Unwrap(), currentMeta.assetId);
    const auto* changed = Find(read.Unwrap(), changedMeta.assetId);
    ASSERT_NE(current, nullptr);
    ASSERT_NE(changed, nullptr);
    EXPECT_EQ(current->inputState, AssetInputState::Current);
    EXPECT_EQ(changed->inputState, AssetInputState::Changed);
    EXPECT_NE(changed->diagnostic.find("changed"), std::string::npos);
}

TEST_F(ProjectAssetQueryTest, FingerprintBudgetDefersRemainingInputsWithoutFailingCatalog) {
    const std::string small = "abcdefgh";
    const std::string large(32, 'x');
    Write("alpha.gltf", small);
    Write("beta.gltf", large);
    const auto smallHash = core::FormatSha256Hex(
        core::Sha256(std::as_bytes(std::span<const char>{small.data(), small.size()})));
    const auto largeHash = core::FormatSha256Hex(
        core::Sha256(std::as_bytes(std::span<const char>{large.data(), large.size()})));
    SourceMeta first{core::GenerateAssetIdV4(), {}};
    first.imported = SourceImportRecord{"gltf-default-v1", {{"alpha.gltf", smallHash}}, {}};
    SourceMeta second{core::GenerateAssetIdV4(), {}};
    second.imported = SourceImportRecord{"gltf-default-v1", {{"beta.gltf", largeHash}}, {}};
    ASSERT_TRUE(WriteSourceMeta(query.contentRoot / "alpha.gltf", first).IsOk());
    ASSERT_TRUE(WriteSourceMeta(query.contentRoot / "beta.gltf", second).IsOk());
    query.maxFingerprintBytes = 16;
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    EXPECT_EQ(read.Unwrap().folders, (std::vector<std::string>{""}));
    ASSERT_EQ(read.Unwrap().assets.size(), 2U);
    const auto* hashed = Find(read.Unwrap(), first.assetId);
    const auto* deferred = Find(read.Unwrap(), second.assetId);
    ASSERT_NE(hashed, nullptr);
    ASSERT_NE(deferred, nullptr);
    EXPECT_EQ(hashed->identity, AssetIdentityState::Valid);
    EXPECT_EQ(hashed->inputState, AssetInputState::Current);
    EXPECT_EQ(deferred->identity, AssetIdentityState::Valid);
    EXPECT_EQ(deferred->inputState, AssetInputState::Unknown);
    EXPECT_NE(deferred->diagnostic.find("verification deferred"), std::string::npos);
    EXPECT_NE(deferred->diagnostic.find("exceeds query byte budget"), std::string::npos);
}

TEST_F(ProjectAssetQueryTest, RecordedArtifactStaysCurrentWhenSourcePackageDigestMatches) {
    const std::map<std::string, std::string> fingerprints{
        {"box.gltf", HashText("gltf-source")},
        {"mesh.bin", HashText("bin-source")},
    };
    core::AssetId id{};
    PublishImportedSource(PackageDigest("box.gltf", fingerprints), id);
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    const auto* record = Find(read.Unwrap(), id);
    ASSERT_NE(record, nullptr);
    EXPECT_EQ(record->artifactState, AssetArtifactState::Recorded);
    EXPECT_EQ(record->inputState, AssetInputState::Current);
    ASSERT_TRUE(record->artifact.has_value());
    EXPECT_EQ(record->artifact->sourceContentHash, PackageDigest("box.gltf", fingerprints));
    EXPECT_TRUE(std::filesystem::is_regular_file(directory->Subpath("Cooked/box.ductmesh")));
}

TEST_F(ProjectAssetQueryTest, RecordedArtifactIsStaleWhenSourcePackageDigestDiffers) {
    constexpr std::string_view kPrevious = "previous-source-package";
    const auto recordedHash =
        core::Sha256(std::as_bytes(std::span(kPrevious.data(), kPrevious.size())));
    core::AssetId id{};
    PublishImportedSource(recordedHash, id);
    auto read = Read();
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    const auto* record = Find(read.Unwrap(), id);
    ASSERT_NE(record, nullptr);
    EXPECT_EQ(record->identity, AssetIdentityState::Valid);
    EXPECT_EQ(record->artifactState, AssetArtifactState::Recorded);
    EXPECT_EQ(record->inputState, AssetInputState::Changed);
    EXPECT_NE(record->diagnostic.find("current source package"), std::string::npos);
    ASSERT_TRUE(record->artifact.has_value());
    EXPECT_EQ(record->artifact->sourceContentHash, recordedHash);
    EXPECT_NE(record->artifact->sourceContentHash, core::Sha256Digest{});
    EXPECT_TRUE(std::filesystem::is_regular_file(directory->Subpath("Cooked/box.ductmesh")));
}

TEST_F(ProjectAssetQueryTest, OwnedInputsAreNotIndependentCatalogAssets) {
    Write("model.gltf");
    Write("model.bin");
    Write("textures/base.png");
    Write("unrelated.bin");
    SourceMeta metadata;
    metadata.assetId = core::GenerateAssetIdV4();
    metadata.attachedFiles = {"model.bin", "textures/base.png"};
    ASSERT_TRUE(WriteSourceMeta(query.contentRoot / "model.gltf", metadata).IsOk());
    auto catalog = Read();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    ASSERT_EQ(catalog.Unwrap().assets.size(), 2U);
    EXPECT_TRUE(std::ranges::none_of(catalog.Unwrap().assets, [](const auto& record) {
        return record.sourcePath == "Content/model.bin" ||
               record.sourcePath == "Content/textures/base.png";
    }));
    EXPECT_TRUE(std::ranges::any_of(catalog.Unwrap().assets, [](const auto& record) {
        return record.sourcePath == "Content/unrelated.bin";
    }));
}

TEST_F(ProjectAssetQueryTest, TextureObjectNameUsesTheMatchingMaterialSlotFingerprint) {
    Write("model.gltf");
    SourceMeta metadata;
    metadata.assetId = core::GenerateAssetIdV4();
    const auto texture = core::GenerateAssetIdV4();
    metadata.subassets.emplace("albedo:2", texture);
    metadata.imported = SourceImportRecord{"gltf-default-v1",
                                           {{"model.gltf", HashText("source")}},
                                           {"0:4:Root:absent", "1:0::absent", "2:5:Paint:present"}};
    ASSERT_TRUE(WriteSourceMeta(query.contentRoot / "model.gltf", metadata).IsOk());
    auto catalog = Read();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    const auto* record = Find(catalog.Unwrap(), texture);
    ASSERT_NE(record, nullptr);
    EXPECT_EQ(record->objectName, "Paint");
    EXPECT_EQ(record->subassetKey, "albedo:2");
}

} // namespace
} // namespace duct::asset_database
