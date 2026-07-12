#include "editor-app/app/manager/project_manager/preview/project_manager_mock_data_source.h"
#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"

#include "engine/core/identity/project_id.h"

#include <gtest/gtest.h>

#include <string>

TEST(ProjectManagerMockDataSource, DefaultPreviewUsesStableRelativeMockRecords) {
    auto source = duct::editor::ProjectManagerMockDataSource::CreateDefault();

    ASSERT_EQ(source.IndexState(), duct::editor::ProjectManagerIndexState::ReadyList);
    ASSERT_EQ(source.Index().entries.size(), 5U);
    EXPECT_EQ(source.Index().entries[0].displayName, "Ocean Study");
    EXPECT_EQ(source.Index().entries[2].displayName, "Ocean Study");
    for (const auto& entry : source.Index().entries) {
        EXPECT_FALSE(entry.projectId.IsNull());
        EXPECT_FALSE(entry.projectFilePath.is_absolute());
        EXPECT_FALSE(entry.projectRootPath.is_absolute());
        EXPECT_GT(entry.lastOpenedUnixSeconds, 0U);
    }
}

TEST(ProjectManagerMockDataSource, PreviewScenarioReferencesTheMockSource) {
    auto source = duct::editor::ProjectManagerMockDataSource::CreateDefault();

    auto scenario = duct::editor::MakeDefaultProjectManagerPreviewScenario(source);

    ASSERT_TRUE(scenario.IsOk()) << scenario.GetMessage();
    EXPECT_TRUE(scenario.Unwrap().detailDrawerOpen);
    EXPECT_EQ(scenario.Unwrap().selectedProjectGuid,
              duct::core::FormatGuid(source.Index().entries.front().projectId));
}

TEST(ProjectManagerMockDataSource, MutablePreviewActionsStayInsideMockData) {
    auto source = duct::editor::ProjectManagerMockDataSource::CreateDefault();
    const auto favoriteId = source.Index().entries.front().projectId;
    const bool initialFavorite = source.Index().entries.front().favorite;

    auto toggled = source.ToggleFavorite(favoriteId);

    ASSERT_TRUE(toggled.IsOk()) << toggled.GetMessage();
    EXPECT_EQ(source.Index().entries.front().favorite, !initialFavorite);

    auto removed = source.RemoveRecent(favoriteId);
    ASSERT_TRUE(removed.IsOk()) << removed.GetMessage();
    EXPECT_EQ(source.Index().entries.size(), 4U);

    source.Reset();
    ASSERT_EQ(source.Index().entries.size(), 5U);
    EXPECT_EQ(source.Index().entries.front().favorite, initialFavorite);
}
