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
using duct::editor::project_manager::Controller;
using duct::editor::project_manager::Desc;
using duct::editor::project_manager::ProductContent;
using duct::editor_project::ProjectIndex;
using duct::editor_project::ProjectIndexEntry;
using duct::editor_project::ProjectIndexEntryState;

[[nodiscard]] auto MakeEntry(ProjectId id, std::string_view name, std::uint64_t lastOpened,
                             bool favorite = false) -> ProjectIndexEntry {
    return ProjectIndexEntry{
        .projectId = id,
        .displayName = std::string{name},
        .projectFilePath = std::filesystem::path{"projects"} / std::string{name} /
                           (std::string{name} + ".ductproj"),
        .projectRootPath = std::filesystem::path{"projects"} / std::string{name},
        .engineVersion = "0.1.0-dev",
        .lastOpenedUnixSeconds = lastOpened,
        .lastSeenUnixSeconds = lastOpened,
        .favorite = favorite,
        .state = ProjectIndexEntryState::Valid,
    };
}

} // namespace

TEST(ProjectManagerProductContent, ProjectsUseStableIdsAndDeterministicProductOrder) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_content_order").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";

    constexpr ProjectId kOlder{0x1000000000000000ULL, 0x8000000000000001ULL};
    constexpr ProjectId kNewer{0x1000000000000000ULL, 0x8000000000000002ULL};
    constexpr ProjectId kFavorite{0x1000000000000000ULL, 0x8000000000000003ULL};
    ProjectIndex index;
    index.entries.push_back(MakeEntry(kOlder, "Older", 100));
    index.entries.push_back(MakeEntry(kFavorite, "Favorite", 50, true));
    index.entries.push_back(MakeEntry(kNewer, "Newer", 200));
    ASSERT_TRUE(duct::editor_project::SaveProjectIndexAtomic(index, indexPath).IsOk());

    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(
        controller.Initialize(duct::editor::project_manager::Desc{.indexPath = indexPath}).IsOk());

    duct::editor::project_manager::ProductContent content;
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
    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::project_manager::Desc{
                        .indexPath = temp.Path() / "recent_projects.toml",
                    })
                    .IsOk());

    duct::editor::project_manager::ProductContent content;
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
    ProjectIndex index;
    auto entry = MakeEntry(kMissing, "Missing", 100);
    entry.state = ProjectIndexEntryState::Missing;
    entry.diagnostic = "Project manifest no longer exists";
    entry.engineVersion.clear();
    entry.projectRootPath = std::filesystem::path{"projects"} / "old" / ".." / "Missing";
    entry.projectFilePath = entry.projectRootPath / "Missing.ductproj";
    const auto expectedPath = entry.projectRootPath.lexically_normal().string();
    index.entries.push_back(std::move(entry));

    constexpr ProjectId kCorrupt{0x1000000000000000ULL, 0x8000000000000005ULL};
    auto corrupt = MakeEntry(kCorrupt, "Corrupt", 200);
    corrupt.state = ProjectIndexEntryState::Corrupt;
    corrupt.diagnostic = "Project manifest could not be parsed";
    index.entries.push_back(std::move(corrupt));
    ASSERT_TRUE(duct::editor_project::SaveProjectIndexAtomic(index, indexPath).IsOk());

    duct::editor::project_manager::Controller controller;
    ASSERT_TRUE(
        controller.Initialize(duct::editor::project_manager::Desc{.indexPath = indexPath}).IsOk());

    duct::editor::project_manager::ProductContent content;
    ASSERT_TRUE(content.Rebuild(controller).IsOk());
    const auto view = content.View();

    ASSERT_EQ(view.projects.size(), 2U);
    EXPECT_EQ(view.projects[0].status, "Corrupt");
    EXPECT_EQ(view.projects[0].statusTone, duct::editor::project_manager::TagTone::Error);
    EXPECT_FALSE(view.projects[0].missingPath);
    EXPECT_EQ(view.projects[0].diagnostic, "Project manifest could not be parsed");
    EXPECT_EQ(view.projects[1].status, "Missing");
    EXPECT_EQ(view.projects[1].statusTone, duct::editor::project_manager::TagTone::Warning);
    EXPECT_TRUE(view.projects[1].missingPath);
    EXPECT_EQ(view.projects[1].diagnostic, "Project manifest no longer exists");
    EXPECT_EQ(view.projects[1].engineVersion, "—");
    EXPECT_EQ(view.projects[1].path, expectedPath);
}

TEST(ProjectManagerProductContent, OwnsPresentationStorageAfterControllerLifetimeEnds) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_content_lifetime").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    constexpr ProjectId kProject{0x1000000000000000ULL, 0x8000000000000006ULL};
    ProjectIndex index;
    index.entries.push_back(MakeEntry(kProject, "Owned", 100));
    ASSERT_TRUE(duct::editor_project::SaveProjectIndexAtomic(index, indexPath).IsOk());

    duct::editor::project_manager::ProductContent content;
    {
        duct::editor::project_manager::Controller controller;
        ASSERT_TRUE(
            controller.Initialize(duct::editor::project_manager::Desc{.indexPath = indexPath})
                .IsOk());
        ASSERT_TRUE(content.Rebuild(controller).IsOk());
    }

    const auto view = content.View();
    ASSERT_EQ(view.projects.size(), 1U);
    EXPECT_EQ(view.projects.front().stableId, duct::core::FormatGuid(kProject));
    EXPECT_EQ(view.projects.front().name, "Owned");
}
