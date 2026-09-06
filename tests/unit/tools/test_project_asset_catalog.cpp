#include "engine/resource/resource_types/mesh_resource.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_database/project_asset_catalog.h"

#include <fstream>
#include <gtest/gtest.h>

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
    auto Read() -> Result<ProjectAssetCatalog> { return QueryProjectAssets(query, cancelled); }
    std::optional<tests::TempDir> directory;
    ProjectAssetQuery query;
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
        std::ofstream stream(AssetDatabasePathForProject(query.projectRoot));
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

TEST_F(ProjectAssetQueryTest, MissingArtifactRetainsRecordedVersion) {
    Write("box.gltf");
    auto database = CreateAssetDatabase(query.projectRoot);
    ASSERT_TRUE(database.IsOk());
    const auto output = directory->Subpath("Cooked/box.ductmesh");
    auto id = database.Unwrap().PrepareAsset(
        query.contentRoot / "box.gltf", resource::ManifestAssetKind::Mesh, 0,
        std::string(resource::ResourceTraits<resource::MeshResource>::GetTypeName()), output);
    ASSERT_TRUE(id.IsOk()) << id.GetError().Message();
    auto artifact = database.Unwrap().RecordArtifact(
        id.Unwrap(), core::Sha256Digest{}, "gltf-default-v1", "pc", "ductmesh.v2", output);
    ASSERT_TRUE(artifact.IsOk()) << artifact.GetError().Message();
    for (const auto& update : database.Unwrap().SourceMetadataUpdates()) {
        ASSERT_TRUE(WriteSourceMeta(update.sourcePath, update.metadata).IsOk());
    }
    auto bytes = WriteAssetDatabaseToJson(database.Unwrap());
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    std::filesystem::create_directory(directory->Subpath(".duct"));
    {
        std::ofstream stream(AssetDatabasePathForProject(query.projectRoot), std::ios::binary);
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

} // namespace
} // namespace duct::asset_database
