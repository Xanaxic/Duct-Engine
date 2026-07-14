#include "engine/ui/editor_surfaces/project_manager_visual_preview_layout.h"

#include <gtest/gtest.h>

TEST(ProjectManagerVisualPreviewLayout, ResolvesReferenceBaseline) {
    auto result = duct::editor::ResolveProjectManagerVisualPreviewLayout(1360.0F, 916.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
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
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerVisualPreviewLayout, ClassifiesResponsiveBreakpointsWithoutGaps) {
    using duct::editor::ui::ProjectManagerResponsiveClass;
    const auto narrow = duct::editor::ResolveProjectManagerVisualPreviewLayout(899.0F, 916.0F);
    const auto compact = duct::editor::ResolveProjectManagerVisualPreviewLayout(900.0F, 916.0F);
    const auto compactMax = duct::editor::ResolveProjectManagerVisualPreviewLayout(1159.0F, 916.0F);
    const auto wide = duct::editor::ResolveProjectManagerVisualPreviewLayout(1160.0F, 916.0F);

    ASSERT_TRUE(narrow.IsOk());
    ASSERT_TRUE(compact.IsOk());
    ASSERT_TRUE(compactMax.IsOk());
    ASSERT_TRUE(wide.IsOk());
    EXPECT_EQ(narrow.Unwrap().responsiveClass, ProjectManagerResponsiveClass::Narrow);
    EXPECT_TRUE(narrow.Unwrap().detailIsDrawer);
    EXPECT_FLOAT_EQ(narrow.Unwrap().detailPanel.width, 320.0F);
    EXPECT_EQ(compact.Unwrap().responsiveClass, ProjectManagerResponsiveClass::Compact);
    EXPECT_EQ(compactMax.Unwrap().responsiveClass, ProjectManagerResponsiveClass::Compact);
    EXPECT_EQ(wide.Unwrap().responsiveClass, ProjectManagerResponsiveClass::Wide);
    EXPECT_FALSE(wide.Unwrap().detailIsDrawer);
}

TEST(ProjectManagerVisualPreviewLayout, CompactUsesTwoRowToolbarAndReducedCards) {
    auto result = duct::editor::ResolveProjectManagerVisualPreviewLayout(1000.0F, 916.0F);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FLOAT_EQ(result.Unwrap().toolbar.height, 124.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().detailPanel.width, 300.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().thumbnailSize, 80.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().projectRowHeight, 112.0F);
    EXPECT_FALSE(result.Unwrap().showLowPriorityMeta);
}

TEST(ProjectManagerVisualPreviewLayout, KeepsStatusAnchoredWhenHeightGrows) {
    auto result = duct::editor::ResolveProjectManagerVisualPreviewLayout(1360.0F, 1000.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.statusBar.y + layout.statusBar.height, 1000.0F);
    EXPECT_FLOAT_EQ(layout.projectList.height, 800.0F);
}

TEST(ProjectManagerVisualPreviewLayout, PlacesWideTemplateSearchAgainstRightMargin) {
    using duct::editor::ui::ProjectManagerResponsiveClass;
    auto result = duct::editor::ResolveProjectManagerTemplateToolbarLayout(
        1360.0F, ProjectManagerResponsiveClass::Wide);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FLOAT_EQ(result.Unwrap().search.x, 1002.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().search.width, 334.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().search.x + result.Unwrap().search.width, 1336.0F);
    EXPECT_LT(result.Unwrap().customFilter.x + result.Unwrap().customFilter.width,
              result.Unwrap().search.x);
}

TEST(ProjectManagerVisualPreviewLayout, MovesTemplateSearchToFullSecondRowWhenNarrow) {
    using duct::editor::ui::ProjectManagerResponsiveClass;
    auto result = duct::editor::ResolveProjectManagerTemplateToolbarLayout(
        760.0F, ProjectManagerResponsiveClass::Narrow);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FLOAT_EQ(result.Unwrap().search.x, 16.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().search.y, 70.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().search.width, 728.0F);
}

TEST(ProjectManagerVisualPreviewLayout, CentersSettingsModalAtPreferredSize) {
    auto result = duct::editor::ResolveProjectManagerSettingsModalLayout(1360.0F, 916.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.modal.x, 360.0F);
    EXPECT_FLOAT_EQ(layout.modal.y, 158.0F);
    EXPECT_FLOAT_EQ(layout.modal.width, 640.0F);
    EXPECT_FLOAT_EQ(layout.modal.height, 600.0F);
    EXPECT_FLOAT_EQ(layout.header.height, 58.0F);
    EXPECT_FLOAT_EQ(layout.content.height, 478.0F);
    EXPECT_FLOAT_EQ(layout.footer.height, 64.0F);
    EXPECT_FLOAT_EQ(layout.controlWidth, 300.0F);
    EXPECT_FLOAT_EQ(layout.rowHeight, 48.0F);
}

TEST(ProjectManagerVisualPreviewLayout, KeepsSettingsModalInsideMinimumCanvas) {
    auto result = duct::editor::ResolveProjectManagerSettingsModalLayout(760.0F, 560.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.modal.x, 60.0F);
    EXPECT_FLOAT_EQ(layout.modal.y, 16.0F);
    EXPECT_FLOAT_EQ(layout.modal.width, 640.0F);
    EXPECT_FLOAT_EQ(layout.modal.height, 528.0F);
    EXPECT_FLOAT_EQ(layout.content.height, 406.0F);
    EXPECT_FLOAT_EQ(layout.footer.y + layout.footer.height, 544.0F);
}

TEST(ProjectManagerVisualPreviewLayout, RejectsSettingsModalCanvasBelowProductMinimum) {
    auto result = duct::editor::ResolveProjectManagerSettingsModalLayout(759.0F, 560.0F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerVisualPreviewLayout, CentersNewProjectModalAtPreferredSize) {
    auto result = duct::editor::ResolveProjectManagerNewProjectModalLayout(1360.0F, 916.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.modal.x, 320.0F);
    EXPECT_FLOAT_EQ(layout.modal.y, 188.0F);
    EXPECT_FLOAT_EQ(layout.modal.width, 720.0F);
    EXPECT_FLOAT_EQ(layout.modal.height, 540.0F);
    EXPECT_FLOAT_EQ(layout.header.height, 58.0F);
    EXPECT_FLOAT_EQ(layout.content.height, 418.0F);
    EXPECT_FLOAT_EQ(layout.footer.height, 64.0F);
    EXPECT_FLOAT_EQ(layout.leftColumn.width, 408.0F);
    EXPECT_FLOAT_EQ(layout.rightColumn.width, 244.0F);
    EXPECT_LT(layout.leftColumn.x + layout.leftColumn.width, layout.dividerX);
    EXPECT_LT(layout.dividerX, layout.rightColumn.x);
}

TEST(ProjectManagerVisualPreviewLayout, KeepsNewProjectModalInsideMinimumCanvas) {
    auto result = duct::editor::ResolveProjectManagerNewProjectModalLayout(760.0F, 560.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.modal.x, 20.0F);
    EXPECT_FLOAT_EQ(layout.modal.y, 16.0F);
    EXPECT_FLOAT_EQ(layout.modal.width, 720.0F);
    EXPECT_FLOAT_EQ(layout.modal.height, 528.0F);
    EXPECT_FLOAT_EQ(layout.content.height, 406.0F);
    EXPECT_FLOAT_EQ(layout.footer.y + layout.footer.height, 544.0F);
    EXPECT_FLOAT_EQ(layout.leftColumn.x + layout.leftColumn.width + 28.0F, layout.rightColumn.x);
}

TEST(ProjectManagerVisualPreviewLayout, NewProjectModalRegionsAreContinuous) {
    auto result = duct::editor::ResolveProjectManagerNewProjectModalLayout(1360.0F, 916.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.header.y + layout.header.height, layout.content.y);
    EXPECT_FLOAT_EQ(layout.content.y + layout.content.height, layout.footer.y);
    EXPECT_FLOAT_EQ(layout.footer.y + layout.footer.height, layout.modal.y + layout.modal.height);
}

TEST(ProjectManagerVisualPreviewLayout, RejectsNewProjectModalCanvasBelowProductMinimum) {
    auto result = duct::editor::ResolveProjectManagerNewProjectModalLayout(759.0F, 560.0F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerVisualPreviewLayout, CentersSaveTemplateModalAtPreferredSize) {
    auto result = duct::editor::ResolveProjectManagerSaveTemplateModalLayout(1360.0F, 916.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.modal.x, 320.0F);
    EXPECT_FLOAT_EQ(layout.modal.y, 178.0F);
    EXPECT_FLOAT_EQ(layout.modal.width, 720.0F);
    EXPECT_FLOAT_EQ(layout.modal.height, 560.0F);
    EXPECT_FLOAT_EQ(layout.content.height, 438.0F);
    EXPECT_FLOAT_EQ(layout.leftColumn.width, 408.0F);
    EXPECT_FLOAT_EQ(layout.rightColumn.width, 244.0F);
    EXPECT_LT(layout.leftColumn.x + layout.leftColumn.width, layout.dividerX);
    EXPECT_LT(layout.dividerX, layout.rightColumn.x);
}

TEST(ProjectManagerVisualPreviewLayout, KeepsSaveTemplateModalInsideMinimumCanvas) {
    auto result = duct::editor::ResolveProjectManagerSaveTemplateModalLayout(760.0F, 560.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.modal.x, 20.0F);
    EXPECT_FLOAT_EQ(layout.modal.y, 16.0F);
    EXPECT_FLOAT_EQ(layout.modal.width, 720.0F);
    EXPECT_FLOAT_EQ(layout.modal.height, 528.0F);
    EXPECT_FLOAT_EQ(layout.content.height, 406.0F);
    EXPECT_FLOAT_EQ(layout.footer.y + layout.footer.height, 544.0F);
}

TEST(ProjectManagerVisualPreviewLayout, SaveTemplateModalRegionsAreContinuous) {
    auto result = duct::editor::ResolveProjectManagerSaveTemplateModalLayout(1360.0F, 916.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.header.y + layout.header.height, layout.content.y);
    EXPECT_FLOAT_EQ(layout.content.y + layout.content.height, layout.footer.y);
    EXPECT_FLOAT_EQ(layout.footer.y + layout.footer.height, layout.modal.y + layout.modal.height);
}

TEST(ProjectManagerVisualPreviewLayout, RejectsSaveTemplateModalCanvasBelowProductMinimum) {
    auto result = duct::editor::ResolveProjectManagerSaveTemplateModalLayout(759.0F, 560.0F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerVisualPreviewLayout, CentersConfirmationModalAtPreferredSize) {
    auto result = duct::editor::ResolveProjectManagerConfirmationModalLayout(1360.0F, 916.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.modal.x, 440.0F);
    EXPECT_FLOAT_EQ(layout.modal.y, 343.0F);
    EXPECT_FLOAT_EQ(layout.modal.width, 480.0F);
    EXPECT_FLOAT_EQ(layout.modal.height, 230.0F);
    EXPECT_FLOAT_EQ(layout.content.height, 108.0F);
}

TEST(ProjectManagerVisualPreviewLayout, KeepsConfirmationModalInsideMinimumCanvas) {
    auto result = duct::editor::ResolveProjectManagerConfirmationModalLayout(760.0F, 560.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.modal.x, 140.0F);
    EXPECT_FLOAT_EQ(layout.modal.y, 165.0F);
    EXPECT_FLOAT_EQ(layout.footer.y + layout.footer.height, 395.0F);
}

TEST(ProjectManagerVisualPreviewLayout, ConfirmationModalRegionsAreContinuous) {
    auto result = duct::editor::ResolveProjectManagerConfirmationModalLayout(1360.0F, 916.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.header.y + layout.header.height, layout.content.y);
    EXPECT_FLOAT_EQ(layout.content.y + layout.content.height, layout.footer.y);
}

TEST(ProjectManagerVisualPreviewLayout, RejectsConfirmationModalCanvasBelowProductMinimum) {
    auto result = duct::editor::ResolveProjectManagerConfirmationModalLayout(759.0F, 560.0F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerVisualPreviewLayout, CentersStartupErrorModalAtCompactSize) {
    auto result = duct::editor::ResolveProjectManagerStartupErrorModalLayout(1360.0F, 916.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.modal.x, 400.0F);
    EXPECT_FLOAT_EQ(layout.modal.y, 336.0F);
    EXPECT_FLOAT_EQ(layout.modal.width, 560.0F);
    EXPECT_FLOAT_EQ(layout.modal.height, 244.0F);
    EXPECT_FLOAT_EQ(layout.header.height, 58.0F);
    EXPECT_FLOAT_EQ(layout.content.height, 122.0F);
    EXPECT_FLOAT_EQ(layout.footer.height, 64.0F);
    EXPECT_FLOAT_EQ(layout.summary.x, 420.0F);
    EXPECT_FLOAT_EQ(layout.summary.y, 408.0F);
    EXPECT_FLOAT_EQ(layout.summary.width, 520.0F);
    EXPECT_FLOAT_EQ(layout.summary.height, 24.0F);
    EXPECT_FLOAT_EQ(layout.detail.x, 420.0F);
    EXPECT_FLOAT_EQ(layout.detail.y, 441.0F);
    EXPECT_FLOAT_EQ(layout.detail.width, 520.0F);
    EXPECT_FLOAT_EQ(layout.detail.height, 59.0F);
}

TEST(ProjectManagerVisualPreviewLayout, KeepsStartupErrorModalInsideMinimumCanvas) {
    auto result = duct::editor::ResolveProjectManagerStartupErrorModalLayout(760.0F, 560.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.modal.x, 100.0F);
    EXPECT_FLOAT_EQ(layout.modal.y, 158.0F);
    EXPECT_FLOAT_EQ(layout.header.y + layout.header.height, layout.content.y);
    EXPECT_FLOAT_EQ(layout.content.y + layout.content.height, layout.footer.y);
    EXPECT_FLOAT_EQ(layout.footer.y + layout.footer.height, layout.modal.y + layout.modal.height);
    EXPECT_GE(layout.summary.x, layout.content.x);
    EXPECT_GE(layout.summary.y, layout.content.y);
    EXPECT_LE(layout.detail.x + layout.detail.width, layout.content.x + layout.content.width);
    EXPECT_LE(layout.detail.y + layout.detail.height, layout.content.y + layout.content.height);
}

TEST(ProjectManagerVisualPreviewLayout, RejectsStartupErrorModalCanvasBelowProductMinimum) {
    auto result = duct::editor::ResolveProjectManagerStartupErrorModalLayout(759.0F, 560.0F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerVisualPreviewLayout, BuiltInTemplateActionsDoNotExposeDelete) {
    auto result =
        duct::editor::ResolveProjectManagerTemplateDetailActionsLayout(328.0F, 716.0F, false);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FALSE(layout.showDelete);
    EXPECT_FLOAT_EQ(layout.create.height, 48.0F);
    EXPECT_FLOAT_EQ(layout.openFolder.y - (layout.create.y + layout.create.height), 10.0F);
    EXPECT_FLOAT_EQ(layout.deleteTemplate.width, 0.0F);
}

TEST(ProjectManagerVisualPreviewLayout, CustomTemplateActionsKeepDangerSectionInsidePanel) {
    auto result =
        duct::editor::ResolveProjectManagerTemplateDetailActionsLayout(328.0F, 716.0F, true);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_TRUE(layout.showDelete);
    EXPECT_FLOAT_EQ(layout.create.height, 48.0F);
    EXPECT_FLOAT_EQ(layout.deleteTemplate.y - (layout.openFolder.y + layout.openFolder.height),
                    10.0F);
    EXPECT_LE(layout.deleteTemplate.y + layout.deleteTemplate.height, 716.0F);
    EXPECT_LT(layout.compatibleEngineY, layout.create.y);
}

TEST(ProjectManagerVisualPreviewLayout, CompactCustomTemplateActionsRemainSeparated) {
    auto result =
        duct::editor::ResolveProjectManagerTemplateDetailActionsLayout(320.0F, 312.0F, true);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.create.height, 36.0F);
    EXPECT_FLOAT_EQ(layout.openFolder.y - (layout.create.y + layout.create.height), 6.0F);
    EXPECT_FLOAT_EQ(layout.deleteTemplate.y - (layout.openFolder.y + layout.openFolder.height),
                    6.0F);
    EXPECT_LE(layout.deleteTemplate.y + layout.deleteTemplate.height, 312.0F);
}

TEST(ProjectManagerVisualPreviewLayout, KeepsTemplatePreviewsAtSixteenByNine) {
    auto card = duct::editor::ResolveProjectManagerTemplatePreviewHeight(320.0F);
    auto detail = duct::editor::ResolveProjectManagerTemplatePreviewHeight(480.0F);

    ASSERT_TRUE(card.IsOk()) << card.GetError().Message();
    ASSERT_TRUE(detail.IsOk()) << detail.GetError().Message();
    EXPECT_FLOAT_EQ(card.Unwrap(), 180.0F);
    EXPECT_FLOAT_EQ(detail.Unwrap(), 270.0F);
}

TEST(ProjectManagerVisualPreviewLayout, RejectsInvalidTemplatePreviewWidth) {
    auto result = duct::editor::ResolveProjectManagerTemplatePreviewHeight(0.0F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerVisualPreviewLayout, AlignsDetailActionsToOneIconAndTextColumn) {
    auto result = duct::editor::ResolveProjectManagerVisualActionContentLayout(288.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FLOAT_EQ(result.Unwrap().iconX, 80.64F);
    EXPECT_FLOAT_EQ(result.Unwrap().textX, 110.64F);
}

TEST(ProjectManagerVisualPreviewLayout, CentersIconAndTextGroupInsideNavigationAction) {
    auto result =
        duct::editor::ResolveProjectManagerVisualCenteredContentLayout(142.0F, 20.0F, 10.0F, 56.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FLOAT_EQ(result.Unwrap().iconX, 28.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().textX, 58.0F);
}

TEST(ProjectManagerVisualPreviewLayout, CentersButtonIconAndTextOnOneVerticalAxis) {
    auto result =
        duct::editor::ResolveProjectManagerVisualButtonVerticalLayout(48.0F, 20.0F, 16.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.iconY, 14.0F);
    EXPECT_FLOAT_EQ(layout.textY, 16.0F);
    EXPECT_FLOAT_EQ(layout.iconY + 10.0F, layout.textY + 8.0F);
}
