#include "engine/core/config/project_config.h"
#include "engine/core/identity/project_id.h"
#include "engine/tools/editor_project/project_template.h"

#include "tests/shared/temp_dir.h"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>

namespace {

using duct::config::LoadProject;
using duct::config::Project;
using duct::core::ProjectId;
using duct::editor_project::CreateProjectFromTemplate;
using duct::editor_project::CreateProjectTemplateDesc;

} // namespace

TEST(EditorProjectTemplate, CreateGeneratesValidProject) {
    auto temp = duct::tests::TempDir::Create("editor_project_create").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "MyProject",
        .targetParentDir = temp.Path(),
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto& project = result.Unwrap();

    EXPECT_FALSE(project.id.IsNull());
    EXPECT_EQ(project.name, "MyProject");
}

TEST(EditorProjectTemplate, CreateProducesAllExpectedFiles) {
    auto temp = duct::tests::TempDir::Create("editor_project_files").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "FileProject",
        .targetParentDir = temp.Path(),
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto projectDir = temp.Path() / "FileProject";

    std::error_code ec;
    EXPECT_TRUE(std::filesystem::exists(projectDir / "FileProject.ductproj", ec));
    EXPECT_TRUE(std::filesystem::exists(projectDir / "Content" / "Scenes" / "Main.ductscene", ec));
    EXPECT_TRUE(std::filesystem::exists(projectDir / "Config" / "engine.toml", ec));
    EXPECT_FALSE(
        std::filesystem::exists(projectDir / ".duct" / "editor" / "default_layout.ini", ec));
}

TEST(EditorProjectTemplate, CreateRoundTripsThroughLoadProject) {
    auto temp = duct::tests::TempDir::Create("editor_project_roundtrip").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "RoundTrip",
        .targetParentDir = temp.Path(),
    };

    auto createResult = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(createResult.IsOk()) << createResult.GetMessage();
    const auto& created = createResult.Unwrap();

    // Load the created project back.
    auto loaded = LoadProject(created.projectPath.string().c_str());
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetMessage();
    const auto& loaded2 = loaded.Unwrap();

    EXPECT_EQ(duct::core::FormatGuid(loaded2.id), duct::core::FormatGuid(created.id));
    EXPECT_EQ(loaded2.name, "RoundTrip");
    EXPECT_EQ(loaded2.defaultScene.generic_string(), "Scenes/Main.ductscene");
}

TEST(EditorProjectTemplate, EmptyProjectNameReturnsErr) {
    auto temp = duct::tests::TempDir::Create("editor_project_empty_name").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "",
        .targetParentDir = temp.Path(),
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(EditorProjectTemplate, PathUnsafeProjectNameReturnsErr) {
    auto temp = duct::tests::TempDir::Create("editor_project_unsafe_name").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "Bad/Name",
        .targetParentDir = temp.Path(),
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidPath);
}

TEST(EditorProjectTemplate, ReservedProjectNameReturnsErr) {
    auto temp = duct::tests::TempDir::Create("editor_project_reserved_name").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "CON",
        .targetParentDir = temp.Path(),
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidPath);
}

TEST(EditorProjectTemplate, EmptyParentDirReturnsErr) {
    CreateProjectTemplateDesc desc{
        .projectName = "Test",
        .targetParentDir = "",
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidPath);
}

TEST(EditorProjectTemplate, ExistingNonEmptyDirReturnsErr) {
    auto temp = duct::tests::TempDir::Create("editor_project_existing").Unwrap();
    const auto projectDir = temp.Path() / "ExistingProject";
    std::filesystem::create_directories(projectDir);
    // Write a file to make it non-empty.
    std::ofstream f(projectDir / "stale.txt");
    f << "stale";
    f.close();

    CreateProjectTemplateDesc desc{
        .projectName = "ExistingProject",
        .targetParentDir = temp.Path(),
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::AlreadyExists);
}
