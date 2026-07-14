#include "editor-app/app/bootstrap/editor_bootstrap.h"

#include "engine/tools/editor_project/project_template.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace {

auto CreateValidProject(duct::tests::TempDir& temp) -> std::filesystem::path {
    duct::editor_project::CreateProjectTemplateDesc desc{
        .projectName = "BootstrapProject",
        .targetParentDir = temp.Path(),
    };
    auto result = duct::editor_project::CreateProjectFromTemplate(desc);
    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
    return result.Unwrap().projectPath;
}
} // namespace

TEST(EditorBootstrap, NoProjectOpensProjectManager) {
    const duct::editor::EditorBootstrapDesc desc{};

    auto result = duct::editor::ResolveEditorBootstrap(desc);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& plan = result.Unwrap();
    EXPECT_EQ(plan.mode, duct::editor::EditorBootstrapMode::ProjectManager);
    EXPECT_FALSE(plan.project.has_value());
    EXPECT_FALSE(plan.managerStartupError.has_value());
}

TEST(EditorBootstrap, ValidProjectLaunchesWorkspace) {
    auto temp = duct::tests::TempDir::Create("editor_bootstrap_valid_project").Unwrap();
    const auto projectPath = CreateValidProject(temp);

    duct::editor::EditorBootstrapDesc desc;
    const auto projectPathText = projectPath.string();
    desc.projectPath = projectPathText.c_str();

    auto result = duct::editor::ResolveEditorBootstrap(desc);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& plan = result.Unwrap();
    EXPECT_EQ(plan.mode, duct::editor::EditorBootstrapMode::Workspace);
    ASSERT_TRUE(plan.project.has_value());
    EXPECT_EQ(plan.project->projectPath, std::filesystem::weakly_canonical(projectPath));
}

TEST(EditorBootstrap, InvalidProjectOpensManagerWithVisibleError) {
    auto temp = duct::tests::TempDir::Create("editor_bootstrap_invalid_project").Unwrap();
    const auto missingPath = temp.Subpath("missing.ductproj");

    duct::editor::EditorBootstrapDesc desc;
    const auto missingPathText = missingPath.string();
    desc.projectPath = missingPathText.c_str();

    auto result = duct::editor::ResolveEditorBootstrap(desc);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& plan = result.Unwrap();
    EXPECT_EQ(plan.mode, duct::editor::EditorBootstrapMode::ProjectManager);
    EXPECT_FALSE(plan.project.has_value());
    ASSERT_TRUE(plan.managerStartupError.has_value());
    EXPECT_EQ(plan.managerStartupError->summary, "The project file could not be found.");
    EXPECT_EQ(plan.managerStartupError->detail, missingPathText);
}

TEST(EditorBootstrap, CorruptedProjectPreservesDiagnosticAndPathInTypedError) {
    auto temp = duct::tests::TempDir::Create("editor_bootstrap_corrupted_project").Unwrap();
    const auto projectPath = temp.Subpath("corrupted.ductproj");
    {
        std::ofstream file(projectPath);
        ASSERT_TRUE(file.is_open());
        file << "[project\n";
    }

    duct::editor::EditorBootstrapDesc desc;
    const auto projectPathText = projectPath.string();
    desc.projectPath = projectPathText.c_str();

    auto result = duct::editor::ResolveEditorBootstrap(desc);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& plan = result.Unwrap();
    ASSERT_TRUE(plan.managerStartupError.has_value());
    EXPECT_EQ(plan.managerStartupError->summary, "The project file is invalid.");
    EXPECT_NE(plan.managerStartupError->detail.find("Invalid section header"), std::string::npos);
    EXPECT_NE(plan.managerStartupError->detail.find(projectPathText), std::string::npos);
}

TEST(EditorBootstrap, ReleaseVisualPreviewUsesTypedStartupError) {
    duct::editor::EditorBootstrapDesc desc;
    desc.pmVisualPreview = true;
    desc.buildKind = duct::editor::EditorBuildKind::Release;

    auto result = duct::editor::ResolveEditorBootstrap(desc);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& plan = result.Unwrap();
    EXPECT_EQ(plan.mode, duct::editor::EditorBootstrapMode::ProjectManager);
    ASSERT_TRUE(plan.managerStartupError.has_value());
    EXPECT_EQ(plan.managerStartupError->summary,
              "Visual preview is unavailable in release editor builds.");
    EXPECT_TRUE(plan.managerStartupError->detail.empty());
}

TEST(EditorBootstrap, CaptureSyncRequiresProtectedVisualPreview) {
    duct::editor::EditorBootstrapDesc desc;
    desc.pmVisualPreviewCaptureSync = true;

    auto result = duct::editor::ResolveEditorBootstrap(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}
