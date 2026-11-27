#include "editor-app/app/bootstrap/editor_project_paths.h"

#include "engine/application/engine_context.h"
#include "engine/core/config/project_config.h"
#include "engine/core/io/vfs.h"
#include "tests/shared/temp_dir.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <optional>
#include <string>

namespace {

void WriteText(const std::filesystem::path& path, const char* content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::out | std::ios::trunc);
    stream << content;
}

auto MakeProject(duct::tests::TempDir& temp) -> duct::config::Project {
    std::filesystem::create_directories(temp.Subpath("content/scenes"));
    WriteText(temp.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto projectPath = temp.Subpath("sample.ductproj");
    WriteText(projectPath, "[project]\n"
                           "version = 1\n"
                           "id = \"8f657739-57db-4fc8-b0a8-46fd018ae5e8\"\n"
                           "name = \"Sample\"\n"
                           "content_root = \"content\"\n"
                           "default_scene = \"scenes/editor_default.scene\"\n");
    return duct::config::LoadProject(projectPath).Unwrap();
}

} // namespace

TEST(EditorProjectPaths, ResolvesDefaultSceneThroughProjectAndVfsMount) {
    auto temp = duct::tests::TempDir::Create("editor_project_paths_ok").Unwrap();
    auto project = MakeProject(temp);

    duct::io::VFS vfs;
    duct::io::MountDesc mount;
    mount.virtualRoot = "/project";
    mount.physicalRoot = project.contentRoot;
    ASSERT_TRUE(vfs.Mount(mount).IsOk());

    duct::app::EngineContext engine;
    engine.project = &project;
    engine.vfs = &vfs;

    auto result = duct::editor::ResolveDefaultSceneSavePath(engine);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap(), (std::filesystem::weakly_canonical(temp.Subpath("content")) /
                                "scenes/editor_default.scene")
                                   .lexically_normal());
}

TEST(EditorProjectPaths, ResolvesExistingDefaultSceneForLoad) {
    auto temp = duct::tests::TempDir::Create("editor_project_paths_load_exists").Unwrap();
    auto project = MakeProject(temp);
    WriteText(temp.Subpath("content/scenes/editor_default.scene"), "scene bytes");

    duct::io::VFS vfs;
    duct::io::MountDesc mount;
    mount.virtualRoot = "/project";
    mount.physicalRoot = project.contentRoot;
    ASSERT_TRUE(vfs.Mount(mount).IsOk());

    duct::app::EngineContext engine;
    engine.project = &project;
    engine.vfs = &vfs;

    auto result = duct::editor::ResolveDefaultSceneLoadPath(engine);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(result.Unwrap().exists);
    const auto expectedPath =
        (std::filesystem::weakly_canonical(temp.Subpath("content")) / "scenes/editor_default.scene")
            .lexically_normal();
    EXPECT_EQ(result.Unwrap().path, expectedPath);
}

TEST(EditorProjectPaths, ResolvesMissingDefaultSceneForInitialSave) {
    auto temp = duct::tests::TempDir::Create("editor_project_paths_load_missing").Unwrap();
    auto project = MakeProject(temp);

    duct::io::VFS vfs;
    duct::io::MountDesc mount;
    mount.virtualRoot = "/project";
    mount.physicalRoot = project.contentRoot;
    ASSERT_TRUE(vfs.Mount(mount).IsOk());

    duct::app::EngineContext engine;
    engine.project = &project;
    engine.vfs = &vfs;

    auto result = duct::editor::ResolveDefaultSceneLoadPath(engine);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().exists);
    const auto expectedPath =
        (std::filesystem::weakly_canonical(temp.Subpath("content")) / "scenes/editor_default.scene")
            .lexically_normal();
    EXPECT_EQ(result.Unwrap().path, expectedPath);
}

TEST(EditorProjectPaths, MissingProjectReturnsExplicitError) {
    duct::io::VFS vfs;
    duct::app::EngineContext engine;
    engine.vfs = &vfs;

    auto result = duct::editor::ResolveDefaultSceneSavePath(engine);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorProjectPaths, MissingProjectReturnsExplicitLoadError) {
    duct::io::VFS vfs;
    duct::app::EngineContext engine;
    engine.vfs = &vfs;

    auto result = duct::editor::ResolveDefaultSceneLoadPath(engine);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorProjectPaths, ResolvesEditorSettingsUnderUserConfigDuctEditor) {
    // Spec §2.4: <UserConfig>/Duct/Editor/editor_settings.toml. We only assert the
    // trailing components (the <UserConfig> base is environment-dependent); when no
    // base is resolvable (no env), the resolver returns Err, which is also valid.
    auto result = duct::editor::ResolveSettingsPath();
    if (result.IsErr()) {
        SUCCEED() << "No user-config base in this environment: " << result.GetError().Message();
        return;
    }
    const auto path = result.Unwrap();
    EXPECT_EQ(path.filename(), std::filesystem::path("editor_settings.toml"));
    EXPECT_EQ(path.parent_path().filename(), std::filesystem::path("Editor"));
    EXPECT_EQ(path.parent_path().parent_path().filename(), std::filesystem::path("Duct"));
}

TEST(EditorProjectPaths, ResolvesGlobalWorkspaceStateUnderUserConfigDuctEditor) {
    auto result = duct::editor::ResolveGlobalWorkspacePath();
    if (result.IsErr()) {
        SUCCEED() << "No user-config base in this environment: " << result.GetError().Message();
        return;
    }
    const auto path = result.Unwrap();
    EXPECT_EQ(path.filename(), std::filesystem::path("editor_workspace.json"));
    EXPECT_EQ(path.parent_path().filename(), std::filesystem::path("Editor"));
    EXPECT_EQ(path.parent_path().parent_path().filename(), std::filesystem::path("Duct"));
}

TEST(EditorProjectPaths, ResolvesUserProjectWorkspaceStateUnderProjectId) {
    auto projectId = duct::core::ParseProjectId("8f657739-57db-4fc8-b0a8-46fd018ae5e8");
    ASSERT_TRUE(projectId.IsOk()) << projectId.GetError().Message();

    auto result = duct::editor::ResolveUserProjectWorkspacePath(projectId.Unwrap());
    if (result.IsErr()) {
        SUCCEED() << "No user-config base in this environment: " << result.GetError().Message();
        return;
    }

    const auto path = result.Unwrap();
    EXPECT_EQ(path.filename(), std::filesystem::path("editor_workspace.json"));
    EXPECT_EQ(path.parent_path().filename(),
              std::filesystem::path("8f657739-57db-4fc8-b0a8-46fd018ae5e8"));
    EXPECT_EQ(path.parent_path().parent_path().filename(), std::filesystem::path("projects"));
}

TEST(EditorProjectPaths, MissingProjectMountReturnsError) {
    auto temp = duct::tests::TempDir::Create("editor_project_paths_no_mount").Unwrap();
    auto project = MakeProject(temp);

    duct::io::VFS vfs;
    duct::app::EngineContext engine;
    engine.project = &project;
    engine.vfs = &vfs;

    auto result = duct::editor::ResolveDefaultSceneSavePath(engine);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::FileNotFound);
}

#if defined(_WIN32)
TEST(EditorProjectPaths, ResolvesUnicodeUserConfigBaseFromEnvironment) {
    auto temp = duct::tests::TempDir::Create("editor_project_paths_unicode_env").Unwrap();
    const auto base = temp.Path() / std::filesystem::path{L"用户🚀"};
    ASSERT_TRUE(std::filesystem::create_directory(base));

    wchar_t* previous = nullptr;
    std::size_t previousSize = 0;
    const bool hadPrevious =
        _wdupenv_s(&previous, &previousSize, L"APPDATA") == 0 && previous != nullptr;
    const std::wstring previousValue = hadPrevious ? std::wstring{previous} : std::wstring{};
    std::free(previous);

    ASSERT_EQ(_wputenv_s(L"APPDATA", base.c_str()), 0);
    auto result = duct::editor::ResolveSettingsPath();
    ASSERT_EQ(_wputenv_s(L"APPDATA", previousValue.c_str()), 0);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().lexically_relative(base),
              std::filesystem::path("Duct/Editor/editor_settings.toml"));
}
#else
TEST(EditorProjectPaths, ResolvesUnicodeUserConfigBaseFromEnvironment) {
    auto temp = duct::tests::TempDir::Create("editor_project_paths_unicode_env").Unwrap();
    const auto base = temp.Path() / std::filesystem::path{u8"用户🚀"};
    ASSERT_TRUE(std::filesystem::create_directory(base));

    const char* previous = std::getenv("XDG_CONFIG_HOME");
    const std::optional<std::string> previousValue =
        previous == nullptr ? std::nullopt : std::optional<std::string>{previous};

    ASSERT_EQ(setenv("XDG_CONFIG_HOME", base.c_str(), 1), 0);
    auto result = duct::editor::ResolveSettingsPath();
    if (previousValue.has_value()) {
        EXPECT_EQ(setenv("XDG_CONFIG_HOME", previousValue->c_str(), 1), 0);
    } else {
        EXPECT_EQ(unsetenv("XDG_CONFIG_HOME"), 0);
    }

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().lexically_relative(base),
              std::filesystem::path("Duct/Editor/editor_settings.toml"));
}
#endif
