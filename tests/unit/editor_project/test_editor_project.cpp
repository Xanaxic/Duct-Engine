#include "engine/core/config/project_config.h"
#include "engine/core/identity/project_id.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/tools/editor_project/project_template.h"

#include "tests/shared/temp_dir.h"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <vector>

namespace {

using duct::config::LoadProject;
using duct::config::Project;
using duct::core::ProjectId;
using duct::editor_project::CreateProjectFromTemplate;
using duct::editor_project::CreateProjectTemplateDesc;

[[nodiscard]] auto ReadBinaryFile(const std::filesystem::path& path) -> std::vector<std::byte> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    EXPECT_TRUE(file.is_open()) << path.string();
    const auto size = file.tellg();
    EXPECT_GE(size, std::streampos{0});
    file.seekg(0, std::ios::beg);

    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    if (!bytes.empty()) {
        file.read(reinterpret_cast<char*>(bytes.data()), size);
        EXPECT_TRUE(file.good()) << path.string();
    }
    return bytes;
}

} // namespace

TEST(EditorProjectTemplate, CreateGeneratesValidProject) {
    auto temp = duct::tests::TempDir::Create("editor_project_create").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "MyProject",
        .targetParentDir = temp.Path(),
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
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
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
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
    ASSERT_TRUE(createResult.IsOk()) << createResult.GetError().Message();
    const auto& created = createResult.Unwrap();

    // Load the created project back.
    auto loaded = LoadProject(created.projectPath.string().c_str());
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    const auto& loaded2 = loaded.Unwrap();

    EXPECT_EQ(duct::core::FormatGuid(loaded2.id), duct::core::FormatGuid(created.id));
    EXPECT_EQ(loaded2.name, "RoundTrip");
    EXPECT_EQ(loaded2.defaultScene.generic_string(), "Scenes/Main.ductscene");
}

TEST(EditorProjectTemplate, DefaultSceneRoundTripsAsZeroEntities) {
    auto temp = duct::tests::TempDir::Create("editor_project_empty_scene").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "EmptyScene",
        .targetParentDir = temp.Path(),
    };

    auto createResult = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(createResult.IsOk()) << createResult.GetError().Message();
    const auto scenePath = createResult.Unwrap().contentRoot / "Scenes" / "Main.ductscene";

    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::SceneSerializer serializer(typeRegistry);
    auto loadResult = serializer.Load(sceneWorld, ReadBinaryFile(scenePath));

    ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetError().Message();
    EXPECT_EQ(world.GetEntityCount(), 0u);
    EXPECT_EQ(sceneWorld.GetSceneEntityCount(), 0u);
}

TEST(EditorProjectTemplate, EmptyProjectNameReturnsErr) {
    auto temp = duct::tests::TempDir::Create("editor_project_empty_name").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "",
        .targetParentDir = temp.Path(),
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorProjectTemplate, PathUnsafeProjectNameReturnsErr) {
    auto temp = duct::tests::TempDir::Create("editor_project_unsafe_name").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "Bad/Name",
        .targetParentDir = temp.Path(),
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorProjectTemplate, ReservedProjectNameReturnsErr) {
    auto temp = duct::tests::TempDir::Create("editor_project_reserved_name").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "CON",
        .targetParentDir = temp.Path(),
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorProjectTemplate, EmptyParentDirReturnsErr) {
    CreateProjectTemplateDesc desc{
        .projectName = "Test",
        .targetParentDir = "",
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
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
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::AlreadyExists);
}
