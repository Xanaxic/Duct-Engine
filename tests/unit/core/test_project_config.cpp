#include "engine/core/config/project_config.h"
#include "engine/core/hash/sha256.h"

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

constexpr const char* kProjectId = "8f657739-57db-4fc8-b0a8-46fd018ae5e8";
constexpr std::string_view kHistoricalManifestHash =
    "0fc6b9742e38c41c125a4ee7882780b87d9fc61dd2247a14b839219aa7e7551d";
constexpr std::string_view kUnicodeManifestHash =
    "693ebc3f403bb7dbf4bb6ecbc358a77b73c8e7acba068fc65eedfd8aa5881f45";

[[nodiscard]] auto Utf8(std::u8string_view text) -> std::string {
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

[[nodiscard]] auto NativePath(std::u8string_view text) -> std::filesystem::path {
    return std::filesystem::path{std::u8string{text}};
}

void WriteText(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::out | std::ios::trunc);
    stream << content;
}

void WriteBytes(const std::filesystem::path& path, std::string_view content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::out | std::ios::binary | std::ios::trunc);
    stream.write(content.data(), static_cast<std::streamsize>(content.size()));
}

auto ReadText(const std::filesystem::path& path) -> std::string {
    std::ifstream stream(path, std::ios::in | std::ios::binary);
    std::ostringstream out;
    out << stream.rdbuf();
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

void CopyFixture(std::string_view relativePath, const std::filesystem::path& destination) {
    WriteBytes(destination, ReadText(FixturePath(relativePath)));
}

auto ValidProjectText(std::string extra = {}) -> std::string {
    return "[project]\n"
           "version = 1\n"
           "id = \"" +
           std::string(kProjectId) +
           "\"\n"
           "name = \"Sample\"\n"
           "content_root = \"content\"\n"
           "default_scene = \"scenes/editor_default.scene\"\n" +
           extra;
}

auto WriteValidProject(duct::tests::TempDir& temp, std::string extra = {})
    -> std::filesystem::path {
    std::filesystem::create_directories(temp.Subpath("content/scenes"));
    WriteText(temp.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto projectPath = temp.Subpath("sample.ductproj");
    WriteText(projectPath, ValidProjectText(std::move(extra)));
    return projectPath;
}

} // namespace

TEST(ProjectConfig, HistoricalV1ManifestFixtureLoadsWithoutRewritingBytes) {
    constexpr std::string_view kFixture = "manifest/historical-valid-9df3ccd6.ductproj";
    const std::string sourceBytes = ReadText(FixturePath(kFixture));
    ASSERT_EQ(Sha256Hex(sourceBytes), kHistoricalManifestHash);

    auto temp = duct::tests::TempDir::Create("project_config_historical_v1").Unwrap();
    std::filesystem::create_directories(temp.Subpath("content/scenes"));
    WriteText(temp.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto projectPath = temp.Subpath("sample.ductproj");
    CopyFixture(kFixture, projectPath);

    auto loaded = duct::config::LoadProject(projectPath);

    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_EQ(ReadText(projectPath), sourceBytes);
    const auto& project = loaded.Unwrap();
    EXPECT_EQ(duct::core::FormatGuid(project.id), kProjectId);
    EXPECT_EQ(project.name, "Sample");
    EXPECT_EQ(project.contentRoot, std::filesystem::weakly_canonical(temp.Subpath("content")));
    EXPECT_EQ(project.defaultScene.generic_string(), "scenes/editor_default.scene");
    EXPECT_EQ(project.engineConfigPath,
              std::filesystem::weakly_canonical(temp.Subpath("engine.toml")));
}

TEST(ProjectConfig, CrLfManifestPreservesValuesForFileAndMemory) {
    auto temp = duct::tests::TempDir::Create("project_manifest_crlf").Unwrap();
    const auto path = WriteValidProject(temp);
    std::string text;
    for (const char c : ValidProjectText()) {
        if (c == '\n')
            text += '\r';
        text += c;
    }
    WriteBytes(path, text);

    const auto fromFile = duct::config::LoadProject(path);
    const auto fromMemory =
        duct::config::ParseProjectManifest(std::as_bytes(std::span(text)), path);

    ASSERT_TRUE(fromFile.IsOk()) << fromFile.GetError().Message();
    ASSERT_TRUE(fromMemory.IsOk()) << fromMemory.GetError().Message();
    for (const auto* project : {&fromFile.Unwrap(), &fromMemory.Unwrap()}) {
        EXPECT_EQ(duct::core::FormatGuid(project->id), kProjectId);
        EXPECT_EQ(project->name, "Sample");
        EXPECT_EQ(project->defaultScene.generic_string(), "scenes/editor_default.scene");
        EXPECT_EQ(project->contentRoot, std::filesystem::weakly_canonical(temp.Subpath("content")));
        EXPECT_EQ(project->engineConfigPath,
                  std::filesystem::weakly_canonical(temp.Subpath("engine.toml")));
    }
    EXPECT_EQ(ReadText(path), text);
}

TEST(ProjectConfig, ManifestByteLimitIsInclusiveForFileAndMemory) {
    constexpr std::size_t kOneMiB = 1024U * 1024U;
    auto temp = duct::tests::TempDir::Create("project_manifest_byte_limit").Unwrap();
    const auto path = WriteValidProject(temp);
    auto text = ValidProjectText();
    text.resize(kOneMiB, '\n');
    WriteBytes(path, text);
    auto fromFile = duct::config::LoadProject(path);
    auto fromMemory = duct::config::ParseProjectManifest(std::as_bytes(std::span(text)), path);
    ASSERT_TRUE(fromFile.IsOk()) << fromFile.GetError().Message();
    ASSERT_TRUE(fromMemory.IsOk()) << fromMemory.GetError().Message();
    EXPECT_EQ(fromFile.Unwrap().id, fromMemory.Unwrap().id);

    text.push_back('\n');
    WriteBytes(path, text);
    fromFile = duct::config::LoadProject(path);
    fromMemory = duct::config::ParseProjectManifest(std::as_bytes(std::span(text)), path);
    ASSERT_TRUE(fromFile.IsErr());
    ASSERT_TRUE(fromMemory.IsErr());
    EXPECT_EQ(fromFile.GetError().Code(), duct::ErrorCode::FileCorrupted);
    EXPECT_EQ(fromMemory.GetError().Code(), duct::ErrorCode::FileCorrupted);
    EXPECT_NE(fromFile.GetError().Message().find("limit 1048576, actual at least 1048577"),
              std::string_view::npos);
    EXPECT_NE(fromMemory.GetError().Message().find("limit 1048576, actual 1048577"),
              std::string_view::npos);
}

TEST(ProjectConfig, OversizedSingleLineIsRejectedBeforeParsing) {
    auto temp = duct::tests::TempDir::Create("project_manifest_long_line").Unwrap();
    const auto path = WriteValidProject(temp);
    const std::string text(1024U * 1024U + 1, 'x');
    WriteBytes(path, text);

    const auto fromFile = duct::config::LoadProject(path);
    const auto fromMemory =
        duct::config::ParseProjectManifest(std::as_bytes(std::span(text)), path);

    ASSERT_TRUE(fromFile.IsErr());
    ASSERT_TRUE(fromMemory.IsErr());
    EXPECT_EQ(fromFile.GetError().Code(), duct::ErrorCode::FileCorrupted);
    EXPECT_EQ(fromMemory.GetError().Code(), duct::ErrorCode::FileCorrupted);
    EXPECT_NE(fromFile.GetError().Message().find("exceeds byte limit"), std::string_view::npos);
    EXPECT_NE(fromMemory.GetError().Message().find("exceeds byte limit"), std::string_view::npos);
}

TEST(ProjectConfig, V1ManifestFixtureAcceptsReorderedUnicodeFieldsWithoutRewritingBytes) {
    constexpr std::string_view kFixture = "manifest/contract-unicode-reordered.ductproj";
    const std::string sourceBytes = ReadText(FixturePath(kFixture));
    ASSERT_EQ(Sha256Hex(sourceBytes), kUnicodeManifestHash);

    auto temp = duct::tests::TempDir::Create("project_config_unicode_fixture_v1").Unwrap();
    const auto contentPath = temp.Path() / NativePath(u8"内容🚀");
    const auto engineConfigPath = temp.Path() / NativePath(u8"配置/引擎🛠.toml");
    std::filesystem::create_directories(contentPath / NativePath(u8"场景"));
    WriteText(engineConfigPath, "[rendering]\nmode = \"scene\"\n");
    const auto projectPath = temp.Path() / NativePath(u8"项目🚀.ductproj");
    CopyFixture(kFixture, projectPath);

    auto loaded = duct::config::LoadProject(projectPath);

    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_EQ(ReadText(projectPath), sourceBytes);
    const auto& project = loaded.Unwrap();
    EXPECT_EQ(duct::core::FormatGuid(project.id), "a2c4b2df-6d0b-4e58-9d7f-cd5a25c6a0f1");
    EXPECT_EQ(project.name, Utf8(u8"项目🚀"));
    EXPECT_EQ(project.contentRoot, std::filesystem::weakly_canonical(contentPath));
    EXPECT_EQ(project.defaultScene, NativePath(u8"场景/默认🎮.ductscene"));
    EXPECT_EQ(project.engineConfigPath, std::filesystem::weakly_canonical(engineConfigPath));
}

TEST(ProjectConfig, InvalidV1ManifestFixturesFailClosedWithoutRewritingBytes) {
    struct InvalidFixtureCase {
        std::string_view relativePath;
        std::string_view sha256;
    };
    constexpr std::array cases{
        InvalidFixtureCase{
            .relativePath = "manifest/invalid-unknown-key.ductproj",
            .sha256 = "ecad100e6ce6671b9c4d80f1a3221e05647698d3fdcd19a8b255af266e4965b5",
        },
        InvalidFixtureCase{
            .relativePath = "manifest/invalid-unsupported-version.ductproj",
            .sha256 = "c1f5ece38c8452d03b4bc8eab0910332fb4872618e7269fe8e78889309c730a5",
        },
    };

    auto temp = duct::tests::TempDir::Create("project_config_invalid_fixtures").Unwrap();
    std::filesystem::create_directories(temp.Subpath("content/scenes"));
    WriteText(temp.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    for (std::size_t i = 0; i < cases.size(); ++i) {
        SCOPED_TRACE(cases[i].relativePath);
        const std::string sourceBytes = ReadText(FixturePath(cases[i].relativePath));
        ASSERT_EQ(Sha256Hex(sourceBytes), cases[i].sha256);
        const auto projectPath = temp.Subpath("invalid-" + std::to_string(i) + ".ductproj");
        WriteBytes(projectPath, sourceBytes);

        auto loaded = duct::config::LoadProject(projectPath);

        ASSERT_TRUE(loaded.IsErr());
        EXPECT_EQ(loaded.GetError().Code(), duct::ErrorCode::FileCorrupted);
        EXPECT_EQ(ReadText(projectPath), sourceBytes);
    }
}

TEST(ProjectConfig, LoadProjectParsesV1ManifestAndResolvesPaths) {
    auto temp = duct::tests::TempDir::Create("project_config_ok").Unwrap();
    const auto projectPath = WriteValidProject(temp);

    auto result = duct::config::LoadProject(projectPath);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& project = result.Unwrap();

    EXPECT_EQ(duct::core::FormatGuid(project.id), kProjectId);
    EXPECT_EQ(project.name, "Sample");
    EXPECT_EQ(project.projectPath, std::filesystem::weakly_canonical(projectPath));
    EXPECT_EQ(project.projectRoot, std::filesystem::weakly_canonical(temp.Path()));
    EXPECT_EQ(project.contentRoot, std::filesystem::weakly_canonical(temp.Subpath("content")));
    EXPECT_EQ(project.defaultScene.generic_string(), "scenes/editor_default.scene");
    EXPECT_EQ(project.engineConfigPath,
              std::filesystem::weakly_canonical(temp.Subpath("engine.toml")));

    auto defaultScene = duct::config::ResolveDefaultScenePath(project);
    ASSERT_TRUE(defaultScene.IsOk()) << defaultScene.GetError().Message();
    EXPECT_EQ(defaultScene.Unwrap(), (std::filesystem::weakly_canonical(temp.Subpath("content")) /
                                      "scenes/editor_default.scene")
                                         .lexically_normal());
}

TEST(ProjectConfig, LoadProjectAcceptsNativeFilesystemPath) {
    auto temp = duct::tests::TempDir::Create("project_config_native_path").Unwrap();
    const auto projectPath = WriteValidProject(temp);

    auto result = duct::config::LoadProject(projectPath);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().projectPath, std::filesystem::weakly_canonical(projectPath));
}

TEST(ProjectConfig, EngineConfigMayUseExplicitRelativePath) {
    auto temp = duct::tests::TempDir::Create("project_config_engine_path").Unwrap();
    std::filesystem::create_directories(temp.Subpath("config"));
    WriteText(temp.Subpath("config/project_engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto projectPath =
        WriteValidProject(temp, "engine_config = \"config/project_engine.toml\"\n");

    auto result = duct::config::LoadProject(projectPath);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().engineConfigPath,
              std::filesystem::weakly_canonical(temp.Subpath("config/project_engine.toml")));
}

TEST(ProjectConfig, MissingEngineConfigIsFatalInProjectMode) {
    auto temp = duct::tests::TempDir::Create("project_config_missing_engine").Unwrap();
    std::filesystem::create_directories(temp.Subpath("content"));
    const auto projectPath = temp.Subpath("sample.ductproj");
    WriteText(projectPath, ValidProjectText());

    auto result = duct::config::LoadProject(projectPath);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::FileNotFound);
}

TEST(ProjectConfig, MissingFileReturnsFileNotFound) {
    auto result =
        duct::config::LoadProject(std::filesystem::path{"Z:/definitely/not/here.ductproj"});
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::FileNotFound);
}

TEST(ProjectConfig, MissingRequiredKeyReturnsError) {
    auto temp = duct::tests::TempDir::Create("project_config_missing_key").Unwrap();
    std::filesystem::create_directories(temp.Subpath("content"));
    WriteText(temp.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto projectPath = temp.Subpath("sample.ductproj");
    WriteText(projectPath, "[project]\n"
                           "version = 1\n"
                           "id = \"" +
                               std::string(kProjectId) +
                               "\"\n"
                               "content_root = \"content\"\n"
                               "default_scene = \"scenes/editor_default.scene\"\n");

    auto result = duct::config::LoadProject(projectPath);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::FileCorrupted);
}

TEST(ProjectConfig, BadGuidAndNullGuidAreRejected) {
    auto tempBad = duct::tests::TempDir::Create("project_config_bad_guid").Unwrap();
    std::filesystem::create_directories(tempBad.Subpath("content"));
    WriteText(tempBad.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto badPath = tempBad.Subpath("sample.ductproj");
    WriteText(badPath, "[project]\n"
                       "version = 1\n"
                       "id = \"not-a-guid\"\n"
                       "name = \"Sample\"\n"
                       "content_root = \"content\"\n"
                       "default_scene = \"scenes/editor_default.scene\"\n");
    auto bad = duct::config::LoadProject(badPath);
    ASSERT_TRUE(bad.IsErr());
    EXPECT_EQ(bad.GetError().Code(), duct::ErrorCode::InvalidData);

    auto tempNull = duct::tests::TempDir::Create("project_config_null_guid").Unwrap();
    std::filesystem::create_directories(tempNull.Subpath("content"));
    WriteText(tempNull.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto nullPath = tempNull.Subpath("sample.ductproj");
    WriteText(nullPath, "[project]\n"
                        "version = 1\n"
                        "id = \"00000000-0000-0000-0000-000000000000\"\n"
                        "name = \"Sample\"\n"
                        "content_root = \"content\"\n"
                        "default_scene = \"scenes/editor_default.scene\"\n");
    auto nullId = duct::config::LoadProject(nullPath);
    ASSERT_TRUE(nullId.IsErr());
    EXPECT_EQ(nullId.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectConfig, ContentRootMustExistAndStayUnderProjectRoot) {
    auto tempMissing = duct::tests::TempDir::Create("project_config_missing_content").Unwrap();
    WriteText(tempMissing.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto missingPath = tempMissing.Subpath("sample.ductproj");
    WriteText(missingPath, ValidProjectText());
    auto missing = duct::config::LoadProject(missingPath);
    ASSERT_TRUE(missing.IsErr());
    EXPECT_EQ(missing.GetError().Code(), duct::ErrorCode::InvalidPath);

    auto tempTraversal = duct::tests::TempDir::Create("project_config_traversal_content").Unwrap();
    std::filesystem::create_directories(tempTraversal.Subpath("content"));
    WriteText(tempTraversal.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto traversalPath = tempTraversal.Subpath("sample.ductproj");
    WriteText(traversalPath, "[project]\n"
                             "version = 1\n"
                             "id = \"" +
                                 std::string(kProjectId) +
                                 "\"\n"
                                 "name = \"Sample\"\n"
                                 "content_root = \"../outside\"\n"
                                 "default_scene = \"scenes/editor_default.scene\"\n");
    auto traversal = duct::config::LoadProject(traversalPath);
    ASSERT_TRUE(traversal.IsErr());
    EXPECT_EQ(traversal.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(ProjectConfig, DefaultSceneMustBeRelativeAndStayUnderContentRoot) {
    auto temp = duct::tests::TempDir::Create("project_config_default_scene").Unwrap();
    std::filesystem::create_directories(temp.Subpath("content"));
    WriteText(temp.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto projectPath = temp.Subpath("sample.ductproj");
    WriteText(projectPath, "[project]\n"
                           "version = 1\n"
                           "id = \"" +
                               std::string(kProjectId) +
                               "\"\n"
                               "name = \"Sample\"\n"
                               "content_root = \"content\"\n"
                               "default_scene = \"../escape.scene\"\n");
    auto result = duct::config::LoadProject(projectPath);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(ProjectConfig, ResolveProjectContentPathRejectsTraversal) {
    auto temp = duct::tests::TempDir::Create("project_config_resolve").Unwrap();
    const auto projectPath = WriteValidProject(temp);
    auto project = duct::config::LoadProject(projectPath).Unwrap();

    auto ok = duct::config::ResolveContentPath(project, "scenes/new.scene");
    ASSERT_TRUE(ok.IsOk()) << ok.GetError().Message();
    EXPECT_EQ(ok.Unwrap(),
              (std::filesystem::weakly_canonical(temp.Subpath("content")) / "scenes/new.scene")
                  .lexically_normal());

    auto bad = duct::config::ResolveContentPath(project, "../outside.scene");
    ASSERT_TRUE(bad.IsErr());
    EXPECT_EQ(bad.GetError().Code(), duct::ErrorCode::InvalidPath);
}

// ============ WriteProjectManifestAtomic ============

TEST(ProjectConfig, SaveRoundTripsThroughLoad) {
    auto temp = duct::tests::TempDir::Create("project_config_save_roundtrip").Unwrap();
    const auto projectPath = WriteValidProject(temp);

    // Load a valid project first.
    auto loaded = duct::config::LoadProject(projectPath);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    const auto original = loaded.Unwrap();

    // Save it to a new path.
    const auto savedPath = temp.Subpath("saved.ductproj");
    auto saved = duct::config::WriteProjectManifestAtomic(original, savedPath);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();

    // Load the saved manifest and verify round-trip.
    auto reloaded = duct::config::LoadProject(savedPath);
    ASSERT_TRUE(reloaded.IsOk()) << reloaded.GetError().Message();
    const auto& project = reloaded.Unwrap();
    EXPECT_EQ(duct::core::FormatGuid(project.id), kProjectId);
    EXPECT_EQ(project.name, "Sample");
    EXPECT_EQ(project.defaultScene.generic_string(), "scenes/editor_default.scene");
}

TEST(ProjectConfig, SaveEscapedStringsRoundTripThroughLoad) {
    auto temp = duct::tests::TempDir::Create("project_config_save_escaped").Unwrap();
    const auto projectPath = WriteValidProject(temp);
    auto loaded = duct::config::LoadProject(projectPath);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();

    auto project = loaded.Unwrap();
    project.name = "Sample \"Quoted\" # Name \\\\ Slash";

    const auto savedPath = temp.Subpath("escaped.ductproj");
    auto saved = duct::config::WriteProjectManifestAtomic(project, savedPath);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();

    const std::string savedText = ReadText(savedPath);
    EXPECT_NE(savedText.find("name = \"Sample \\\"Quoted\\\" # Name \\\\\\\\ Slash\""),
              std::string::npos)
        << savedText;

    auto reloaded = duct::config::LoadProject(savedPath);
    ASSERT_TRUE(reloaded.IsOk()) << reloaded.GetError().Message();
    EXPECT_EQ(reloaded.Unwrap().name, project.name);
}

TEST(ProjectConfig, SaveNullIdReturnsErr) {
    duct::config::Project project{};
    // id is Null by default.
    project.name = "Test";
    project.contentRoot = "content";
    project.defaultScene = "scenes/default.scene";
    project.engineConfigPath = "engine.toml";

    auto temp = duct::tests::TempDir::Create("project_config_save_null_id").Unwrap();
    const auto path = temp.Subpath("null.ductproj");
    auto result = duct::config::WriteProjectManifestAtomic(project, path);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);

    // No file should have been produced.
    std::error_code ec;
    EXPECT_FALSE(std::filesystem::exists(path, ec));
}

TEST(ProjectConfig, SaveEmptyNameReturnsErr) {
    auto temp = duct::tests::TempDir::Create("project_config_save_empty_name").Unwrap();
    const auto projectPath = WriteValidProject(temp);
    auto loaded = duct::config::LoadProject(projectPath);
    ASSERT_TRUE(loaded.IsOk());
    auto project = loaded.Unwrap();
    project.name.clear();

    const auto savePath = temp.Subpath("bad.ductproj");
    auto result = duct::config::WriteProjectManifestAtomic(project, savePath);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectConfig, SaveEmptyPathReturnsErr) {
    auto temp = duct::tests::TempDir::Create("project_config_save_empty_path").Unwrap();
    const auto projectPath = WriteValidProject(temp);
    auto loaded = duct::config::LoadProject(projectPath);
    ASSERT_TRUE(loaded.IsOk());

    auto result = duct::config::WriteProjectManifestAtomic(loaded.Unwrap(), "");
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(ProjectConfig, WriteAtomicCreatesValidFile) {
    auto temp = duct::tests::TempDir::Create("project_config_atomic").Unwrap();
    const auto projectPath = WriteValidProject(temp);
    auto loaded = duct::config::LoadProject(projectPath);
    ASSERT_TRUE(loaded.IsOk());

    const auto atomicPath = temp.Subpath("atomic.ductproj");
    auto result = duct::config::WriteProjectManifestAtomic(loaded.Unwrap(), atomicPath);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();

    std::error_code ec;
    ASSERT_TRUE(std::filesystem::exists(atomicPath, ec));
    EXPECT_GT(std::filesystem::file_size(atomicPath, ec), 0u);

    // Load the atomically-written file.
    auto reloaded = duct::config::LoadProject(atomicPath);
    ASSERT_TRUE(reloaded.IsOk()) << reloaded.GetError().Message();
    EXPECT_EQ(reloaded.Unwrap().name, "Sample");
}

TEST(ProjectConfig, WriteAtomicOverwritesExistingFile) {
    auto temp = duct::tests::TempDir::Create("project_config_atomic_overwrite").Unwrap();
    const auto projectPath = WriteValidProject(temp);
    auto loaded = duct::config::LoadProject(projectPath);
    ASSERT_TRUE(loaded.IsOk());

    const auto targetPath = temp.Subpath("overwrite.ductproj");
    // Write stale content first.
    WriteText(targetPath, "STALE CONTENT\n");

    auto result = duct::config::WriteProjectManifestAtomic(loaded.Unwrap(), targetPath);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();

    // Verify it was fully replaced (loadable, not stale).
    auto reloaded = duct::config::LoadProject(targetPath);
    ASSERT_TRUE(reloaded.IsOk()) << reloaded.GetError().Message();
    EXPECT_EQ(reloaded.Unwrap().name, "Sample");
}

TEST(ProjectConfig, WriteAtomicNullIdReturnsErr) {
    duct::config::Project project{};
    auto temp = duct::tests::TempDir::Create("project_config_atomic_null_id").Unwrap();
    const auto path = temp.Subpath("null.ductproj");
    auto result = duct::config::WriteProjectManifestAtomic(project, path);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    std::error_code ec;
    EXPECT_FALSE(std::filesystem::exists(path, ec));
}

TEST(ProjectConfig, UnicodeManifestPathsRoundTripAsUtf8) {
    auto temp = duct::tests::TempDir::Create("project_config_unicode_paths").Unwrap();
    const auto contentRelative = NativePath(u8"内容🚀");
    const auto sceneRelative = NativePath(u8"场景/默认🎮.ductscene");
    const auto engineConfigRelative = NativePath(u8"配置/引擎🛠.toml");
    std::filesystem::create_directories(temp.Path() / contentRelative /
                                        sceneRelative.parent_path());
    WriteText(temp.Path() / engineConfigRelative, "[rendering]\nmode = \"scene\"\n");

    const auto projectPath = temp.Path() / NativePath(u8"项目🚀.ductproj");
    WriteText(projectPath, "[project]\n"
                           "version = 1\n"
                           "id = \"" +
                               std::string(kProjectId) +
                               "\"\n"
                               "name = \"Unicode Paths\"\n"
                               "content_root = \"" +
                               Utf8(u8"内容🚀") +
                               "\"\n"
                               "default_scene = \"" +
                               Utf8(u8"场景/默认🎮.ductscene") +
                               "\"\n"
                               "engine_config = \"" +
                               Utf8(u8"配置/引擎🛠.toml") + "\"\n");

    auto loaded = duct::config::LoadProject(projectPath);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_EQ(loaded.Unwrap().contentRoot,
              std::filesystem::weakly_canonical(temp.Path() / contentRelative));
    EXPECT_EQ(loaded.Unwrap().defaultScene, sceneRelative);
    EXPECT_EQ(loaded.Unwrap().engineConfigPath,
              std::filesystem::weakly_canonical(temp.Path() / engineConfigRelative));

    const auto savedPath = temp.Path() / NativePath(u8"保存💾.ductproj");
    auto saved = duct::config::WriteProjectManifestAtomic(loaded.Unwrap(), savedPath);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    const auto savedText = ReadText(savedPath);
    EXPECT_NE(savedText.find(Utf8(u8"content_root = \"内容🚀\"")), std::string::npos);
    EXPECT_NE(savedText.find(Utf8(u8"default_scene = \"场景/默认🎮.ductscene\"")),
              std::string::npos);
    EXPECT_NE(savedText.find(Utf8(u8"engine_config = \"配置/引擎🛠.toml\"")), std::string::npos);

    auto reloaded = duct::config::LoadProject(savedPath);
    ASSERT_TRUE(reloaded.IsOk()) << reloaded.GetError().Message();
    EXPECT_EQ(reloaded.Unwrap().id, loaded.Unwrap().id);
    EXPECT_EQ(reloaded.Unwrap().defaultScene, sceneRelative);
}
