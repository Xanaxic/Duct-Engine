#include "engine/core/hash/sha256.h"
#include "engine/core/identity/project_id.h"
#include "engine/core/io/path_codec.h"
#include "engine/tools/editor_project/project_index.h"

#include "tests/shared/temp_dir.h"

#include <array>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <span>
#include <sstream>
#include <string>
#include <string_view>

#ifndef DUCT_PROJECT_COMPAT_FIXTURE_DIR
#error "DUCT_PROJECT_COMPAT_FIXTURE_DIR must point to the checked-in project compatibility fixtures"
#endif

namespace {

using duct::core::ProjectId;
using duct::editor_project::EditorProjectIndex;
using duct::editor_project::EditorProjectIndexEntry;
using duct::editor_project::EditorProjectIndexEntryState;
using duct::editor_project::LoadProjectIndex;
using duct::editor_project::MarkProjectIndexEntryMissing;
using duct::editor_project::RemoveProjectIndexEntry;
using duct::editor_project::SaveProjectIndexAtomic;
using duct::editor_project::SetProjectIndexEntryState;
using duct::editor_project::UpsertProjectIndexEntry;

constexpr std::string_view kHistoricalIndexHash =
    "d1537416a8449e5035fbdfa3a52b95c05520613adbb50389b3d0a907048076cb";
constexpr std::string_view kStatesUnicodeIndexHash =
    "55cb8a51cb0baec24eae698efa79ae9227d6a3841b43d2b35f1fc08d56da7e68";

[[nodiscard]] auto Utf8(std::u8string_view text) -> std::string {
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

[[nodiscard]] auto NativePath(std::u8string_view text) -> std::filesystem::path {
    return std::filesystem::path{std::u8string{text}};
}

[[nodiscard]] auto ReadFile(const std::filesystem::path& path) -> std::string {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

[[nodiscard]] auto FixturePath(std::string_view relativePath) -> std::filesystem::path {
    return std::filesystem::path{DUCT_PROJECT_COMPAT_FIXTURE_DIR} /
           std::filesystem::path{relativePath};
}

[[nodiscard]] auto Sha256Hex(std::string_view text) -> std::string {
    const auto chars = std::span<const char>{text.data(), text.size()};
    return duct::core::FormatSha256Hex(duct::core::Sha256(std::as_bytes(chars)));
}

[[nodiscard]] auto GenericUtf8(const std::filesystem::path& path) -> std::string {
    auto encoded = duct::io::PathToGenericUtf8(path);
    if (encoded.IsErr()) {
        ADD_FAILURE() << encoded.GetError().Message();
        return {};
    }
    return std::move(encoded).Unwrap();
}

[[nodiscard]] auto ProjectIdA() -> ProjectId {
    return duct::core::ParseProjectId("8f657739-57db-4fc8-b0a8-46fd018ae5e8").Unwrap();
}

[[nodiscard]] auto ProjectIdB() -> ProjectId {
    return duct::core::ParseProjectId("a2c4b2df-6d0b-4e58-9d7f-cd5a25c6a0f1").Unwrap();
}

void WriteFile(const std::filesystem::path& path, std::string_view text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

[[nodiscard]] auto MakeEntry(const std::filesystem::path& projectPath) -> EditorProjectIndexEntry {
    return EditorProjectIndexEntry{
        .projectId = ProjectIdA(),
        .displayName = "Sandbox",
        .projectFilePath = projectPath,
        .projectRootPath = projectPath.parent_path(),
        .engineVersion = "0.1-test",
        .lastOpenedUnixSeconds = 100,
        .lastSeenUnixSeconds = 200,
        .favorite = true,
        .state = EditorProjectIndexEntryState::Valid,
    };
}

} // namespace

TEST(EditorProjectIndex, HistoricalV1FixtureLoadsWithoutRewritingBytes) {
    const auto sourcePath = FixturePath("project_index/historical-valid-186e6cac.toml");
    const std::string sourceBytes = ReadFile(sourcePath);
    ASSERT_EQ(Sha256Hex(sourceBytes), kHistoricalIndexHash);

    auto temp = duct::tests::TempDir::Create("editor_project_index_historical_v1").Unwrap();
    const auto indexPath = temp.Subpath("recent_projects.toml");
    WriteFile(indexPath, sourceBytes);

    auto loaded = LoadProjectIndex(indexPath);

    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_EQ(ReadFile(indexPath), sourceBytes);
    const auto& index = loaded.Unwrap();
    EXPECT_EQ(index.version, 1U);
    ASSERT_EQ(index.entries.size(), 1U);
    const auto& entry = index.entries.front();
    EXPECT_EQ(entry.projectId, ProjectIdA());
    EXPECT_EQ(entry.displayName, "Sandbox");
    EXPECT_EQ(GenericUtf8(entry.projectFilePath), "D:/Projects/Sandbox/Sandbox.ductproj");
    EXPECT_EQ(GenericUtf8(entry.projectRootPath), "D:/Projects/Sandbox");
    EXPECT_EQ(entry.engineVersion, "0.1-test");
    EXPECT_EQ(entry.lastOpenedUnixSeconds, 100U);
    EXPECT_EQ(entry.lastSeenUnixSeconds, 200U);
    EXPECT_TRUE(entry.favorite);
    EXPECT_EQ(entry.state, EditorProjectIndexEntryState::Valid);
    EXPECT_TRUE(entry.diagnostic.empty());
}

TEST(EditorProjectIndex, V1FixtureAcceptsReorderedUnicodeMissingAndCorruptEntries) {
    const auto sourcePath = FixturePath("project_index/contract-states-unicode-reordered.toml");
    const std::string sourceBytes = ReadFile(sourcePath);
    ASSERT_EQ(Sha256Hex(sourceBytes), kStatesUnicodeIndexHash);

    auto temp = duct::tests::TempDir::Create("editor_project_index_contract_v1").Unwrap();
    const auto indexPath = temp.Subpath("recent_projects.toml");
    WriteFile(indexPath, sourceBytes);

    auto loaded = LoadProjectIndex(indexPath);

    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_EQ(ReadFile(indexPath), sourceBytes);
    const auto& entries = loaded.Unwrap().entries;
    ASSERT_EQ(entries.size(), 2U);

    EXPECT_EQ(entries[0].projectId, ProjectIdB());
    EXPECT_EQ(entries[0].displayName, Utf8(u8"缺失项目🚀"));
    EXPECT_EQ(GenericUtf8(entries[0].projectFilePath), Utf8(u8"D:/项目/缺失项目/游戏🚀.ductproj"));
    EXPECT_EQ(entries[0].state, EditorProjectIndexEntryState::Missing);
    EXPECT_EQ(entries[0].diagnostic, "Project file was not found");
    EXPECT_FALSE(entries[0].favorite);

    EXPECT_EQ(duct::core::FormatGuid(entries[1].projectId), "d94d5c1f-7a46-4c90-995b-4ed20bb16f42");
    EXPECT_EQ(entries[1].displayName, Utf8(u8"损坏项目🎮"));
    EXPECT_EQ(GenericUtf8(entries[1].projectRootPath), Utf8(u8"D:/项目/损坏项目"));
    EXPECT_EQ(entries[1].state, EditorProjectIndexEntryState::Corrupt);
    EXPECT_EQ(entries[1].diagnostic, "Project manifest is corrupt");
    EXPECT_TRUE(entries[1].favorite);
}

TEST(EditorProjectIndex, InvalidV1FixturesFailClosedWithoutRewritingBytes) {
    struct InvalidFixtureCase {
        std::string_view relativePath;
        std::string_view sha256;
    };
    constexpr std::array cases{
        InvalidFixtureCase{
            .relativePath = "project_index/invalid-duplicate-project-id-186e6cac.toml",
            .sha256 = "3fd936b81972d6d592ed69d0c4b7e3365e1364711499b0420863eca741f80c55",
        },
        InvalidFixtureCase{
            .relativePath = "project_index/invalid-unsupported-version.toml",
            .sha256 = "9d37cc03826d464017828c29a86b5899e3638ac13c45048014e3c4384b72d78a",
        },
    };

    auto temp = duct::tests::TempDir::Create("editor_project_index_invalid_fixtures").Unwrap();
    for (std::size_t i = 0; i < cases.size(); ++i) {
        SCOPED_TRACE(cases[i].relativePath);
        const std::string sourceBytes = ReadFile(FixturePath(cases[i].relativePath));
        ASSERT_EQ(Sha256Hex(sourceBytes), cases[i].sha256);
        const auto indexPath = temp.Subpath("invalid-" + std::to_string(i) + ".toml");
        WriteFile(indexPath, sourceBytes);

        auto loaded = LoadProjectIndex(indexPath);

        ASSERT_TRUE(loaded.IsErr());
        EXPECT_EQ(loaded.GetError().Code(), duct::ErrorCode::FileCorrupted);
        EXPECT_EQ(ReadFile(indexPath), sourceBytes);
    }
}

TEST(EditorProjectIndex, MissingFileLoadsEmptyIndex) {
    auto temp = duct::tests::TempDir::Create("editor_project_index_missing").Unwrap();

    auto result = LoadProjectIndex(temp.Path() / "missing.toml");

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(result.Unwrap().entries.empty());
}

TEST(EditorProjectIndex, RoundTripSaveLoadPreservesFields) {
    auto temp = duct::tests::TempDir::Create("editor_project_index_roundtrip").Unwrap();
    const auto projectPath = temp.Path() / "Project" / "Sandbox.ductproj";
    WriteFile(projectPath, "project");

    EditorProjectIndex index;
    ASSERT_TRUE(UpsertProjectIndexEntry(index, MakeEntry(projectPath)).IsOk());

    const auto indexPath = temp.Path() / "index" / "projects.toml";
    auto save = SaveProjectIndexAtomic(index, indexPath);
    ASSERT_TRUE(save.IsOk()) << save.GetError().Message();

    auto loaded = LoadProjectIndex(indexPath);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    ASSERT_EQ(loaded.Unwrap().entries.size(), 1u);

    const auto& entry = loaded.Unwrap().entries.front();
    EXPECT_EQ(entry.projectId, ProjectIdA());
    EXPECT_EQ(entry.displayName, "Sandbox");
    EXPECT_EQ(entry.projectFilePath, std::filesystem::weakly_canonical(projectPath));
    EXPECT_EQ(entry.projectRootPath, std::filesystem::weakly_canonical(projectPath.parent_path()));
    EXPECT_EQ(entry.engineVersion, "0.1-test");
    EXPECT_EQ(entry.lastOpenedUnixSeconds, 100u);
    EXPECT_EQ(entry.lastSeenUnixSeconds, 200u);
    EXPECT_TRUE(entry.favorite);
    EXPECT_EQ(entry.state, EditorProjectIndexEntryState::Valid);
}

TEST(EditorProjectIndex, UnicodePathsPersistAsUtf8AndKeepProjectIdentity) {
    auto temp = duct::tests::TempDir::Create("editor_project_index_unicode").Unwrap();
    const auto projectPath = temp.Path() / NativePath(u8"项目🚀") / NativePath(u8"游戏🎮.ductproj");
    WriteFile(projectPath, "project");

    EditorProjectIndex index;
    auto entry = MakeEntry(projectPath);
    entry.displayName = Utf8(u8"项目🚀");
    ASSERT_TRUE(UpsertProjectIndexEntry(index, std::move(entry)).IsOk());

    const auto indexPath = temp.Path() / "index" / "projects.toml";
    auto saved = SaveProjectIndexAtomic(index, indexPath);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    const auto bytes = ReadFile(indexPath);
    EXPECT_NE(bytes.find(Utf8(u8"项目🚀")), std::string::npos);
    EXPECT_NE(bytes.find(Utf8(u8"游戏🎮.ductproj")), std::string::npos);

    auto loaded = LoadProjectIndex(indexPath);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    ASSERT_EQ(loaded.Unwrap().entries.size(), 1U);
    EXPECT_EQ(loaded.Unwrap().entries.front().projectId, ProjectIdA());
    EXPECT_EQ(loaded.Unwrap().entries.front().projectFilePath,
              std::filesystem::weakly_canonical(projectPath));
    EXPECT_EQ(loaded.Unwrap().entries.front().displayName, Utf8(u8"项目🚀"));
}

TEST(EditorProjectIndex, InvalidUtf8PathFieldIsRejectedAsCorruptV1Data) {
    auto temp = duct::tests::TempDir::Create("editor_project_index_invalid_utf8").Unwrap();
    const auto indexPath = temp.Path() / "projects.toml";
    std::string text = "[project_index]\nversion = 1\n\n[[project]]\n"
                       "id = \"8f657739-57db-4fc8-b0a8-46fd018ae5e8\"\n"
                       "display_name = \"Invalid UTF-8\"\n"
                       "project_file_path = \"";
    text.append("\xF0\x28\x8C\x28", 4);
    text += "\"\n"
            "project_root_path = \"C:/Projects\"\n"
            "engine_version = \"0.1-test\"\n"
            "last_opened_unix_seconds = 100\n"
            "last_seen_unix_seconds = 200\n"
            "favorite = false\n"
            "state = \"valid\"\n"
            "diagnostic = \"\"\n";
    std::filesystem::create_directories(indexPath.parent_path());
    std::ofstream out(indexPath, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();

    auto loaded = LoadProjectIndex(indexPath);

    ASSERT_TRUE(loaded.IsErr());
    EXPECT_EQ(loaded.GetError().Code(), duct::ErrorCode::FileCorrupted);
}

TEST(EditorProjectIndex, UpsertStableProjectIdDoesNotDuplicate) {
    auto temp = duct::tests::TempDir::Create("editor_project_index_upsert").Unwrap();
    const auto projectPath = temp.Path() / "Project" / "Sandbox.ductproj";
    WriteFile(projectPath, "project");

    EditorProjectIndex index;
    auto entry = MakeEntry(projectPath);
    ASSERT_TRUE(UpsertProjectIndexEntry(index, entry).IsOk());

    entry.displayName = "Renamed";
    entry.lastSeenUnixSeconds = 300;
    ASSERT_TRUE(UpsertProjectIndexEntry(index, entry).IsOk());

    ASSERT_EQ(index.entries.size(), 1u);
    EXPECT_EQ(index.entries.front().projectId, ProjectIdA());
    EXPECT_EQ(index.entries.front().displayName, "Renamed");
    EXPECT_EQ(index.entries.front().lastSeenUnixSeconds, 300u);
}

TEST(EditorProjectIndex, RemoveOnlyRemovesIndexEntry) {
    auto temp = duct::tests::TempDir::Create("editor_project_index_remove").Unwrap();
    const auto projectPath = temp.Path() / "Project" / "Sandbox.ductproj";
    WriteFile(projectPath, "project");

    EditorProjectIndex index;
    ASSERT_TRUE(UpsertProjectIndexEntry(index, MakeEntry(projectPath)).IsOk());

    auto remove = RemoveProjectIndexEntry(index, ProjectIdA());
    ASSERT_TRUE(remove.IsOk()) << remove.GetError().Message();

    EXPECT_TRUE(index.entries.empty());
    EXPECT_TRUE(std::filesystem::exists(projectPath));
}

TEST(EditorProjectIndex, RemoveMissingProjectIdReturnsFileNotFound) {
    auto temp = duct::tests::TempDir::Create("editor_project_index_remove_missing").Unwrap();
    const auto projectPath = temp.Path() / "Project" / "Sandbox.ductproj";
    WriteFile(projectPath, "project");

    EditorProjectIndex index;
    ASSERT_TRUE(UpsertProjectIndexEntry(index, MakeEntry(projectPath)).IsOk());

    auto remove = RemoveProjectIndexEntry(index, ProjectIdB());

    ASSERT_TRUE(remove.IsErr());
    EXPECT_EQ(remove.GetError().Code(), duct::ErrorCode::FileNotFound);
    ASSERT_EQ(index.entries.size(), 1u);
    EXPECT_EQ(index.entries.front().projectId, ProjectIdA());
}

TEST(EditorProjectIndex, CorruptFileReturnsErr) {
    auto temp = duct::tests::TempDir::Create("editor_project_index_corrupt").Unwrap();
    const auto indexPath = temp.Path() / "projects.toml";
    WriteFile(indexPath, "not a valid project index\n");

    auto result = LoadProjectIndex(indexPath);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::FileCorrupted);
}

TEST(EditorProjectIndex, MarkMissingKeepsStableIdentityAndPathFields) {
    auto temp = duct::tests::TempDir::Create("editor_project_index_missing_state").Unwrap();
    const auto projectPath = temp.Path() / "Project" / "Sandbox.ductproj";
    WriteFile(projectPath, "project");

    EditorProjectIndex index;
    ASSERT_TRUE(UpsertProjectIndexEntry(index, MakeEntry(projectPath)).IsOk());

    auto mark = MarkProjectIndexEntryMissing(index, ProjectIdA(), "Project file was not found");
    ASSERT_TRUE(mark.IsOk()) << mark.GetError().Message();

    ASSERT_EQ(index.entries.size(), 1u);
    const auto& entry = index.entries.front();
    EXPECT_EQ(entry.projectId, ProjectIdA());
    EXPECT_EQ(entry.displayName, "Sandbox");
    EXPECT_EQ(entry.projectFilePath, std::filesystem::weakly_canonical(projectPath));
    EXPECT_EQ(entry.state, EditorProjectIndexEntryState::Missing);
    EXPECT_EQ(entry.diagnostic, "Project file was not found");
}

TEST(EditorProjectIndex, SetEntryStateSupportsCorruptWithoutChangingIdentity) {
    auto temp = duct::tests::TempDir::Create("editor_project_index_corrupt_state").Unwrap();
    const auto projectPath = temp.Path() / "Project" / "Sandbox.ductproj";
    WriteFile(projectPath, "project");

    EditorProjectIndex index;
    ASSERT_TRUE(UpsertProjectIndexEntry(index, MakeEntry(projectPath)).IsOk());

    auto mark = SetProjectIndexEntryState(
        index, ProjectIdA(), EditorProjectIndexEntryState::Corrupt, "Project manifest is corrupt");
    ASSERT_TRUE(mark.IsOk()) << mark.GetError().Message();

    ASSERT_EQ(index.entries.size(), 1u);
    const auto& entry = index.entries.front();
    EXPECT_EQ(entry.projectId, ProjectIdA());
    EXPECT_EQ(entry.projectFilePath, std::filesystem::weakly_canonical(projectPath));
    EXPECT_EQ(entry.state, EditorProjectIndexEntryState::Corrupt);
    EXPECT_EQ(entry.diagnostic, "Project manifest is corrupt");
}

TEST(EditorProjectIndex, UpsertAcceptsDistinctStableProjectIdsForSamePath) {
    auto temp = duct::tests::TempDir::Create("editor_project_index_stable_id").Unwrap();
    const auto projectPath = temp.Path() / "Project" / "Sandbox.ductproj";
    WriteFile(projectPath, "project");

    EditorProjectIndex index;
    auto first = MakeEntry(projectPath);
    auto second = first;
    second.projectId = ProjectIdB();
    second.displayName = "Sandbox Copy";

    ASSERT_TRUE(UpsertProjectIndexEntry(index, first).IsOk());
    ASSERT_TRUE(UpsertProjectIndexEntry(index, second).IsOk());

    ASSERT_EQ(index.entries.size(), 2u);
    EXPECT_EQ(index.entries[0].projectId, ProjectIdA());
    EXPECT_EQ(index.entries[1].projectId, ProjectIdB());
}
