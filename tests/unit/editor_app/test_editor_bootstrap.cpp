#include "editor-app/app/bootstrap/editor_bootstrap.h"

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

TEST(EditorBootstrap, NoProjectOpensProjectLauncher) {
    const duct::editor::EditorBootstrapDesc desc{};

    auto result = duct::editor::ResolveEditorBootstrap(desc);

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto& plan = result.Unwrap();
    EXPECT_EQ(plan.mode, duct::editor::EditorBootstrapMode::ProjectLauncher);
    EXPECT_FALSE(plan.project.has_value());
    EXPECT_TRUE(plan.launcherInitialError.empty());
}

TEST(EditorBootstrap, DevEmptyWorkspaceIsExplicit) {
    duct::editor::EditorBootstrapDesc desc;
    desc.devEmptyWorkspace = true;
    desc.buildKind = duct::editor::EditorBuildKind::Debug;

    auto result = duct::editor::ResolveEditorBootstrap(desc);

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto& plan = result.Unwrap();
    EXPECT_EQ(plan.mode, duct::editor::EditorBootstrapMode::DevEmptyWorkspace);
    EXPECT_FALSE(plan.project.has_value());
}

TEST(EditorBootstrap, DevEmptyWorkspaceIsRejectedInReleaseBuilds) {
    duct::editor::EditorBootstrapDesc desc;
    desc.devEmptyWorkspace = true;
    desc.buildKind = duct::editor::EditorBuildKind::Release;

    auto result = duct::editor::ResolveEditorBootstrap(desc);

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto& plan = result.Unwrap();
    EXPECT_EQ(plan.mode, duct::editor::EditorBootstrapMode::ProjectLauncher);
    EXPECT_FALSE(plan.project.has_value());
    EXPECT_NE(plan.launcherInitialError.find("--dev-empty-workspace"), std::string_view::npos);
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

TEST(EditorBootstrap, InvalidProjectOpensLauncherWithVisibleError) {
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
    EXPECT_NE(plan.launcherInitialError.find("Project load failed"), std::string_view::npos);
}

TEST(EditorBootstrap, ProjectAndDevEmptyWorkspaceAreMutuallyExclusive) {
    duct::editor::EditorBootstrapDesc desc;
    desc.projectPath = "any.ductproj";
    desc.devEmptyWorkspace = true;

    auto result = duct::editor::ResolveEditorBootstrap(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}
