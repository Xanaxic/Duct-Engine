#include "engine/core/hash/sha256.h"
#include "engine/core/io/atomic_file.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_database/project_asset_write_session.h"

#include <array>
#include <fstream>
#include <gtest/gtest.h>

namespace {
using namespace duct;
using namespace duct::asset_database;

std::vector<std::byte> Bytes(std::string_view text) {
    auto bytes = std::as_bytes(std::span(text.data(), text.size()));
    return {bytes.begin(), bytes.end()};
}

std::string ReadText(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

class ProjectAssetWriteSessionTest : public testing::Test {
  protected:
    void SetUp() override {
        auto created = tests::TempDir::Create("asset_write_session");
        ASSERT_TRUE(created.IsOk());
        directory.emplace(std::move(created).Unwrap());
    }
    std::optional<tests::TempDir> directory;
};

TEST_F(ProjectAssetWriteSessionTest, PublishesMetadataAndArtifactsAsOneWriteSet) {
    auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk()) << acquired.GetError().Message();
    auto writer = std::move(acquired).Unwrap();
    const auto staging = writer->StagingRoot();
    std::array updates{ProjectAssetFileUpdate{"Content/mesh.ductmeta", Bytes("identity")},
                       ProjectAssetFileUpdate{".duct/artifacts/mesh.ductmesh", Bytes("mesh")},
                       ProjectAssetFileUpdate{".duct/assets.json", Bytes("index")}};
    const std::atomic_bool cancelled = false;
    auto committed = writer->Commit(updates, cancelled);
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    EXPECT_TRUE(committed.Unwrap().cleanupDiagnostic.empty());
    EXPECT_EQ(ReadText(directory->Subpath("Content/mesh.ductmeta")), "identity");
    EXPECT_EQ(ReadText(directory->Subpath(".duct/artifacts/mesh.ductmesh")), "mesh");
    EXPECT_EQ(ReadText(directory->Subpath(".duct/assets.json")), "index");
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct/asset-transaction.json")));
    EXPECT_FALSE(std::filesystem::exists(staging));
}

TEST_F(ProjectAssetWriteSessionTest, WriterOwnershipExcludesAnotherSession) {
    auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    auto first = std::move(acquired).Unwrap();
    auto second = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(second.IsErr());
    first.reset();
    auto retried = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(retried.IsOk()) << retried.GetError().Message();
}

TEST_F(ProjectAssetWriteSessionTest, ReadSessionIsReadOnlyAndDetectsTheFirstWriter) {
    auto read = ProjectAssetReadSession::Begin(directory->Path());
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct")));
    auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    EXPECT_TRUE(read.Unwrap()->ValidatePublication().IsErr());
    auto overlapping = ProjectAssetReadSession::Begin(directory->Path());
    EXPECT_TRUE(overlapping.IsErr());
}

TEST_F(ProjectAssetWriteSessionTest, ReadSessionExcludesWriterForAnEstablishedProject) {
    {
        auto initialize = ProjectAssetWriteSession::Begin(directory->Path());
        ASSERT_TRUE(initialize.IsOk());
    }
    auto read = ProjectAssetReadSession::Begin(directory->Path());
    ASSERT_TRUE(read.IsOk());
    auto writer = ProjectAssetWriteSession::Begin(directory->Path());
    EXPECT_TRUE(writer.IsErr());
    EXPECT_TRUE(read.Unwrap()->ValidatePublication().IsOk());
}

#if defined(_WIN32)
TEST_F(ProjectAssetWriteSessionTest, WindowsDevicePathsAreRejectedBeforePublication) {
    auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    const std::atomic_bool cancelled = false;
    for (const auto* path : {"Content/NUL.glb", "Content/COM1.bin", "Content/AUX", "Content/a:b"}) {
        const std::array updates{ProjectAssetFileUpdate{path, Bytes("source")}};
        EXPECT_TRUE(acquired.Unwrap()->Commit(updates, cancelled).IsErr()) << path;
    }
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content")));
}

TEST_F(ProjectAssetWriteSessionTest, WindowsCaseAliasesCannotPublishTwoOutputsToOneFile) {
    auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    const std::array updates{ProjectAssetFileUpdate{"source.glb", Bytes("first")},
                             ProjectAssetFileUpdate{"SOURCE.GLB", Bytes("second")}};
    const std::atomic_bool cancelled = false;
    auto committed = acquired.Unwrap()->Commit(updates, cancelled);
    ASSERT_TRUE(committed.IsErr());
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("source.glb")));
}
#endif

TEST_F(ProjectAssetWriteSessionTest, CancellationDoesNotPublishAndReclaimsStaging) {
    auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    auto writer = std::move(acquired).Unwrap();
    const auto staging = writer->StagingRoot();
    const std::array updates{ProjectAssetFileUpdate{"Content/new.glb", Bytes("source")}};
    const std::atomic_bool cancelled = true;
    auto committed = writer->Commit(updates, cancelled);
    ASSERT_TRUE(committed.IsErr());
    EXPECT_EQ(committed.GetError().Code(), ErrorCode::OperationCancelled);
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content")));
    writer.reset();
    EXPECT_FALSE(std::filesystem::exists(staging));
}

TEST_F(ProjectAssetWriteSessionTest, InvalidWriteSetCannotPartiallyPublish) {
    auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    const std::array updates{ProjectAssetFileUpdate{"Content/new.glb", Bytes("source")},
                             ProjectAssetFileUpdate{"../outside", Bytes("invalid")}};
    const std::atomic_bool cancelled = false;
    auto committed = acquired.Unwrap()->Commit(updates, cancelled);
    ASSERT_TRUE(committed.IsErr());
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content")));
}

TEST_F(ProjectAssetWriteSessionTest, DuplicateTargetsAreRejectedBeforePublication) {
    auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    const std::array updates{ProjectAssetFileUpdate{"source.glb", Bytes("first")},
                             ProjectAssetFileUpdate{"source.glb", Bytes("second")}};
    const std::atomic_bool cancelled = false;
    auto committed = acquired.Unwrap()->Commit(updates, cancelled);
    ASSERT_TRUE(committed.IsErr());
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("source.glb")));
}

TEST_F(ProjectAssetWriteSessionTest, ReopenRecoversAnInterruptedUncommittedWriteSet) {
    auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    auto writer = std::move(acquired).Unwrap();
    const auto staging = writer->StagingRoot();
    ASSERT_TRUE(io::WriteTextFileAtomic(staging / "before/0", "previous").IsOk());
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/mesh.glb"), "replacement").IsOk());
    const auto beforeHash = core::FormatSha256Hex(core::Sha256(Bytes("previous")));
    const auto afterHash = core::FormatSha256Hex(core::Sha256(Bytes("replacement")));
    const auto journal =
        std::string(R"({"schemaVersion":1,"operation":")") + staging.filename().string() +
        R"(","committed":false,"directories":[],"files":[{"path":"Content/mesh.glb","beforeHash":")" +
        beforeHash + R"(","afterHash":")" + afterHash + R"("}]})";
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath(".duct/asset-transaction.json"), journal)
                    .IsOk());
    writer.reset();
    EXPECT_TRUE(std::filesystem::exists(staging));
    auto reopened = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(reopened.IsOk()) << reopened.GetError().Message();
    EXPECT_EQ(ReadText(directory->Subpath("Content/mesh.glb")), "previous");
    EXPECT_FALSE(std::filesystem::exists(staging));
}

TEST_F(ProjectAssetWriteSessionTest, CorruptJournalBlocksWriterAndPreservesEvidence) {
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath(".duct/asset-transaction.json"), "corrupt")
            .IsOk());
    auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsErr());
    EXPECT_EQ(ReadText(directory->Subpath(".duct/asset-transaction.json")), "corrupt");
}

TEST_F(ProjectAssetWriteSessionTest, RecoveryCannotRemoveUnrelatedDirectoriesOrRegularFiles) {
    for (const bool regularFile : {false, true}) {
        auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
        ASSERT_TRUE(acquired.IsOk());
        auto writer = std::move(acquired).Unwrap();
        const auto relative = regularFile ? "Content" : "Unrelated";
        if (regularFile) {
            ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath(relative), "retain").IsOk());
        } else {
            ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath(relative)));
        }
        const auto journal =
            std::string(R"({"schemaVersion":1,"operation":")") +
            writer->StagingRoot().filename().string() + R"(","committed":false,"directories":[")" +
            relative +
            R"("],"files":[{"path":"Content/source.glb","beforeHash":"","afterHash":""}]})";
        const auto journalPath = directory->Subpath(".duct/asset-transaction.json");
        ASSERT_TRUE(io::WriteTextFileAtomic(journalPath, journal).IsOk());
        writer.reset();
        auto recovery = ProjectAssetWriteSession::Begin(directory->Path());
        EXPECT_TRUE(recovery.IsErr());
        EXPECT_TRUE(std::filesystem::exists(directory->Subpath(relative)));
        EXPECT_EQ(ReadText(journalPath), journal);
        // Retire the deliberately invalid fixture to exercise the second independent case.
        ASSERT_TRUE(std::filesystem::remove(journalPath));
    }
}
TEST_F(ProjectAssetWriteSessionTest, CreatesEmptyDirectoriesAsARecoverableTransaction) {
    auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    const std::array folders{std::filesystem::path("Content/Meshes")};
    const std::atomic_bool cancelled = false;
    auto committed = acquired.Unwrap()->Commit({}, cancelled, folders);
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    EXPECT_TRUE(std::filesystem::is_empty(directory->Subpath("Content/Meshes")));
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct/asset-transaction.json")));
}

TEST_F(ProjectAssetWriteSessionTest, DirectoryCreationRejectsExistingTargetsAndCancellation) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content")));
    auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    const std::array existing{std::filesystem::path("Content")};
    const std::atomic_bool cancelled = false;
    EXPECT_TRUE(acquired.Unwrap()->Commit({}, cancelled, existing).IsErr());
    const std::array folders{std::filesystem::path("Content/Meshes")};
    const std::atomic_bool stop = true;
    EXPECT_TRUE(acquired.Unwrap()->Commit({}, stop, folders).IsErr());
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Meshes")));
}

TEST_F(ProjectAssetWriteSessionTest, ReopenRemovesAnInterruptedEmptyDirectoryCreation) {
    auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    auto writer = std::move(acquired).Unwrap();
    ASSERT_TRUE(std::filesystem::create_directories(directory->Subpath("Content/Meshes")));
    const auto journal =
        std::string(R"({"schemaVersion":2,"operation":")") +
        writer->StagingRoot().filename().string() +
        R"(","committed":false,"files":[],"newDirectories":["Content/Meshes"],"directories":["Content","Content/Meshes"]})";
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath(".duct/asset-transaction.json"), journal)
                    .IsOk());
    writer.reset();
    auto recovered = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(recovered.IsOk()) << recovered.GetError().Message();
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content")));
}

#if defined(_WIN32)
TEST_F(ProjectAssetWriteSessionTest, CaseOnlyFilenameChangePublishesRequestedSpelling) {
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/mesh.glb"), "source").IsOk());
    auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    const std::array updates{
        ProjectAssetFileUpdate{"Content/Mesh.glb", Bytes("source"), "Content/mesh.glb"}};
    const std::atomic_bool cancelled = false;
    auto committed = acquired.Unwrap()->Commit(updates, cancelled);
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    const auto entry = *std::filesystem::directory_iterator(directory->Subpath("Content"));
    EXPECT_EQ(entry.path().filename().string(), "Mesh.glb");
}
#endif

TEST_F(ProjectAssetWriteSessionTest, MixedPathSeparatorsShareOneCreatedParentRecord) {
    auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    const std::array updates{
        ProjectAssetFileUpdate{std::filesystem::path("Content") / "Meshes" / "one", Bytes("one")},
        ProjectAssetFileUpdate{"Content/Meshes/two", Bytes("two")}};
    const std::atomic_bool cancelled = false;
    auto committed = acquired.Unwrap()->Commit(updates, cancelled);
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    EXPECT_TRUE(committed.Unwrap().cleanupDiagnostic.empty());
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct/asset-transaction.json")));
}

TEST_F(ProjectAssetWriteSessionTest, RecoveryValidatesAllBackupsBeforeChangingAnyPublishedFile) {
    auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    auto writer = std::move(acquired).Unwrap();
    const auto staging = writer->StagingRoot();
    const auto before = core::FormatSha256Hex(core::Sha256(Bytes("before")));
    const auto after = core::FormatSha256Hex(core::Sha256(Bytes("after")));
    ASSERT_TRUE(io::WriteTextFileAtomic(staging / "before/0", "before").IsOk());
    ASSERT_TRUE(io::WriteTextFileAtomic(staging / "before/1", "corrupt").IsOk());
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/first.glb"), "after").IsOk());
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/second.glb"), "after").IsOk());
    const auto journal =
        std::string(R"({"schemaVersion":2,"operation":")") + staging.filename().string() +
        R"(","committed":false,"directories":[],"newDirectories":[],"files":[{"path":"Content/first.glb","beforeHash":")" +
        before + R"(","afterHash":")" + after +
        R"("},{"path":"Content/second.glb","beforeHash":")" + before + R"(","afterHash":")" +
        after + R"("}]})";
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath(".duct/asset-transaction.json"), journal)
                    .IsOk());
    writer.reset();
    EXPECT_TRUE(ProjectAssetWriteSession::Begin(directory->Path()).IsErr());
    EXPECT_EQ(ReadText(directory->Subpath("Content/first.glb")), "after");
    EXPECT_EQ(ReadText(directory->Subpath("Content/second.glb")), "after");
    EXPECT_TRUE(std::filesystem::exists(staging));
    ASSERT_TRUE(io::WriteTextFileAtomic(staging / "before/1", "before").IsOk());
    auto recovered = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(recovered.IsOk()) << recovered.GetError().Message();
    EXPECT_EQ(ReadText(directory->Subpath("Content/first.glb")), "before");
    EXPECT_EQ(ReadText(directory->Subpath("Content/second.glb")), "before");
}

TEST_F(ProjectAssetWriteSessionTest, CommittedRecoveryKeepsPublishedFilesAndRetiresJournal) {
    auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    auto writer = std::move(acquired).Unwrap();
    const auto staging = writer->StagingRoot();
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/mesh.glb"), "published").IsOk());
    const auto journal =
        std::string(R"({"schemaVersion":2,"operation":")") + staging.filename().string() +
        R"(","committed":true,"directories":[],"newDirectories":[],"files":[{"path":"Content/mesh.glb","beforeHash":"absent","afterHash":"unused"}]})";
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath(".duct/asset-transaction.json"), journal)
                    .IsOk());
    writer.reset();
    auto recovered = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(recovered.IsOk()) << recovered.GetError().Message();
    EXPECT_EQ(ReadText(directory->Subpath("Content/mesh.glb")), "published");
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct/asset-transaction.json")));
    EXPECT_FALSE(std::filesystem::exists(staging));
}

TEST_F(ProjectAssetWriteSessionTest, ReopenRestoresInterruptedFolderRelocation) {
    ASSERT_TRUE(std::filesystem::create_directories(directory->Subpath("Content/Meshes")));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Meshes/keep.txt"), "keep").IsOk());
    auto acquired = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk()) << acquired.GetError().Message();
    auto writer = std::move(acquired).Unwrap();
    const auto staging = writer->StagingRoot();
    const auto hash = core::FormatSha256Hex(core::Sha256(Bytes("keep")));
    ASSERT_TRUE(io::WriteTextFileAtomic(staging / "before/1", "keep").IsOk());
    ASSERT_TRUE(std::filesystem::create_directories(directory->Subpath("Content/Models")));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Models/keep.txt"), "keep").IsOk());
    ASSERT_TRUE(std::filesystem::remove(directory->Subpath("Content/Meshes/keep.txt")));
    const auto journal =
        std::string(R"({"schemaVersion":2,"operation":")") + staging.filename().string() +
        R"(","committed":false,"files":[{"path":"Content/Models/keep.txt","beforeHash":"","afterHash":")" +
        hash +
        R"("},{"path":"Content/Meshes/keep.txt","beforeHash":")" + hash +
        R"(","afterHash":""}],"newDirectories":["Content/Models"],"directories":["Content/Models"]})";
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath(".duct/asset-transaction.json"), journal)
                    .IsOk());
    writer.reset();
    auto recovered = ProjectAssetWriteSession::Begin(directory->Path());
    ASSERT_TRUE(recovered.IsOk()) << recovered.GetError().Message();
    EXPECT_EQ(ReadText(directory->Subpath("Content/Meshes/keep.txt")), "keep");
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Models")));
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct/asset-transaction.json")));
}

} // namespace
