#include "editor-app/app/project_launcher.h"

#include "engine/tools/editor_project/project_template.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace {

auto CreateProject(duct::tests::TempDir& temp, std::string_view name) -> duct::config::Project {
    auto created = duct::editor_project::CreateProjectFromTemplate(
        duct::editor_project::CreateProjectTemplateDesc{
            .projectName = std::string{name},
            .targetParentDir = temp.Path(),
        });
    EXPECT_TRUE(created.IsOk()) << created.GetMessage();
    return created.Unwrap();
}

} // namespace

TEST(ProjectLauncherController, MissingIndexLoadsReadyEmpty) {
    auto temp = duct::tests::TempDir::Create("project_launcher_missing_index").Unwrap();
    duct::editor::ProjectLauncherController controller;

    auto init = controller.Initialize(duct::editor::ProjectLauncherDesc{
        .indexPath = temp.Path() / "recent_projects.toml",
    });

    ASSERT_TRUE(init.IsOk()) << init.GetMessage();
    EXPECT_EQ(controller.IndexState(), duct::editor::ProjectLauncherIndexState::ReadyEmpty);
    EXPECT_TRUE(controller.Index().entries.empty());
}

TEST(ProjectLauncherController, CorruptIndexIsVisibleState) {
    auto temp = duct::tests::TempDir::Create("project_launcher_corrupt_index").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    std::ofstream out(indexPath);
    out << "not a project index";
    out.close();

    duct::editor::ProjectLauncherController controller;
    auto init = controller.Initialize(duct::editor::ProjectLauncherDesc{.indexPath = indexPath});

    ASSERT_TRUE(init.IsOk()) << init.GetMessage();
    EXPECT_EQ(controller.IndexState(), duct::editor::ProjectLauncherIndexState::IndexError);
    EXPECT_NE(controller.LastError().find("Recent projects index failed"), std::string::npos);
}

TEST(ProjectLauncherController, OpenProjectUpdatesIndexByStableProjectId) {
    auto temp = duct::tests::TempDir::Create("project_launcher_open_updates_index").Unwrap();
    const auto project = CreateProject(temp, "OpenMe");

    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::ProjectLauncherDesc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());

    auto opened = controller.OpenProjectPath(project.projectPath);

    ASSERT_TRUE(opened.IsOk()) << opened.GetMessage();
    ASSERT_EQ(controller.Index().entries.size(), 1U);
    EXPECT_EQ(controller.Index().entries[0].projectId, project.id);
    EXPECT_EQ(controller.Index().entries[0].projectFilePath,
              std::filesystem::weakly_canonical(project.projectPath));
}

TEST(ProjectLauncherController, CreateProjectUpdatesIndexAndReturnsValidatedProject) {
    auto temp = duct::tests::TempDir::Create("project_launcher_create_updates_index").Unwrap();
    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::ProjectLauncherDesc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());

    auto created = controller.CreateProject("CreatedProject", temp.Path());

    ASSERT_TRUE(created.IsOk()) << created.GetMessage();
    const auto project = created.Unwrap();
    ASSERT_FALSE(project.id.IsNull());
    ASSERT_EQ(controller.Index().entries.size(), 1U);
    EXPECT_EQ(controller.Index().entries[0].projectId, project.id);

    duct::editor::ProjectLauncherController reloaded;
    ASSERT_TRUE(reloaded
                    .Initialize(duct::editor::ProjectLauncherDesc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());
    ASSERT_EQ(reloaded.Index().entries.size(), 1U);
    EXPECT_EQ(reloaded.Index().entries[0].projectId, project.id);
}

TEST(ProjectLauncherController, InvalidOpenDoesNotLaunchOrMutateIndex) {
    auto temp = duct::tests::TempDir::Create("project_launcher_invalid_open").Unwrap();
    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::ProjectLauncherDesc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());

    auto opened = controller.OpenProjectPath(temp.Path() / "missing.ductproj");

    ASSERT_TRUE(opened.IsErr());
    EXPECT_TRUE(controller.Index().entries.empty());
    EXPECT_NE(controller.LastError().find("Open project failed"), std::string::npos);
}

TEST(ProjectLauncherController, FavoriteRemoveAndMissingUseStableProjectId) {
    auto temp = duct::tests::TempDir::Create("project_launcher_project_id_actions").Unwrap();
    const auto first = CreateProject(temp, "FirstProject");
    const auto second = CreateProject(temp, "SecondProject");

    duct::editor::ProjectLauncherController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::ProjectLauncherDesc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());
    ASSERT_TRUE(controller.OpenProjectPath(first.projectPath).IsOk());
    ASSERT_TRUE(controller.OpenProjectPath(second.projectPath).IsOk());
    ASSERT_EQ(controller.Index().entries.size(), 2U);

    ASSERT_TRUE(controller.ToggleFavorite(first.id).IsOk());
    const auto firstIt =
        std::find_if(controller.Index().entries.begin(), controller.Index().entries.end(),
                     [&first](const duct::editor_project::EditorProjectIndexEntry& entry) {
                         return entry.projectId == first.id;
                     });
    ASSERT_NE(firstIt, controller.Index().entries.end());
    EXPECT_TRUE(firstIt->favorite);

    ASSERT_TRUE(controller.MarkMissing(second.id, "manifest not found").IsOk());
    const auto secondIt =
        std::find_if(controller.Index().entries.begin(), controller.Index().entries.end(),
                     [&second](const duct::editor_project::EditorProjectIndexEntry& entry) {
                         return entry.projectId == second.id;
                     });
    ASSERT_NE(secondIt, controller.Index().entries.end());
    EXPECT_EQ(secondIt->state, duct::editor_project::EditorProjectIndexEntryState::Missing);
    EXPECT_NE(secondIt->diagnostic.find("manifest not found"), std::string::npos);

    ASSERT_TRUE(controller.RemoveRecent(first.id).IsOk());
    ASSERT_EQ(controller.Index().entries.size(), 1U);
    EXPECT_EQ(controller.Index().entries[0].projectId, second.id);
}
