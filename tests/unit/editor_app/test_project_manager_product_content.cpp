#include "editor-app/app/manager/project_manager/product/project_manager_product_content.h"

#include "editor-app/app/manager/project_manager_controller.h"
#include "engine/core/identity/project_id.h"
#include "engine/tools/editor_project/project_index.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string_view>
#include <utility>

namespace {

using duct::core::ProjectId;
using duct::editor::ProjectManagerController;
using duct::editor::ProjectManagerDesc;
using duct::editor::ProjectManagerProductContent;
using duct::editor_project::EditorProjectIndex;
using duct::editor_project::EditorProjectIndexEntry;
using duct::editor_project::EditorProjectIndexEntryState;

[[nodiscard]] auto MakeEntry(ProjectId id, std::string_view name, std::uint64_t lastOpened,
                             bool favorite = false) -> EditorProjectIndexEntry {
    return EditorProjectIndexEntry{
        .projectId = id,
        .displayName = std::string{name},
        .projectFilePath = std::filesystem::path{"projects"} / std::string{name} /
                           (std::string{name} + ".ductproj"),
        .projectRootPath = std::filesystem::path{"projects"} / std::string{name},
        .engineVersion = "0.1.0-dev",
        .lastOpenedUnixSeconds = lastOpened,
        .lastSeenUnixSeconds = lastOpened,
        .favorite = favorite,
        .state = EditorProjectIndexEntryState::Valid,
    };
}

} // namespace

TEST(ProjectManagerProductContent, ProjectsUseStableIdsAndDeterministicProductOrder) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_content_order").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";

    constexpr ProjectId kOlder{0x1000000000000000ULL, 0x8000000000000001ULL};
    constexpr ProjectId kNewer{0x1000000000000000ULL, 0x8000000000000002ULL};
    constexpr ProjectId kFavorite{0x1000000000000000ULL, 0x8000000000000003ULL};
    EditorProjectIndex index;
    index.entries.push_back(MakeEntry(kOlder, "Older", 100));
    index.entries.push_back(MakeEntry(kFavorite, "Favorite", 50, true));
    index.entries.push_back(MakeEntry(kNewer, "Newer", 200));
    ASSERT_TRUE(duct::editor_project::SaveProjectIndexAtomic(index, indexPath).IsOk());

    ProjectManagerController controller;
    ASSERT_TRUE(controller.Initialize(ProjectManagerDesc{.indexPath = indexPath}).IsOk());

    ProjectManagerProductContent content;
    ASSERT_TRUE(content.Rebuild(controller).IsOk());
    const auto view = content.View();

    ASSERT_EQ(view.projects.size(), 3U);
    EXPECT_EQ(view.projects[0].stableId, duct::core::FormatGuid(kFavorite));
    EXPECT_EQ(view.projects[1].stableId, duct::core::FormatGuid(kNewer));
    EXPECT_EQ(view.projects[2].stableId, duct::core::FormatGuid(kOlder));
    EXPECT_EQ(view.projects[0].created, "—");
    EXPECT_EQ(view.projects[0].lastEdited, "—");
    EXPECT_EQ(view.projects[0].projectType, "—");
    EXPECT_TRUE(view.capabilities.newProject);
    EXPECT_TRUE(view.capabilities.importProject);
    EXPECT_TRUE(view.capabilities.scanFolder);
    EXPECT_FALSE(view.capabilities.openProject);
    EXPECT_TRUE(view.capabilities.openProjectFolder);
    EXPECT_TRUE(view.capabilities.removeProject);
    EXPECT_FALSE(view.capabilities.duplicateProject);
    EXPECT_FALSE(view.capabilities.renameProject);
    EXPECT_FALSE(view.capabilities.saveProjectAsTemplate);
    EXPECT_FALSE(view.capabilities.createProject);
    EXPECT_FALSE(view.capabilities.openTemplateFolder);
    EXPECT_FALSE(view.capabilities.deleteTemplate);
    EXPECT_FALSE(view.capabilities.checkForUpdates);
    ASSERT_EQ(view.projectSortItems.size(), 3U);
    EXPECT_STREQ(view.projectSortItems[0], "Recently Opened");
}

TEST(ProjectManagerProductContent, EmptyIndexHasNoSyntheticProjectAndOneSupportedTemplate) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_content_empty").Unwrap();
    ProjectManagerController controller;
    ASSERT_TRUE(controller
                    .Initialize(ProjectManagerDesc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());

    ProjectManagerProductContent content;
    ASSERT_TRUE(content.Rebuild(controller).IsOk());
    const auto view = content.View();

    EXPECT_TRUE(view.projects.empty());
    ASSERT_EQ(view.templates.size(), 1U);
    EXPECT_EQ(view.templates.front().stableId, "empty-project");
    EXPECT_FALSE(view.capabilities.createProject);
    EXPECT_FALSE(view.capabilities.openTemplateFolder);
    EXPECT_FALSE(view.capabilities.deleteTemplate);
}

TEST(ProjectManagerProductContent, HealthRowsPreserveIndexStateAndDiagnostic) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_content_missing").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";

    constexpr ProjectId kMissing{0x1000000000000000ULL, 0x8000000000000004ULL};
    EditorProjectIndex index;
    auto entry = MakeEntry(kMissing, "Missing", 100);
    entry.state = EditorProjectIndexEntryState::Missing;
    entry.diagnostic = "Project manifest no longer exists";
    entry.engineVersion.clear();
    entry.projectRootPath = std::filesystem::path{"projects"} / "old" / ".." / "Missing";
    entry.projectFilePath = entry.projectRootPath / "Missing.ductproj";
    const auto expectedPath = entry.projectRootPath.lexically_normal().string();
    index.entries.push_back(std::move(entry));

    constexpr ProjectId kCorrupt{0x1000000000000000ULL, 0x8000000000000005ULL};
    auto corrupt = MakeEntry(kCorrupt, "Corrupt", 200);
    corrupt.state = EditorProjectIndexEntryState::Corrupt;
    corrupt.diagnostic = "Project manifest could not be parsed";
    index.entries.push_back(std::move(corrupt));
    ASSERT_TRUE(duct::editor_project::SaveProjectIndexAtomic(index, indexPath).IsOk());

    ProjectManagerController controller;
    ASSERT_TRUE(controller.Initialize(ProjectManagerDesc{.indexPath = indexPath}).IsOk());

    ProjectManagerProductContent content;
    ASSERT_TRUE(content.Rebuild(controller).IsOk());
    const auto view = content.View();

    ASSERT_EQ(view.projects.size(), 2U);
    EXPECT_EQ(view.projects[0].status, "Corrupt");
    EXPECT_EQ(view.projects[0].statusTone, duct::editor::ProjectManagerTagTone::Error);
    EXPECT_FALSE(view.projects[0].missingPath);
    EXPECT_EQ(view.projects[0].diagnostic, "Project manifest could not be parsed");
    EXPECT_EQ(view.projects[1].status, "Missing");
    EXPECT_EQ(view.projects[1].statusTone, duct::editor::ProjectManagerTagTone::Warning);
    EXPECT_TRUE(view.projects[1].missingPath);
    EXPECT_EQ(view.projects[1].diagnostic, "Project manifest no longer exists");
    EXPECT_EQ(view.projects[1].engineVersion, "—");
    EXPECT_EQ(view.projects[1].path, expectedPath);
}

TEST(ProjectManagerProductContent, OwnsPresentationStorageAfterControllerLifetimeEnds) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_content_lifetime").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    constexpr ProjectId kProject{0x1000000000000000ULL, 0x8000000000000006ULL};
    EditorProjectIndex index;
    index.entries.push_back(MakeEntry(kProject, "Owned", 100));
    ASSERT_TRUE(duct::editor_project::SaveProjectIndexAtomic(index, indexPath).IsOk());

    ProjectManagerProductContent content;
    {
        ProjectManagerController controller;
        ASSERT_TRUE(controller.Initialize(ProjectManagerDesc{.indexPath = indexPath}).IsOk());
        ASSERT_TRUE(content.Rebuild(controller).IsOk());
    }

    const auto view = content.View();
    ASSERT_EQ(view.projects.size(), 1U);
    EXPECT_EQ(view.projects.front().stableId, duct::core::FormatGuid(kProject));
    EXPECT_EQ(view.projects.front().name, "Owned");
}
