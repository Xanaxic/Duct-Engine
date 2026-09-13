#include "engine/ui/editor_surfaces/project_manager_surface_layout.h"

#include <gtest/gtest.h>

TEST(ProjectManagerSurfaceLayout, ResolvesReferenceBaseline) {
    auto result = duct::editor::project_manager::ResolveSurfaceLayout(1360.0F, 916.0F);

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

TEST(ProjectManagerSurfaceLayout, RejectsCanvasThatCannotPreserveInspector) {
    auto result = duct::editor::project_manager::ResolveSurfaceLayout(759.0F, 916.0F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurfaceLayout, RejectsSurfaceBelowMinimumHeight) {
    auto result = duct::editor::project_manager::ResolveSurfaceLayout(760.0F, 559.0F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurfaceLayout, ClassifiesResponsiveBreakpointsWithoutGaps) {
    using duct::editor::project_manager::ResponsiveClass;
    const auto narrow = duct::editor::project_manager::ResolveSurfaceLayout(899.0F, 916.0F);
    const auto compact = duct::editor::project_manager::ResolveSurfaceLayout(900.0F, 916.0F);
    const auto compactMax = duct::editor::project_manager::ResolveSurfaceLayout(1159.0F, 916.0F);
    const auto wide = duct::editor::project_manager::ResolveSurfaceLayout(1160.0F, 916.0F);

    ASSERT_TRUE(narrow.IsOk());
    ASSERT_TRUE(compact.IsOk());
    ASSERT_TRUE(compactMax.IsOk());
    ASSERT_TRUE(wide.IsOk());
    EXPECT_EQ(narrow.Unwrap().responsiveClass,
              duct::editor::project_manager::ResponsiveClass::Narrow);
    EXPECT_TRUE(narrow.Unwrap().detailIsDrawer);
    EXPECT_FLOAT_EQ(narrow.Unwrap().detailPanel.width, 320.0F);
    EXPECT_EQ(compact.Unwrap().responsiveClass,
              duct::editor::project_manager::ResponsiveClass::Compact);
    EXPECT_EQ(compactMax.Unwrap().responsiveClass,
              duct::editor::project_manager::ResponsiveClass::Compact);
    EXPECT_EQ(wide.Unwrap().responsiveClass, duct::editor::project_manager::ResponsiveClass::Wide);
    EXPECT_FALSE(wide.Unwrap().detailIsDrawer);
}

TEST(ProjectManagerSurfaceLayout, CompactUsesTwoRowToolbarAndReducedCards) {
    auto result = duct::editor::project_manager::ResolveSurfaceLayout(1000.0F, 916.0F);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FLOAT_EQ(result.Unwrap().toolbar.height, 124.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().detailPanel.width, 300.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().thumbnailSize, 80.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().projectRowHeight, 112.0F);
    EXPECT_FALSE(result.Unwrap().showLowPriorityMeta);
}

TEST(ProjectManagerSurfaceLayout, KeepsStatusAnchoredWhenHeightGrows) {
    auto result = duct::editor::project_manager::ResolveSurfaceLayout(1360.0F, 1000.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.statusBar.y + layout.statusBar.height, 1000.0F);
    EXPECT_FLOAT_EQ(layout.projectList.height, 800.0F);
}

TEST(ProjectManagerSurfaceLayout, PlacesWideTemplateSearchAgainstRightMargin) {
    using duct::editor::project_manager::ResponsiveClass;
    auto result = duct::editor::project_manager::ResolveTemplateToolbarLayout(
        1360.0F, duct::editor::project_manager::ResponsiveClass::Wide);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FLOAT_EQ(result.Unwrap().search.x, 1002.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().search.width, 334.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().search.x + result.Unwrap().search.width, 1336.0F);
    EXPECT_LT(result.Unwrap().customFilter.x + result.Unwrap().customFilter.width,
              result.Unwrap().search.x);
}

TEST(ProjectManagerSurfaceLayout, MovesTemplateSearchToFullSecondRowWhenNarrow) {
    using duct::editor::project_manager::ResponsiveClass;
    auto result = duct::editor::project_manager::ResolveTemplateToolbarLayout(
        760.0F, duct::editor::project_manager::ResponsiveClass::Narrow);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FLOAT_EQ(result.Unwrap().search.x, 16.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().search.y, 70.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().search.width, 728.0F);
}

TEST(ProjectManagerSurfaceLayout, RejectsToolbarBelowMinimumWidth) {
    auto result = duct::editor::project_manager::ResolveTemplateToolbarLayout(
        759.0F, duct::editor::project_manager::ResponsiveClass::Wide);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurfaceLayout, CompactTemplateSearchKeepsSecondRowGeometry) {
    using duct::editor::project_manager::ResponsiveClass;
    auto result = duct::editor::project_manager::ResolveTemplateToolbarLayout(
        1000.0F, duct::editor::project_manager::ResponsiveClass::Compact);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FLOAT_EQ(result.Unwrap().search.width, 320.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().search.y, 70.0F);
}

TEST(ProjectManagerSurfaceLayout, CentersSettingsModalAtPreferredSize) {
    auto result = duct::editor::project_manager::ResolveSettingsModalLayout(1360.0F, 916.0F);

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

TEST(ProjectManagerSurfaceLayout, KeepsSettingsModalInsideMinimumCanvas) {
    auto result = duct::editor::project_manager::ResolveSettingsModalLayout(760.0F, 560.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.modal.x, 60.0F);
    EXPECT_FLOAT_EQ(layout.modal.y, 16.0F);
    EXPECT_FLOAT_EQ(layout.modal.width, 640.0F);
    EXPECT_FLOAT_EQ(layout.modal.height, 528.0F);
    EXPECT_FLOAT_EQ(layout.content.height, 406.0F);
    EXPECT_FLOAT_EQ(layout.footer.y + layout.footer.height, 544.0F);
}

TEST(ProjectManagerSurfaceLayout, RejectsSettingsModalCanvasBelowProductMinimum) {
    auto result = duct::editor::project_manager::ResolveSettingsModalLayout(759.0F, 560.0F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurfaceLayout, CentersNewProjectModalAtPreferredSize) {
    auto result = duct::editor::project_manager::ResolveNewProjectModalLayout(1360.0F, 916.0F);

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

TEST(ProjectManagerSurfaceLayout, KeepsNewProjectModalInsideMinimumCanvas) {
    auto result = duct::editor::project_manager::ResolveNewProjectModalLayout(760.0F, 560.0F);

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

TEST(ProjectManagerSurfaceLayout, NewProjectModalRegionsAreContinuous) {
    auto result = duct::editor::project_manager::ResolveNewProjectModalLayout(1360.0F, 916.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.header.y + layout.header.height, layout.content.y);
    EXPECT_FLOAT_EQ(layout.content.y + layout.content.height, layout.footer.y);
    EXPECT_FLOAT_EQ(layout.footer.y + layout.footer.height, layout.modal.y + layout.modal.height);
}

TEST(ProjectManagerSurfaceLayout, RejectsNewProjectModalCanvasBelowProductMinimum) {
    auto result = duct::editor::project_manager::ResolveNewProjectModalLayout(759.0F, 560.0F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurfaceLayout, RejectsNewProjectFloatPrecisionColumnCollapse) {
    constexpr float kTwoToThirtyFour = 17179869184.0F;
    auto result = duct::editor::project_manager::ResolveNewProjectModalLayout(
        kTwoToThirtyFour, 560.0F, kTwoToThirtyFour);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(result.GetError().Subsystem(), duct::ErrorSubsystem::Editor);
    EXPECT_EQ(result.GetError().Message(),
              "ProjectManager new project modal cannot preserve its content columns");
}

TEST(ProjectManagerSurfaceLayout, CentersSaveTemplateModalAtPreferredSize) {
    auto result = duct::editor::project_manager::ResolveSaveTemplateModalLayout(1360.0F, 916.0F);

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

TEST(ProjectManagerSurfaceLayout, KeepsSaveTemplateModalInsideMinimumCanvas) {
    auto result = duct::editor::project_manager::ResolveSaveTemplateModalLayout(760.0F, 560.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.modal.x, 20.0F);
    EXPECT_FLOAT_EQ(layout.modal.y, 16.0F);
    EXPECT_FLOAT_EQ(layout.modal.width, 720.0F);
    EXPECT_FLOAT_EQ(layout.modal.height, 528.0F);
    EXPECT_FLOAT_EQ(layout.content.height, 406.0F);
    EXPECT_FLOAT_EQ(layout.footer.y + layout.footer.height, 544.0F);
}

TEST(ProjectManagerSurfaceLayout, SaveTemplateModalRegionsAreContinuous) {
    auto result = duct::editor::project_manager::ResolveSaveTemplateModalLayout(1360.0F, 916.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.header.y + layout.header.height, layout.content.y);
    EXPECT_FLOAT_EQ(layout.content.y + layout.content.height, layout.footer.y);
    EXPECT_FLOAT_EQ(layout.footer.y + layout.footer.height, layout.modal.y + layout.modal.height);
}

TEST(ProjectManagerSurfaceLayout, RejectsSaveTemplateModalCanvasBelowProductMinimum) {
    auto result = duct::editor::project_manager::ResolveSaveTemplateModalLayout(759.0F, 560.0F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurfaceLayout, CentersConfirmationModalAtPreferredSize) {
    auto result = duct::editor::project_manager::ResolveConfirmationModalLayout(1360.0F, 916.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.modal.x, 440.0F);
    EXPECT_FLOAT_EQ(layout.modal.y, 343.0F);
    EXPECT_FLOAT_EQ(layout.modal.width, 480.0F);
    EXPECT_FLOAT_EQ(layout.modal.height, 230.0F);
    EXPECT_FLOAT_EQ(layout.content.height, 108.0F);
}

TEST(ProjectManagerSurfaceLayout, KeepsConfirmationModalInsideMinimumCanvas) {
    auto result = duct::editor::project_manager::ResolveConfirmationModalLayout(760.0F, 560.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.modal.x, 140.0F);
    EXPECT_FLOAT_EQ(layout.modal.y, 165.0F);
    EXPECT_FLOAT_EQ(layout.footer.y + layout.footer.height, 395.0F);
}

TEST(ProjectManagerSurfaceLayout, ExpandsConfirmationModalForMeasuredSummary) {
    auto result =
        duct::editor::project_manager::ResolveConfirmationModalLayout(1360.0F, 916.0F, 620.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.modal.x, 370.0F);
    EXPECT_FLOAT_EQ(layout.modal.width, 620.0F);
    EXPECT_FLOAT_EQ(layout.content.width, 620.0F);
}

TEST(ProjectManagerSurfaceLayout, ConstrainsMeasuredConfirmationWidthToCanvas) {
    auto result =
        duct::editor::project_manager::ResolveConfirmationModalLayout(760.0F, 560.0F, 900.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.modal.x, 16.0F);
    EXPECT_FLOAT_EQ(layout.modal.width, 728.0F);
}

TEST(ProjectManagerSurfaceLayout, ConfirmationModalRegionsAreContinuous) {
    auto result = duct::editor::project_manager::ResolveConfirmationModalLayout(1360.0F, 916.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.header.y + layout.header.height, layout.content.y);
    EXPECT_FLOAT_EQ(layout.content.y + layout.content.height, layout.footer.y);
}

TEST(ProjectManagerSurfaceLayout, RejectsConfirmationModalCanvasBelowProductMinimum) {
    auto result = duct::editor::project_manager::ResolveConfirmationModalLayout(759.0F, 560.0F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurfaceLayout, CentersStartupErrorModalAtCompactSize) {
    auto result = duct::editor::project_manager::ResolveFeedbackModalLayout(1360.0F, 916.0F);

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

TEST(ProjectManagerSurfaceLayout, KeepsStartupErrorModalInsideMinimumCanvas) {
    auto result = duct::editor::project_manager::ResolveFeedbackModalLayout(760.0F, 560.0F);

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

TEST(ProjectManagerSurfaceLayout, RejectsStartupErrorModalCanvasBelowProductMinimum) {
    auto result = duct::editor::project_manager::ResolveFeedbackModalLayout(759.0F, 560.0F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurfaceLayout, ExpandsNewProjectRightColumnForMeasuredContent) {
    auto result =
        duct::editor::project_manager::ResolveNewProjectModalLayout(1360.0F, 916.0F, 380.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.modal.width, 856.0F);
    EXPECT_FLOAT_EQ(layout.leftColumn.width, 408.0F);
    EXPECT_FLOAT_EQ(layout.rightColumn.width, 380.0F);
}

TEST(ProjectManagerSurfaceLayout, ConstrainsMeasuredNewProjectColumnsAtMinimumCanvas) {
    auto result =
        duct::editor::project_manager::ResolveNewProjectModalLayout(760.0F, 560.0F, 380.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.modal.width, 728.0F);
    EXPECT_FLOAT_EQ(layout.leftColumn.width, 320.0F);
    EXPECT_FLOAT_EQ(layout.rightColumn.width, 340.0F);
}

TEST(ProjectManagerSurfaceLayout, TextButtonWidthPreservesDpiScaledLabelPadding) {
    auto result = duct::editor::project_manager::ResolveTextButtonWidth(184.0F, 176.0F, 12.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FLOAT_EQ(result.Unwrap(), 200.0F);
}

TEST(ProjectManagerSurfaceLayout, TextButtonWidthKeepsDeclaredMinimum) {
    auto result = duct::editor::project_manager::ResolveTextButtonWidth(184.0F, 120.0F, 12.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FLOAT_EQ(result.Unwrap(), 184.0F);
}

TEST(ProjectManagerSurfaceLayout, BuiltInTemplateActionsDoNotExposeDelete) {
    auto result =
        duct::editor::project_manager::ResolveTemplateDetailActionsLayout(328.0F, 716.0F, false);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FALSE(layout.showDelete);
    EXPECT_FLOAT_EQ(layout.create.height, 48.0F);
    EXPECT_FLOAT_EQ(layout.openFolder.y - (layout.create.y + layout.create.height), 10.0F);
    EXPECT_FLOAT_EQ(layout.deleteTemplate.width, 0.0F);
}

TEST(ProjectManagerSurfaceLayout, CustomTemplateActionsKeepDangerSectionInsidePanel) {
    auto result =
        duct::editor::project_manager::ResolveTemplateDetailActionsLayout(328.0F, 716.0F, true);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_TRUE(layout.showDelete);
    EXPECT_FLOAT_EQ(layout.create.height, 48.0F);
    EXPECT_FLOAT_EQ(layout.deleteTemplate.y - (layout.openFolder.y + layout.openFolder.height),
                    10.0F);
    EXPECT_LE(layout.deleteTemplate.y + layout.deleteTemplate.height, 716.0F);
    EXPECT_LT(layout.compatibleEngineY, layout.create.y);
}

TEST(ProjectManagerSurfaceLayout, CompactCustomTemplateActionsRemainSeparated) {
    auto result =
        duct::editor::project_manager::ResolveTemplateDetailActionsLayout(320.0F, 312.0F, true);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.create.height, 36.0F);
    EXPECT_FLOAT_EQ(layout.openFolder.y - (layout.create.y + layout.create.height), 6.0F);
    EXPECT_FLOAT_EQ(layout.deleteTemplate.y - (layout.openFolder.y + layout.openFolder.height),
                    6.0F);
    EXPECT_LE(layout.deleteTemplate.y + layout.deleteTemplate.height, 312.0F);
}

TEST(ProjectManagerSurfaceLayout, KeepsTemplatePreviewsAtSixteenByNine) {
    auto card = duct::editor::project_manager::ResolveTemplatePreviewHeight(320.0F);
    auto detail = duct::editor::project_manager::ResolveTemplatePreviewHeight(480.0F);

    ASSERT_TRUE(card.IsOk()) << card.GetError().Message();
    ASSERT_TRUE(detail.IsOk()) << detail.GetError().Message();
    EXPECT_FLOAT_EQ(card.Unwrap(), 180.0F);
    EXPECT_FLOAT_EQ(detail.Unwrap(), 270.0F);
}

TEST(ProjectManagerSurfaceLayout, RejectsInvalidTemplatePreviewWidth) {
    auto result = duct::editor::project_manager::ResolveTemplatePreviewHeight(0.0F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurfaceLayout, KeepsThreeTemplateColumnsAtRestoredWideWidth) {
    auto result = duct::editor::project_manager::ResolveTemplateColumnCount(
        960.0F, duct::editor::project_manager::ResponsiveClass::Wide);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap(), 3);
}

TEST(ProjectManagerSurfaceLayout, AddsTemplateColumnsInsteadOfStretchingCardsAtWideWidths) {
    auto fullHd = duct::editor::project_manager::ResolveTemplateColumnCount(
        1700.0F, duct::editor::project_manager::ResponsiveClass::Wide);
    auto larger = duct::editor::project_manager::ResolveTemplateColumnCount(
        2120.0F, duct::editor::project_manager::ResponsiveClass::Wide);

    ASSERT_TRUE(fullHd.IsOk()) << fullHd.GetError().Message();
    ASSERT_TRUE(larger.IsOk()) << larger.GetError().Message();
    EXPECT_EQ(fullHd.Unwrap(), 5);
    EXPECT_EQ(larger.Unwrap(), 6);
}

TEST(ProjectManagerSurfaceLayout, KeepsCompactTemplateGridAtTwoColumns) {
    auto result = duct::editor::project_manager::ResolveTemplateColumnCount(
        900.0F, duct::editor::project_manager::ResponsiveClass::Compact);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap(), 2);
}

TEST(ProjectManagerSurfaceLayout, RejectsInvalidTemplateGridWidth) {
    auto result = duct::editor::project_manager::ResolveTemplateColumnCount(
        0.0F, duct::editor::project_manager::ResponsiveClass::Wide);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurfaceLayout, CentersIconAndTextGroupInsideNavigationAction) {
    auto result =
        duct::editor::project_manager::ResolveCenteredContentLayout(142.0F, 20.0F, 10.0F, 56.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FLOAT_EQ(result.Unwrap().iconX, 28.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().textX, 58.0F);
}

TEST(ProjectManagerSurfaceLayout, CentersButtonIconAndTextOnOneVerticalAxis) {
    auto result = duct::editor::project_manager::ResolveButtonVerticalLayout(48.0F, 20.0F, 16.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.iconY, 14.0F);
    EXPECT_FLOAT_EQ(layout.textY, 16.0F);
    EXPECT_FLOAT_EQ(layout.iconY + 10.0F, layout.textY + 8.0F);
}
