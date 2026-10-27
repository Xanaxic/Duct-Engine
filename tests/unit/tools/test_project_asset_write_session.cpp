#include "engine/core/hash/sha256.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/path_codec.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_database/project_asset_write_session.h"

#include <array>
#include <fstream>
#include <gtest/gtest.h>
#include <stdexcept>
#include <string>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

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

#if defined(_WIN32)
[[nodiscard]] auto DirectoryIdentityForTest(const std::filesystem::path& path) -> std::string {
    const auto handle = CreateFileW(
        path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return {};
    BY_HANDLE_FILE_INFORMATION information{};
    const bool read = GetFileInformationByHandle(handle, &information) != 0;
    CloseHandle(handle);
    if (!read)
        return {};
    return std::to_string(information.dwVolumeSerialNumber) + ":" +
           std::to_string(information.nFileIndexHigh) + ":" +
           std::to_string(information.nFileIndexLow);
}
#endif

class ProjectAssetWriteSessionTest : public testing::Test {
  protected:
    void SetUp() override {
        auto created = tests::TempDir::Create("asset_write_session");
        ASSERT_TRUE(created.IsOk());
        directory.emplace(std::move(created).Unwrap());
    }
    std::optional<tests::TempDir> directory;
};

TEST_F(ProjectAssetWriteSessionTest, LongLightingPathsRecoverAndCanBePublishedAgain) {
    const auto folder = std::filesystem::path("Content/Scenes/GICollectionCheck_Lighting");
    const auto parent = directory->Path() / folder;
    ASSERT_TRUE(std::filesystem::create_directories(parent));
    const std::string extension = ".ductbake";
    ASSERT_LT(parent.native().size() + extension.size() + 1, 265U);
    const auto relative =
        folder /
        (std::string(265 - parent.native().size() - extension.size() - 1, 'r') + extension);
    const auto sidecar = std::filesystem::path(relative.string() + ".ductmeta");
    const auto target = directory->Path() / relative;
    std::ofstream(target, std::ios::binary) << "previous recipe";
    ASSERT_EQ(ReadText(target), "previous recipe");
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk()) << FormatError(acquired.GetError());
    auto writer = std::move(acquired).Unwrap();
    auto before = writer->CaptureBeforeHash(relative);
    ASSERT_TRUE(before.IsOk()) << FormatError(before.GetError());
    const std::array updates{FileUpdate{relative, Bytes("published recipe"), {}, before.Unwrap()},
                             FileUpdate{sidecar, Bytes("published metadata")}};
    const std::atomic_bool cancelled = false;
    EXPECT_THROW((void)writer->Commit(updates, cancelled, {}, {},
                                      [](CommitStage stage, std::size_t index) {
                                          if (stage == CommitStage::FilePublished && index == 1)
                                              throw std::runtime_error("publication interrupted");
                                      }),
                 std::runtime_error);
    EXPECT_EQ(ReadText(target), "published recipe");
    writer.reset();

    auto recovered = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(recovered.IsOk()) << FormatError(recovered.GetError());
    EXPECT_EQ(ReadText(target), "previous recipe");
    EXPECT_FALSE(std::filesystem::exists(directory->Path() / sidecar));
    const auto published = recovered.Unwrap()->Commit(updates, cancelled);
    ASSERT_TRUE(published.IsOk()) << FormatError(published.GetError());
    EXPECT_EQ(ReadText(target), "published recipe");
    EXPECT_EQ(ReadText(directory->Path() / sidecar), "published metadata");
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct/asset-transaction.json")));
}

TEST_F(ProjectAssetWriteSessionTest, ExplicitFileBudgetControlsAdmissionWithoutChangingRecovery) {
    const auto target = directory->Subpath("environment.ductenv");
    const std::string previous(2048, 'p');
    ASSERT_TRUE(io::WriteTextFileAtomic(target, previous).IsOk());
    auto admitted = WriteSession::Begin(directory->Path(), 4096);
    ASSERT_TRUE(admitted.IsOk()) << FormatError(admitted.GetError());
    auto writer = std::move(admitted).Unwrap();
    auto before = writer->CaptureBeforeHash("environment.ductenv");
    ASSERT_TRUE(before.IsOk());
    const std::array updates{
        FileUpdate{"environment.ductenv", Bytes(std::string(4096, 'n')), {}, before.Unwrap()}};
    const std::atomic_bool cancelled = false;
    EXPECT_THROW((void)writer->Commit(updates, cancelled, {}, {},
                                      [](CommitStage stage, std::size_t) {
                                          if (stage == CommitStage::FilePublished)
                                              throw std::runtime_error(
                                                  "interrupted after publication");
                                      }),
                 std::runtime_error);
    writer.reset();
    auto recovered = WriteSession::Begin(directory->Path(), 1024);
    ASSERT_TRUE(recovered.IsOk()) << FormatError(recovered.GetError());
    EXPECT_EQ(ReadText(target), previous);
    EXPECT_TRUE(recovered.Unwrap()->CaptureBeforeHash("environment.ductenv").IsErr());
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct/asset-transaction.json")));
}

TEST_F(ProjectAssetWriteSessionTest, ExplicitFileBudgetRejectsOversizedPublicationBeforeWriting) {
    auto admitted = WriteSession::Begin(directory->Path(), 1024);
    ASSERT_TRUE(admitted.IsOk());
    const std::array updates{FileUpdate{"environment.ductenv", Bytes(std::string(1025, 'n'))}};
    const std::atomic_bool cancelled = false;
    auto committed = admitted.Unwrap()->Commit(updates, cancelled);
    ASSERT_TRUE(committed.IsErr());
    EXPECT_EQ(committed.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("environment.ductenv")));
}

TEST_F(ProjectAssetWriteSessionTest,
       DefaultWriterRecoversPublishedFileBeyondIts512MiBAdmissionLimit) {
    auto admitted = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(admitted.IsOk());
    auto writer = std::move(admitted).Unwrap();
    const auto staging = writer->StagingRoot();
    const auto target = directory->Subpath("environment.ductenv");
    {
        // Extend on disk; the test and recovery need no 512 MiB resident pixel/file buffer.
        std::ofstream file(target, std::ios::binary);
        file.seekp(static_cast<std::streamoff>(kMaxFileBytes));
        file.put('\0');
        ASSERT_TRUE(file.good());
    }
    ASSERT_EQ(std::filesystem::file_size(target), std::uint64_t{kMaxFileBytes} + 1);
    ASSERT_TRUE(io::WriteTextFileAtomic(staging / "before/0", "previous").IsOk());
    const auto beforeHash = core::FormatSha256Hex(core::Sha256(Bytes("previous")));
    // Independent reference: SHA-256 of exactly 536870913 zero bytes.
    constexpr auto afterHash = "7c40fe5ce847740d0f0d0cdde3949d6585804cdec3ae61a15b923165699c8137";
    const auto journal =
        std::string(R"({"schemaVersion":4,"operation":")") + staging.filename().string() +
        R"(","committed":false,"directories":[],"newDirectories":[],"files":[{"path":"environment.ductenv","beforeSize":8,"afterSize":536870913,"beforeHash":")" +
        beforeHash + R"(","afterHash":")" + afterHash + R"("}]})";
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath(".duct/asset-transaction.json"), journal)
                    .IsOk());
    writer.reset();
    auto recovered = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(recovered.IsOk()) << FormatError(recovered.GetError());
    EXPECT_EQ(ReadText(target), "previous");
    EXPECT_FALSE(std::filesystem::exists(staging));
}

TEST_F(ProjectAssetWriteSessionTest, PublishesMetadataAndArtifactsAsOneWriteSet) {
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk()) << acquired.GetError().Message();
    auto writer = std::move(acquired).Unwrap();
    const auto staging = writer->StagingRoot();
    std::array updates{FileUpdate{"Content/mesh.ductmeta", Bytes("identity")},
                       FileUpdate{".duct/artifacts/mesh.ductmesh", Bytes("mesh")},
                       FileUpdate{".duct/assets.json", Bytes("index")}};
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
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    auto first = std::move(acquired).Unwrap();
    auto second = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(second.IsErr());
    first.reset();
    auto retried = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(retried.IsOk()) << retried.GetError().Message();
}

TEST_F(ProjectAssetWriteSessionTest, ReadSessionIsReadOnlyAndDetectsTheFirstWriter) {
    auto read = ReadSession::Begin(directory->Path());
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct")));
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    EXPECT_TRUE(read.Unwrap()->ValidatePublication().IsErr());
    auto overlapping = ReadSession::Begin(directory->Path());
    EXPECT_TRUE(overlapping.IsErr());
}

TEST_F(ProjectAssetWriteSessionTest, ReadSessionExcludesWriterForAnEstablishedProject) {
    {
        auto initialize = WriteSession::Begin(directory->Path());
        ASSERT_TRUE(initialize.IsOk());
    }
    auto read = ReadSession::Begin(directory->Path());
    ASSERT_TRUE(read.IsOk());
    auto writer = WriteSession::Begin(directory->Path());
    EXPECT_TRUE(writer.IsErr());
    EXPECT_TRUE(read.Unwrap()->ValidatePublication().IsOk());
}

#if defined(_WIN32)
TEST_F(ProjectAssetWriteSessionTest, WindowsDevicePathsAreRejectedBeforePublication) {
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    const std::atomic_bool cancelled = false;
    // Build the UTF-8 spellings through PathFromUtf8: a bare narrow path literal would depend on
    // the active code page and could reach the gate as an encoding failure instead.
    for (const auto name :
         {std::string_view{"Content/NUL.glb"}, std::string_view{"Content/COM1.bin"},
          std::string_view{"Content/AUX"}, std::string_view{"Content/a:b"},
          std::string_view{"Content/COM\xC2\xB9.glb"}}) {
        auto path = io::PathFromUtf8(name);
        ASSERT_TRUE(path.IsOk()) << path.GetError().Message();
        const std::array updates{FileUpdate{std::move(path).Unwrap(), Bytes("source")}};
        EXPECT_TRUE(acquired.Unwrap()->Commit(updates, cancelled).IsErr()) << name;
    }
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content")));
}

TEST_F(ProjectAssetWriteSessionTest, WindowsCaseAliasesCannotPublishTwoOutputsToOneFile) {
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    const std::array updates{FileUpdate{"source.glb", Bytes("first")},
                             FileUpdate{"SOURCE.GLB", Bytes("second")}};
    const std::atomic_bool cancelled = false;
    auto committed = acquired.Unwrap()->Commit(updates, cancelled);
    ASSERT_TRUE(committed.IsErr());
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("source.glb")));
}
#endif

TEST_F(ProjectAssetWriteSessionTest, CancellationDoesNotPublishAndReclaimsStaging) {
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    auto writer = std::move(acquired).Unwrap();
    const auto staging = writer->StagingRoot();
    const std::array updates{FileUpdate{"Content/new.glb", Bytes("source")}};
    const std::atomic_bool cancelled = true;
    auto committed = writer->Commit(updates, cancelled);
    ASSERT_TRUE(committed.IsErr());
    EXPECT_EQ(committed.GetError().Code(), ErrorCode::OperationCancelled);
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content")));
    writer.reset();
    EXPECT_FALSE(std::filesystem::exists(staging));
}

TEST_F(ProjectAssetWriteSessionTest, InvalidWriteSetCannotPartiallyPublish) {
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    const std::array updates{FileUpdate{"Content/new.glb", Bytes("source")},
                             FileUpdate{"../outside", Bytes("invalid")}};
    const std::atomic_bool cancelled = false;
    auto committed = acquired.Unwrap()->Commit(updates, cancelled);
    ASSERT_TRUE(committed.IsErr());
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content")));
}

TEST_F(ProjectAssetWriteSessionTest, DuplicateTargetsAreRejectedBeforePublication) {
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    const std::array updates{FileUpdate{"source.glb", Bytes("first")},
                             FileUpdate{"source.glb", Bytes("second")}};
    const std::atomic_bool cancelled = false;
    auto committed = acquired.Unwrap()->Commit(updates, cancelled);
    ASSERT_TRUE(committed.IsErr());
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("source.glb")));
}

TEST_F(ProjectAssetWriteSessionTest, SymlinkEscapeCannotPublishOutsideTheProject) {
    auto outside = duct::tests::TempDir::Create("asset_write_session_outside").Unwrap();
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content")));
    std::error_code ec;
    std::filesystem::create_directory_symlink(outside.Path(), directory->Subpath("Content/linked"),
                                              ec);
    if (ec) {
        GTEST_SKIP() << "Directory symlink creation is unavailable on this platform: "
                     << ec.message();
    }

    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk()) << acquired.GetError().Message();
    const std::array updates{FileUpdate{"Content/linked/escape.glb", Bytes("escape")}};
    const std::atomic_bool cancelled = false;
    auto committed = acquired.Unwrap()->Commit(updates, cancelled);
    ASSERT_TRUE(committed.IsErr());
    EXPECT_EQ(committed.GetError().Code(), ErrorCode::InvalidPath);
    EXPECT_FALSE(std::filesystem::exists(outside.Path() / "escape.glb"));
}

TEST_F(ProjectAssetWriteSessionTest, ReopenRecoversAnInterruptedUncommittedWriteSet) {
    auto acquired = WriteSession::Begin(directory->Path());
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
    auto reopened = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(reopened.IsOk()) << reopened.GetError().Message();
    EXPECT_EQ(ReadText(directory->Subpath("Content/mesh.glb")), "previous");
    EXPECT_FALSE(std::filesystem::exists(staging));
}

TEST_F(ProjectAssetWriteSessionTest, CorruptJournalBlocksWriterAndPreservesEvidence) {
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath(".duct/asset-transaction.json"), "corrupt")
            .IsOk());
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsErr());
    EXPECT_EQ(ReadText(directory->Subpath(".duct/asset-transaction.json")), "corrupt");
}

TEST_F(ProjectAssetWriteSessionTest, RecoveryCannotRemoveUnrelatedDirectoriesOrRegularFiles) {
    for (const bool regularFile : {false, true}) {
        auto acquired = WriteSession::Begin(directory->Path());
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
        auto recovery = WriteSession::Begin(directory->Path());
        EXPECT_TRUE(recovery.IsErr());
        EXPECT_TRUE(std::filesystem::exists(directory->Subpath(relative)));
        EXPECT_EQ(ReadText(journalPath), journal);
        // Retire the deliberately invalid fixture to exercise the second independent case.
        ASSERT_TRUE(std::filesystem::remove(journalPath));
    }
}
TEST_F(ProjectAssetWriteSessionTest, CreatesEmptyDirectoriesAsARecoverableTransaction) {
    auto acquired = WriteSession::Begin(directory->Path());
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
    auto acquired = WriteSession::Begin(directory->Path());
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
    auto acquired = WriteSession::Begin(directory->Path());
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
    auto recovered = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(recovered.IsOk()) << recovered.GetError().Message();
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content")));
}

#if defined(_WIN32)
TEST_F(ProjectAssetWriteSessionTest, CaseOnlyFilenameChangePublishesRequestedSpelling) {
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/mesh.glb"), "source").IsOk());
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    const std::array updates{FileUpdate{"Content/Mesh.glb", Bytes("source"), "Content/mesh.glb",
                                        core::FormatSha256Hex(core::Sha256(Bytes("source")))}};
    const std::atomic_bool cancelled = false;
    auto committed = acquired.Unwrap()->Commit(updates, cancelled);
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    const auto entry = *std::filesystem::directory_iterator(directory->Subpath("Content"));
    EXPECT_EQ(entry.path().filename().string(), "Mesh.glb");
}

TEST_F(ProjectAssetWriteSessionTest, CaseOnlyDirectoryRelocationPublishesRequestedSpelling) {
    ASSERT_TRUE(std::filesystem::create_directories(directory->Subpath("Content/models")));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/models/keep.txt"), "keep").IsOk());
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    const std::atomic_bool cancelled = false;
    auto committed = acquired.Unwrap()->Commit(
        {}, cancelled, {}, DirectoryRelocation{"Content/models", "Content/Models"});
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    const auto entry = *std::filesystem::directory_iterator(directory->Subpath("Content"));
    EXPECT_EQ(entry.path().filename().string(), "Models");
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Models/keep.txt")));
}

TEST_F(ProjectAssetWriteSessionTest, CaseOnlyDirectoryRelocationRecoversFromIntermediate) {
    ASSERT_TRUE(std::filesystem::create_directories(directory->Subpath("Content/models")));
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    auto writer = std::move(acquired).Unwrap();
    const auto operation = writer->StagingRoot().filename().string();
    const auto identity = DirectoryIdentityForTest(directory->Subpath("Content/models"));
    ASSERT_FALSE(identity.empty());
    const auto intermediate = directory->Subpath("Content/rename-" + operation);
    std::filesystem::rename(directory->Subpath("Content/models"), intermediate);
    const auto journal =
        std::string(R"({"schemaVersion":3,"operation":")") + operation +
        R"(","committed":false,"files":[],"directories":[],"newDirectories":[],)" +
        R"("relocation":{"source":"Content/models","destination":"Content/Models",)" +
        R"("identity":")" + identity + R"(","intermediate":"Content/rename-)" + operation +
        R"("}})";
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath(".duct/asset-transaction.json"), journal)
                    .IsOk());
    writer.reset();
    auto recovered = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(recovered.IsOk()) << recovered.GetError().Message();
    const auto entry = *std::filesystem::directory_iterator(directory->Subpath("Content"));
    EXPECT_EQ(entry.path().filename().string(), "models");
    EXPECT_FALSE(std::filesystem::exists(intermediate));
}
#endif

TEST_F(ProjectAssetWriteSessionTest, MixedPathSeparatorsShareOneCreatedParentRecord) {
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    const std::array updates{
        FileUpdate{std::filesystem::path("Content") / "Meshes" / "one", Bytes("one")},
        FileUpdate{"Content/Meshes/two", Bytes("two")}};
    const std::atomic_bool cancelled = false;
    auto committed = acquired.Unwrap()->Commit(updates, cancelled);
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    EXPECT_TRUE(committed.Unwrap().cleanupDiagnostic.empty());
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct/asset-transaction.json")));
}

TEST_F(ProjectAssetWriteSessionTest, RecoveryValidatesAllBackupsBeforeChangingAnyPublishedFile) {
    auto acquired = WriteSession::Begin(directory->Path());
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
    EXPECT_TRUE(WriteSession::Begin(directory->Path()).IsErr());
    EXPECT_EQ(ReadText(directory->Subpath("Content/first.glb")), "after");
    EXPECT_EQ(ReadText(directory->Subpath("Content/second.glb")), "after");
    EXPECT_TRUE(std::filesystem::exists(staging));
    ASSERT_TRUE(io::WriteTextFileAtomic(staging / "before/1", "before").IsOk());
    auto recovered = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(recovered.IsOk()) << recovered.GetError().Message();
    EXPECT_EQ(ReadText(directory->Subpath("Content/first.glb")), "before");
    EXPECT_EQ(ReadText(directory->Subpath("Content/second.glb")), "before");
}

TEST_F(ProjectAssetWriteSessionTest, CommittedRecoveryKeepsPublishedFilesAndRetiresJournal) {
    auto acquired = WriteSession::Begin(directory->Path());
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
    auto recovered = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(recovered.IsOk()) << recovered.GetError().Message();
    EXPECT_EQ(ReadText(directory->Subpath("Content/mesh.glb")), "published");
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct/asset-transaction.json")));
    EXPECT_FALSE(std::filesystem::exists(staging));
}

TEST_F(ProjectAssetWriteSessionTest, ReopenRestoresInterruptedFolderRelocation) {
    ASSERT_TRUE(std::filesystem::create_directories(directory->Subpath("Content/Meshes")));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Meshes/keep.txt"), "keep").IsOk());
    auto acquired = WriteSession::Begin(directory->Path());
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
        hash + R"("},{"path":"Content/Meshes/keep.txt","beforeHash":")" + hash +
        R"(","afterHash":""}],"newDirectories":["Content/Models"],"directories":["Content/Models"]})";
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath(".duct/asset-transaction.json"), journal)
                    .IsOk());
    writer.reset();
    auto recovered = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(recovered.IsOk()) << recovered.GetError().Message();
    EXPECT_EQ(ReadText(directory->Subpath("Content/Meshes/keep.txt")), "keep");
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Models")));
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct/asset-transaction.json")));
}

} // namespace

TEST_F(ProjectAssetWriteSessionTest, RejectsAChangedPreparedSourceBeforeDeletingAnyFile) {
    const auto source = directory->Subpath("Content/scene.ductscene");
    ASSERT_TRUE(io::WriteTextFileAtomic(source, "revision-one").IsOk());
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    auto expected = acquired.Unwrap()->CaptureBeforeHash("Content/scene.ductscene");
    ASSERT_TRUE(expected.IsOk());
    const std::array updates{
        FileUpdate{"Content/renamed.ductscene", Bytes("revision-one")},
        FileUpdate{"Content/scene.ductscene", std::nullopt, {}, expected.Unwrap()}};
    ASSERT_TRUE(io::WriteTextFileAtomic(source, "revision-two").IsOk());
    const std::atomic_bool cancelled = false;
    EXPECT_TRUE(acquired.Unwrap()->Commit(updates, cancelled).IsErr());
    EXPECT_EQ(ReadText(source), "revision-two");
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/renamed.ductscene")));
}

TEST_F(ProjectAssetWriteSessionTest, RejectsACompetingDestinationInsteadOfReplacingIt) {
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    const std::array updates{FileUpdate{"Content/scene.ductscene", Bytes("prepared")}};
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/scene.ductscene"), "external").IsOk());
    const std::atomic_bool cancelled = false;
    EXPECT_TRUE(acquired.Unwrap()->Commit(updates, cancelled).IsErr());
    EXPECT_EQ(ReadText(directory->Subpath("Content/scene.ductscene")), "external");
}

TEST_F(ProjectAssetWriteSessionTest, RelocatesTheDirectoryWithItsLatestSourceBytes) {
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/Scenes/main"), "first").IsOk());
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Scenes/main"), "latest").IsOk());
    const std::atomic_bool cancelled = false;
    auto committed = acquired.Unwrap()->Commit(
        {}, cancelled, {}, DirectoryRelocation{"Content/Scenes", "Content/Worlds"});
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    EXPECT_EQ(ReadText(directory->Subpath("Content/Worlds/main")), "latest");
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Scenes")));
}

class ProjectAssetRelocationRecoveryTest : public ProjectAssetWriteSessionTest,
                                           public testing::WithParamInterface<CommitStage> {};

TEST_P(ProjectAssetRelocationRecoveryTest, RestoresTheTransactionAtEveryPublicationBoundary) {
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Scenes/meta"), "before").IsOk());
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    auto writer = std::move(acquired).Unwrap();
    const std::array updates{FileUpdate{"Content/Worlds/meta",
                                        Bytes("after"),
                                        {},
                                        core::FormatSha256Hex(core::Sha256(Bytes("before")))}};
    const std::atomic_bool cancelled = false;
    const auto interrupt = [stage = GetParam()](CommitStage current, std::size_t) {
        if (stage == current)
            throw std::runtime_error("publication interrupted");
    };
    EXPECT_THROW((void)writer->Commit(updates, cancelled, {},
                                      DirectoryRelocation{"Content/Scenes", "Content/Worlds"},
                                      interrupt),
                 std::runtime_error);
    writer.reset();
    auto recovered = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(recovered.IsOk()) << recovered.GetError().Message();
    const bool committed = GetParam() == CommitStage::CommitMarked;
    EXPECT_EQ(
        ReadText(directory->Subpath(committed ? "Content/Worlds/meta" : "Content/Scenes/meta")),
        committed ? "after" : "before");
    EXPECT_FALSE(std::filesystem::exists(
        directory->Subpath(committed ? "Content/Scenes" : "Content/Worlds")));
}

INSTANTIATE_TEST_SUITE_P(Publication, ProjectAssetRelocationRecoveryTest,
                         testing::Values(CommitStage::JournalPrepared,
                                         CommitStage::DirectoryRelocated,
                                         CommitStage::FilePublished, CommitStage::CommitMarked));

TEST_F(ProjectAssetWriteSessionTest, RecoveryPreservesExternalEditsInARelocatedDirectory) {
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Scenes/meta"), "before").IsOk());
    auto acquired = WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk());
    auto writer = std::move(acquired).Unwrap();
    const std::array updates{FileUpdate{"Content/Worlds/meta",
                                        Bytes("after"),
                                        {},
                                        core::FormatSha256Hex(core::Sha256(Bytes("before")))}};
    const std::atomic_bool cancelled = false;
    const auto interrupt = [&](CommitStage current, std::size_t) {
        if (current == CommitStage::FilePublished) {
            ASSERT_TRUE(
                io::WriteTextFileAtomic(directory->Subpath("Content/Worlds/meta"), "external")
                    .IsOk());
            throw std::runtime_error("publication interrupted");
        }
    };
    EXPECT_THROW((void)writer->Commit(updates, cancelled, {},
                                      DirectoryRelocation{"Content/Scenes", "Content/Worlds"},
                                      interrupt),
                 std::runtime_error);
    writer.reset();
    EXPECT_TRUE(WriteSession::Begin(directory->Path()).IsErr());
    EXPECT_EQ(ReadText(directory->Subpath("Content/Worlds/meta")), "external");
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath(".duct/asset-transaction.json")));
}
