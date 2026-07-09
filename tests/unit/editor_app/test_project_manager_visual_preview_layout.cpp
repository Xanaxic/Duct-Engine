#include "editor-app/app/manager/project_manager_visual_preview_layout.h"

#include <gtest/gtest.h>

#include <array>
#include <string_view>

TEST(ProjectManagerVisualPreviewLayout, ResolvesReferenceBaseline) {
    auto result = duct::editor::ResolveProjectManagerVisualPreviewLayout(1360.0F, 916.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.navigation.height, 52.0F);
    EXPECT_FLOAT_EQ(layout.toolbar.height, 76.0F);
    EXPECT_FLOAT_EQ(layout.statusBar.height, 52.0F);
    EXPECT_FLOAT_EQ(layout.projectList.width, 972.0F);
    EXPECT_FLOAT_EQ(layout.detailPanel.width, 328.0F);
    EXPECT_FLOAT_EQ(layout.projectList.height, 716.0F);
    EXPECT_FLOAT_EQ(layout.detailPanel.height, 716.0F);
    EXPECT_FLOAT_EQ(layout.statusBar.y - (layout.projectList.y + layout.projectList.height), 20.0F);
}

TEST(ProjectManagerVisualPreviewLayout, RejectsCanvasThatCannotPreserveInspector) {
    auto result = duct::editor::ResolveProjectManagerVisualPreviewLayout(759.0F, 916.0F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerVisualPreviewLayout, KeepsStatusAnchoredWhenHeightGrows) {
    auto result = duct::editor::ResolveProjectManagerVisualPreviewLayout(1360.0F, 1000.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.statusBar.y + layout.statusBar.height, 1000.0F);
    EXPECT_FLOAT_EQ(layout.projectList.height, 800.0F);
}

TEST(ProjectManagerVisualPreviewLayout, UsesProductFacingStatusCopy) {
    using namespace duct::editor;
    constexpr std::array statuses{
        kProjectManagerVisualStatusEngine,
        kProjectManagerVisualStatusCount,
        kProjectManagerVisualStatusScan,
        kProjectManagerVisualStatusUpdate,
    };

    EXPECT_EQ(kProjectManagerVisualStatusEngine, "Duct Engine 0.1.0-dev");
    EXPECT_EQ(kProjectManagerVisualStatusCount, "4 projects indexed");
    EXPECT_EQ(kProjectManagerVisualStatusScan, "Last scan: 14:32");
    EXPECT_EQ(kProjectManagerVisualStatusUpdate, "Check for Updates");
    for (const std::string_view status : statuses) {
        EXPECT_EQ(status.find("fake"), std::string_view::npos);
        EXPECT_EQ(status.find("preview"), std::string_view::npos);
    }
}

TEST(ProjectManagerVisualPreviewLayout, AlignsDetailActionsToOneIconAndTextColumn) {
    auto result = duct::editor::ResolveProjectManagerVisualActionContentLayout(288.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_FLOAT_EQ(result.Unwrap().iconX, 80.64F);
    EXPECT_FLOAT_EQ(result.Unwrap().textX, 110.64F);
}

TEST(ProjectManagerVisualPreviewLayout, CentersIconAndTextGroupInsideNavigationAction) {
    auto result =
        duct::editor::ResolveProjectManagerVisualCenteredContentLayout(142.0F, 20.0F, 10.0F, 56.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_FLOAT_EQ(result.Unwrap().iconX, 28.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().textX, 58.0F);
}

TEST(ProjectManagerVisualPreviewLayout, CentersButtonIconAndTextOnOneVerticalAxis) {
    auto result =
        duct::editor::ResolveProjectManagerVisualButtonVerticalLayout(48.0F, 20.0F, 16.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.iconY, 14.0F);
    EXPECT_FLOAT_EQ(layout.textY, 16.0F);
    EXPECT_FLOAT_EQ(layout.iconY + 10.0F, layout.textY + 8.0F);
}
