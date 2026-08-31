#include "engine/ui/editor_widgets/duct_workspace_tab_strip.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>

namespace {

using namespace duct::editor_widgets;

constexpr auto Tab(std::uint64_t id, const char* label) -> DuctWorkspaceTabItemDesc {
    return {.id = {.value = id}, .label = label};
}

auto BaseDesc(std::span<const DuctWorkspaceTabItemDesc> tabs) -> DuctWorkspaceTabStripDesc {
    return {
        .id = {.value = "workspace-tabs"},
        .rect = {.min = {.x = 10.0F, .y = 20.0F}, .max = {.x = 610.0F, .y = 54.0F}},
        .tabs = tabs,
        .activeTab =
            tabs.empty() ? std::nullopt : std::optional<DuctWorkspaceTabId>{tabs.front().id},
        .scale = duct::test::MakeUiLayoutScale(),
    };
}

TEST(DuctWorkspaceTabStrip, SingleTabAlwaysRetainsAVisibleDragHandle) {
    const std::array tabs{Tab(1, "Scene")};
    auto layout = BuildDuctWorkspaceTabStripLayout(BaseDesc(tabs));
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    ASSERT_EQ(layout.Unwrap().visibleTabs.size(), 1U);
    EXPECT_EQ(layout.Unwrap().visibleTabs.front().sourceIndex, 0U);
    EXPECT_FALSE(layout.Unwrap().overflowButtonRect.has_value());
}

TEST(DuctWorkspaceTabStrip, DragKeepsGhostAndBuildsInsertionLineWithoutRemovingSource) {
    const std::array tabs{Tab(1, "Scene"), Tab(2, "Materials"), Tab(3, "Animation")};
    auto desc = BaseDesc(tabs);
    desc.activeTab = tabs[1].id;
    desc.drag = DuctWorkspaceTabDragVisual{
        .workspace = tabs[1].id,
        .pointer = {.x = 25.0F, .y = 30.0F},
        .sourceIsThisHost = true,
        .acceptsDrop = true,
    };
    auto layout = BuildDuctWorkspaceTabStripLayout(desc);
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_EQ(layout.Unwrap().visibleTabs.size(), tabs.size());
    EXPECT_TRUE(layout.Unwrap().ghostPlaceholderRect.has_value());
    ASSERT_TRUE(layout.Unwrap().insertionIndex.has_value());
    EXPECT_EQ(*layout.Unwrap().insertionIndex, 0U);
    EXPECT_TRUE(layout.Unwrap().insertionLineRect.has_value());
}

TEST(DuctWorkspaceTabStrip, CrossHostDropCanInsertAfterLastTab) {
    const std::array tabs{Tab(1, "Scene"), Tab(2, "Materials")};
    auto desc = BaseDesc(tabs);
    desc.drag = DuctWorkspaceTabDragVisual{
        .workspace = {.value = 9},
        .pointer = {.x = 600.0F, .y = 30.0F},
        .sourceIsThisHost = false,
        .acceptsDrop = true,
    };
    auto layout = BuildDuctWorkspaceTabStripLayout(desc);
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    ASSERT_TRUE(layout.Unwrap().insertionIndex.has_value());
    EXPECT_EQ(*layout.Unwrap().insertionIndex, 2U);
}

TEST(DuctWorkspaceTabStrip, SameHostInsertionIndexAccountsForTheGhostSourceSlot) {
    const std::array tabs{Tab(1, "Scene"), Tab(2, "Materials"), Tab(3, "Animation")};
    auto desc = BaseDesc(tabs);
    desc.drag = DuctWorkspaceTabDragVisual{
        .workspace = tabs[1].id,
        .pointer = {.x = 280.0F, .y = 30.0F},
        .sourceIsThisHost = true,
        .acceptsDrop = true,
    };
    auto layout = BuildDuctWorkspaceTabStripLayout(desc);
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    ASSERT_TRUE(layout.Unwrap().insertionIndex.has_value());
    EXPECT_EQ(*layout.Unwrap().insertionIndex, 1U);
}

TEST(DuctWorkspaceTabStrip, OverflowKeepsActiveTabVisibleAndPreservesModelOrder) {
    const std::array tabs{Tab(1, "Scene"), Tab(2, "Materials"), Tab(3, "Animation"),
                          Tab(4, "Profiler")};
    auto desc = BaseDesc(tabs);
    desc.rect.max.x = 260.0F;
    desc.activeTab = tabs[3].id;
    auto layout = BuildDuctWorkspaceTabStripLayout(desc);
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    ASSERT_TRUE(layout.Unwrap().overflowButtonRect.has_value());
    EXPECT_FALSE(layout.Unwrap().overflowedIndices.empty());
    EXPECT_TRUE(std::ranges::any_of(layout.Unwrap().visibleTabs,
                                    [](const auto& item) { return item.sourceIndex == 3U; }));
}

TEST(DuctWorkspaceTabStrip, ContextActionsExposeProductCommandsWithHostAwareAvailability) {
    const auto primary = BuildDuctWorkspaceTabContextActions(true, 0);
    ASSERT_EQ(primary.size(), 5U);
    EXPECT_FALSE(primary[0].enabled);
    EXPECT_FALSE(primary[1].enabled);
    EXPECT_EQ(primary[2].action, DuctWorkspaceTabContextAction::MoveToNewWindow);
    EXPECT_EQ(primary[3].action, DuctWorkspaceTabContextAction::ResetWorkspaceLayout);

    const auto auxiliary = BuildDuctWorkspaceTabContextActions(false, 2);
    EXPECT_TRUE(auxiliary[0].enabled);
    EXPECT_TRUE(auxiliary[1].enabled);
}

} // namespace
