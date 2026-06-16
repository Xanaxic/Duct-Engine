#include "engine/core/config/project_config.h"

#include "tests/shared/temp_dir.h"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>

namespace {

constexpr const char* kProjectId = "8f657739-57db-4fc8-b0a8-46fd018ae5e8";

void WriteText(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::out | std::ios::trunc);
    stream << content;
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

TEST(ProjectConfig, LoadProjectParsesV1ManifestAndResolvesPaths) {
    auto temp = duct::tests::TempDir::Create("project_config_ok").Unwrap();
    const auto projectPath = WriteValidProject(temp);

    auto result = duct::config::LoadProject(projectPath.string().c_str());
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto& project = result.Unwrap();

    EXPECT_EQ(duct::core::FormatGuid(project.id), kProjectId);
    EXPECT_EQ(project.name, "Sample");
    EXPECT_EQ(project.projectPath, std::filesystem::weakly_canonical(projectPath));
    EXPECT_EQ(project.projectRoot, std::filesystem::weakly_canonical(temp.Path()));
    EXPECT_EQ(project.contentRoot, std::filesystem::weakly_canonical(temp.Subpath("content")));
    EXPECT_EQ(project.defaultScene.generic_string(), "scenes/editor_default.scene");
    EXPECT_EQ(project.engineConfigPath, std::filesystem::weakly_canonical(temp.Subpath("engine.toml")));

    auto defaultScene = duct::config::ResolveProjectDefaultScenePath(project);
    ASSERT_TRUE(defaultScene.IsOk()) << defaultScene.GetMessage();
    EXPECT_EQ(defaultScene.Unwrap(),
              (std::filesystem::weakly_canonical(temp.Subpath("content")) /
               "scenes/editor_default.scene")
                  .lexically_normal());
}

TEST(ProjectConfig, EngineConfigMayUseExplicitRelativePath) {
    auto temp = duct::tests::TempDir::Create("project_config_engine_path").Unwrap();
    std::filesystem::create_directories(temp.Subpath("config"));
    WriteText(temp.Subpath("config/project_engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto projectPath = WriteValidProject(temp,
                                               "engine_config = \"config/project_engine.toml\"\n");

    auto result = duct::config::LoadProject(projectPath.string().c_str());
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap().engineConfigPath,
              std::filesystem::weakly_canonical(temp.Subpath("config/project_engine.toml")));
}

TEST(ProjectConfig, MissingEngineConfigIsFatalInProjectMode) {
    auto temp = duct::tests::TempDir::Create("project_config_missing_engine").Unwrap();
    std::filesystem::create_directories(temp.Subpath("content"));
    const auto projectPath = temp.Subpath("sample.ductproj");
    WriteText(projectPath, ValidProjectText());

    auto result = duct::config::LoadProject(projectPath.string().c_str());
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::FileNotFound);
}

TEST(ProjectConfig, MissingFileReturnsFileNotFound) {
    auto result = duct::config::LoadProject("Z:/definitely/not/here.ductproj");
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::FileNotFound);
}

TEST(ProjectConfig, MissingRequiredKeyReturnsError) {
    auto temp = duct::tests::TempDir::Create("project_config_missing_key").Unwrap();
    std::filesystem::create_directories(temp.Subpath("content"));
    WriteText(temp.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto projectPath = temp.Subpath("sample.ductproj");
    WriteText(projectPath,
              "[project]\n"
              "version = 1\n"
              "id = \"" +
                  std::string(kProjectId) +
                  "\"\n"
                  "content_root = \"content\"\n"
                  "default_scene = \"scenes/editor_default.scene\"\n");

    auto result = duct::config::LoadProject(projectPath.string().c_str());
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::FileCorrupted);
}

TEST(ProjectConfig, UnknownKeyAndVersionAreRejected) {
    auto temp = duct::tests::TempDir::Create("project_config_unknown").Unwrap();
    const auto unknownPath = WriteValidProject(temp, "unexpected = \"x\"\n");
    auto unknown = duct::config::LoadProject(unknownPath.string().c_str());
    ASSERT_TRUE(unknown.IsErr());
    EXPECT_EQ(unknown.GetError(), duct::ErrorCode::FileCorrupted);

    auto tempVersion = duct::tests::TempDir::Create("project_config_version").Unwrap();
    std::filesystem::create_directories(tempVersion.Subpath("content"));
    WriteText(tempVersion.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto versionPath = tempVersion.Subpath("sample.ductproj");
    WriteText(versionPath,
              "[project]\n"
              "version = 2\n"
              "id = \"" +
                  std::string(kProjectId) +
                  "\"\n"
                  "name = \"Sample\"\n"
                  "content_root = \"content\"\n"
                  "default_scene = \"scenes/editor_default.scene\"\n");
    auto version = duct::config::LoadProject(versionPath.string().c_str());
    ASSERT_TRUE(version.IsErr());
    EXPECT_EQ(version.GetError(), duct::ErrorCode::FileCorrupted);
}

TEST(ProjectConfig, BadGuidAndNullGuidAreRejected) {
    auto tempBad = duct::tests::TempDir::Create("project_config_bad_guid").Unwrap();
    std::filesystem::create_directories(tempBad.Subpath("content"));
    WriteText(tempBad.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto badPath = tempBad.Subpath("sample.ductproj");
    WriteText(badPath,
              "[project]\n"
              "version = 1\n"
              "id = \"not-a-guid\"\n"
              "name = \"Sample\"\n"
              "content_root = \"content\"\n"
              "default_scene = \"scenes/editor_default.scene\"\n");
    auto bad = duct::config::LoadProject(badPath.string().c_str());
    ASSERT_TRUE(bad.IsErr());
    EXPECT_EQ(bad.GetError(), duct::ErrorCode::InvalidData);

    auto tempNull = duct::tests::TempDir::Create("project_config_null_guid").Unwrap();
    std::filesystem::create_directories(tempNull.Subpath("content"));
    WriteText(tempNull.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto nullPath = tempNull.Subpath("sample.ductproj");
    WriteText(nullPath,
              "[project]\n"
              "version = 1\n"
              "id = \"00000000-0000-0000-0000-000000000000\"\n"
              "name = \"Sample\"\n"
              "content_root = \"content\"\n"
              "default_scene = \"scenes/editor_default.scene\"\n");
    auto nullId = duct::config::LoadProject(nullPath.string().c_str());
    ASSERT_TRUE(nullId.IsErr());
    EXPECT_EQ(nullId.GetError(), duct::ErrorCode::InvalidData);
}

TEST(ProjectConfig, ContentRootMustExistAndStayUnderProjectRoot) {
    auto tempMissing = duct::tests::TempDir::Create("project_config_missing_content").Unwrap();
    WriteText(tempMissing.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto missingPath = tempMissing.Subpath("sample.ductproj");
    WriteText(missingPath, ValidProjectText());
    auto missing = duct::config::LoadProject(missingPath.string().c_str());
    ASSERT_TRUE(missing.IsErr());
    EXPECT_EQ(missing.GetError(), duct::ErrorCode::InvalidPath);

    auto tempTraversal = duct::tests::TempDir::Create("project_config_traversal_content").Unwrap();
    std::filesystem::create_directories(tempTraversal.Subpath("content"));
    WriteText(tempTraversal.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto traversalPath = tempTraversal.Subpath("sample.ductproj");
    WriteText(traversalPath,
              "[project]\n"
              "version = 1\n"
              "id = \"" +
                  std::string(kProjectId) +
                  "\"\n"
                  "name = \"Sample\"\n"
                  "content_root = \"../outside\"\n"
                  "default_scene = \"scenes/editor_default.scene\"\n");
    auto traversal = duct::config::LoadProject(traversalPath.string().c_str());
    ASSERT_TRUE(traversal.IsErr());
    EXPECT_EQ(traversal.GetError(), duct::ErrorCode::InvalidPath);
}

TEST(ProjectConfig, DefaultSceneMustBeRelativeAndStayUnderContentRoot) {
    auto temp = duct::tests::TempDir::Create("project_config_default_scene").Unwrap();
    std::filesystem::create_directories(temp.Subpath("content"));
    WriteText(temp.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto projectPath = temp.Subpath("sample.ductproj");
    WriteText(projectPath,
              "[project]\n"
              "version = 1\n"
              "id = \"" +
                  std::string(kProjectId) +
                  "\"\n"
                  "name = \"Sample\"\n"
                  "content_root = \"content\"\n"
                  "default_scene = \"../escape.scene\"\n");
    auto result = duct::config::LoadProject(projectPath.string().c_str());
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidPath);
}

TEST(ProjectConfig, ResolveProjectContentPathRejectsTraversal) {
    auto temp = duct::tests::TempDir::Create("project_config_resolve").Unwrap();
    const auto projectPath = WriteValidProject(temp);
    auto project = duct::config::LoadProject(projectPath.string().c_str()).Unwrap();

    auto ok = duct::config::ResolveProjectContentPath(project, "scenes/new.scene");
    ASSERT_TRUE(ok.IsOk()) << ok.GetMessage();
    EXPECT_EQ(ok.Unwrap(),
              (std::filesystem::weakly_canonical(temp.Subpath("content")) / "scenes/new.scene")
                  .lexically_normal());

    auto bad = duct::config::ResolveProjectContentPath(project, "../outside.scene");
    ASSERT_TRUE(bad.IsErr());
    EXPECT_EQ(bad.GetError(), duct::ErrorCode::InvalidPath);
}
