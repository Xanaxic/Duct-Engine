#include "editor-app/app/editor_bootstrap.h"
#include "editor-app/app/project_launcher_app.h"

#include "engine/core/config/engine_config.h"
#include "engine/tools/editor_project/project_template.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <string_view>

namespace {

auto CreateValidProject(duct::tests::TempDir& temp) -> std::filesystem::path {
    duct::editor_project::CreateProjectTemplateDesc desc{
        .projectName = "BootstrapProject",
        .targetParentDir = temp.Path(),
    };
    auto result = duct::editor_project::CreateProjectFromTemplate(desc);
    EXPECT_TRUE(result.IsOk()) << result.GetMessage();
    return result.Unwrap().projectPath;
}

} // namespace

TEST(EditorBootstrap, NoProjectLaunchesProjectLauncher) {
    const duct::editor::EditorBootstrapDesc desc{};

    auto result = duct::editor::ResolveEditorBootstrap(desc);

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto& plan = result.Unwrap();
    EXPECT_EQ(plan.mode, duct::editor::EditorBootstrapMode::ProjectLauncher);
    EXPECT_FALSE(plan.project.has_value());
    EXPECT_FALSE(plan.launcherError.has_value());
}

TEST(EditorBootstrap, DevEmptyWorkspaceIsExplicit) {
    duct::editor::EditorBootstrapDesc desc;
    desc.devEmptyWorkspace = true;

    auto result = duct::editor::ResolveEditorBootstrap(desc);

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto& plan = result.Unwrap();
    EXPECT_EQ(plan.mode, duct::editor::EditorBootstrapMode::DevEmptyWorkspace);
    EXPECT_FALSE(plan.project.has_value());
}

TEST(EditorBootstrap, ValidProjectLaunchesWorkspace) {
    auto temp = duct::tests::TempDir::Create("editor_bootstrap_valid_project").Unwrap();
    const auto projectPath = CreateValidProject(temp);

    duct::editor::EditorBootstrapDesc desc;
    const auto projectPathText = projectPath.string();
    desc.projectPath = projectPathText.c_str();

    auto result = duct::editor::ResolveEditorBootstrap(desc);

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto& plan = result.Unwrap();
    EXPECT_EQ(plan.mode, duct::editor::EditorBootstrapMode::Workspace);
    ASSERT_TRUE(plan.project.has_value());
    EXPECT_EQ(plan.project->projectPath, std::filesystem::weakly_canonical(projectPath));
}

TEST(EditorBootstrap, InvalidProjectReturnsLauncherWithError) {
    auto temp = duct::tests::TempDir::Create("editor_bootstrap_invalid_project").Unwrap();
    const auto missingPath = temp.Subpath("missing.ductproj");

    duct::editor::EditorBootstrapDesc desc;
    const auto missingPathText = missingPath.string();
    desc.projectPath = missingPathText.c_str();

    auto result = duct::editor::ResolveEditorBootstrap(desc);

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto& plan = result.Unwrap();
    EXPECT_EQ(plan.mode, duct::editor::EditorBootstrapMode::ProjectLauncher);
    EXPECT_FALSE(plan.project.has_value());
    ASSERT_TRUE(plan.launcherError.has_value());
    EXPECT_NE(plan.launcherError->find("Project"), std::string::npos);
}

TEST(EditorBootstrap, ProjectAndDevEmptyWorkspaceAreMutuallyExclusive) {
    duct::editor::EditorBootstrapDesc desc;
    desc.projectPath = "any.ductproj";
    desc.devEmptyWorkspace = true;

    auto result = duct::editor::ResolveEditorBootstrap(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(EditorBootstrap, ProjectLauncherConfigKeepsWorkspaceDefaultsSeparate) {
    auto configPathResult = duct::editor::ResolveProjectLauncherConfigPath({});

    ASSERT_TRUE(configPathResult.IsOk()) << configPathResult.GetMessage();
    const auto configPath = std::move(configPathResult).Unwrap();

    auto result = duct::config::LoadEngineConfig(configPath.c_str());

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto& config = result.Unwrap();
    EXPECT_EQ(config.window.width, 1000);
    EXPECT_EQ(config.window.height, 640);
    EXPECT_TRUE(config.window.resizable);
}

TEST(EditorBootstrap, MissingProjectLauncherConfigReturnsVisibleError) {
    auto temp = duct::tests::TempDir::Create("editor_bootstrap_missing_launcher_config").Unwrap();
    const auto missingPath = temp.Subpath("missing_launcher_config.toml");
    const auto missingPathText = missingPath.string();

    auto result = duct::editor::ResolveProjectLauncherConfigPath(
        duct::editor::ProjectLauncherLaunchDesc{.launcherConfigPath = missingPathText.c_str()});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidPath);
    EXPECT_NE(result.GetMessage().find("Project Launcher config"), std::string_view::npos);
}
