#include "editor-app/app/manager/project_manager_surface_adapter.h"

#include "engine/core/identity/project_id.h"

#include <gtest/gtest.h>

#include <array>
#include <cstring>
#include <filesystem>
#include <string>
#include <type_traits>

namespace {

using duct::editor::ProjectManagerIndexState;
using duct::editor::ProjectManagerSurfaceAdapterDesc;
using duct::editor::ProjectManagerSurfaceAdapterStorage;

static_assert(
    std::is_same_v<decltype(duct::editor::ui::ProjectManagerRowView{}.stableId), const char*>);
static_assert(
    std::is_same_v<decltype(duct::editor::ui::ProjectManagerRowView{}.displayName), const char*>);
static_assert(std::is_same_v<decltype(duct::editor::ui::ProjectManagerRowView{}.searchableText),
                             const char*>);
static_assert(
    std::is_same_v<decltype(duct::editor::ui::ProjectManagerBannerView{}.message), const char*>);
static_assert(std::is_same_v<decltype(duct::editor::ui::ProjectManagerSurfaceViewModel{}.title),
                             const char*>);

auto MakeIndex(std::size_t entryCount) -> duct::editor_project::EditorProjectIndex {
    duct::editor_project::EditorProjectIndex index;
    index.entries.reserve(entryCount);
    for (std::size_t i = 0; i < entryCount; ++i) {
        index.entries.push_back(duct::editor_project::EditorProjectIndexEntry{
            .projectId = duct::core::GenerateProjectIdV4(),
            .displayName = "Project " + std::to_string(i),
            .projectFilePath = std::filesystem::path{"D:/Duct/Test/Project" + std::to_string(i) +
                                                     "/Project.ductproj"},
            .projectRootPath = std::filesystem::path{"D:/Duct/Test/Project" + std::to_string(i)},
            .lastOpenedUnixSeconds = 1704067200ULL + i * 60ULL,
            .favorite = i % 2 == 0,
            .state = i % 3 == 0 ? duct::editor_project::EditorProjectIndexEntryState::Missing
                                : duct::editor_project::EditorProjectIndexEntryState::Valid,
        });
    }
    return index;
}

} // namespace

TEST(ProjectManagerSurfaceAdapter, ViewsPointAtStableAdapterStorage) {
    auto index = MakeIndex(96);
    ProjectManagerSurfaceAdapterStorage storage;
    std::array<char, 64> search{};
    const std::string selectedGuid = duct::core::FormatGuid(index.entries[17].projectId);

    auto model = duct::editor::BuildProjectManagerSurfaceViewModel(
        ProjectManagerSurfaceAdapterDesc{
            .indexState = ProjectManagerIndexState::ReadyList,
            .index = index,
            .lastError = "index warning",
            .actionError = "open failed",
            .actionMessage = "imported",
            .selectedProjectGuid = selectedGuid,
            .searchText = search.data(),
            .searchBuffer = search.data(),
            .searchBufferSize = search.size(),
        },
        storage);

    ASSERT_EQ(model.rows.size(), index.entries.size());
    ASSERT_EQ(storage.rowText.size(), index.entries.size());
    for (std::size_t i = 0; i < model.rows.size(); ++i) {
        const auto& row = model.rows[i];
        const auto& text = storage.rowText[i];
        EXPECT_EQ(row.stableId, text.stableId.c_str());
        EXPECT_EQ(row.displayName, text.displayName.c_str());
        EXPECT_EQ(row.path, text.path.c_str());
        EXPECT_EQ(row.lastOpenedText, text.lastOpenedText.c_str());
        EXPECT_EQ(row.searchableText, text.searchableText.c_str());
        EXPECT_STREQ(row.displayName, index.entries[i].displayName.c_str());
        EXPECT_NE(std::string{row.lastOpenedText}.find("Last opened 2024-01-01"),
                  std::string::npos);
        EXPECT_EQ(std::strlen(row.stableId), text.stableId.size());
    }
    EXPECT_TRUE(model.rows[17].selected);
    ASSERT_EQ(model.filteredRowIndices.size(), model.rows.size());

    ASSERT_EQ(model.banners.size(), 3U);
    ASSERT_EQ(storage.bannerText.size(), 3U);
    for (std::size_t i = 0; i < model.banners.size(); ++i) {
        EXPECT_EQ(model.banners[i].message, storage.bannerText[i].message.c_str());
    }
}

TEST(ProjectManagerSurfaceAdapter, IndexErrorSuppressesRowsAndShowsRepairBanner) {
    auto index = MakeIndex(8);
    ProjectManagerSurfaceAdapterStorage storage;

    auto model = duct::editor::BuildProjectManagerSurfaceViewModel(
        ProjectManagerSurfaceAdapterDesc{
            .indexState = ProjectManagerIndexState::IndexError,
            .index = index,
            .lastError = "cannot parse index",
        },
        storage);

    EXPECT_TRUE(model.rows.empty());
    ASSERT_GE(model.banners.size(), 2U);
    EXPECT_EQ(model.banners[0].kind, duct::editor::ui::ProjectManagerBannerKind::Error);
    EXPECT_NE(std::string{model.banners[0].message}.find("Recent projects are unavailable"),
              std::string::npos);
    EXPECT_STREQ(model.banners[1].message, "cannot parse index");
    EXPECT_TRUE(model.indexRepairAvailable);
}

TEST(ProjectManagerSurfaceAdapter, PrecomputesSearchProjectionAndTimestampText) {
    auto index = MakeIndex(3);
    index.entries[0].displayName = "Alpha";
    index.entries[1].displayName = "Beta";
    index.entries[2].displayName = "Alpha Tools";
    index.entries[0].lastOpenedUnixSeconds = 0;

    ProjectManagerSurfaceAdapterStorage storage;
    auto model = duct::editor::BuildProjectManagerSurfaceViewModel(
        ProjectManagerSurfaceAdapterDesc{
            .indexState = ProjectManagerIndexState::ReadyList,
            .index = index,
            .searchText = "ALPHA",
        },
        storage);

    ASSERT_EQ(model.filteredRowIndices.size(), 2U);
    EXPECT_EQ(model.filteredRowIndices[0], 0U);
    EXPECT_EQ(model.filteredRowIndices[1], 2U);
    EXPECT_EQ(storage.rowText[0].searchableText, "alpha\nd:/duct/test/project0/project.ductproj");
    EXPECT_STREQ(model.rows[0].lastOpenedText, "Never opened");
    EXPECT_NE(std::string{model.rows[2].lastOpenedText}.find("Last opened 2024-01-01"),
              std::string::npos);
}
