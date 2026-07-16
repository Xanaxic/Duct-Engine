#include "engine/core/identity/project_id.h"
#include "engine/tools/editor_project/project_index.h"

#include "tests/shared/temp_dir.h"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <sstream>
#include <string>
#include <string_view>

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

[[nodiscard]] auto ProjectIdA() -> ProjectId {
    return duct::core::ParseProjectId("8f657739-57db-4fc8-b0a8-46fd018ae5e8").Unwrap();
}

[[nodiscard]] auto ProjectIdB() -> ProjectId {
    return duct::core::ParseProjectId("a2c4b2df-6d0b-4e58-9d7f-cd5a25c6a0f1").Unwrap();
}

void WriteFile(const std::filesystem::path& path, const char* text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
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

TEST(EditorProjectIndex, DuplicateProjectIdInPersistedIndexReturnsErr) {
    auto temp = duct::tests::TempDir::Create("editor_project_index_duplicate_id").Unwrap();
    const auto indexPath = temp.Path() / "projects.toml";
    WriteFile(indexPath, R"([project_index]
version = 1

[[project]]
id = "8f657739-57db-4fc8-b0a8-46fd018ae5e8"
display_name = "Sandbox"
project_file_path = "D:/Projects/Sandbox/Sandbox.ductproj"
project_root_path = "D:/Projects/Sandbox"
engine_version = "0.1-test"
last_opened_unix_seconds = 100
last_seen_unix_seconds = 200
favorite = false
state = "valid"
diagnostic = ""

[[project]]
id = "8f657739-57db-4fc8-b0a8-46fd018ae5e8"
display_name = "Sandbox Duplicate"
project_file_path = "D:/Projects/SandboxDuplicate/SandboxDuplicate.ductproj"
project_root_path = "D:/Projects/SandboxDuplicate"
engine_version = "0.1-test"
last_opened_unix_seconds = 300
last_seen_unix_seconds = 400
favorite = true
state = "valid"
diagnostic = ""
)");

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
