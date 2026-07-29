#include "editor-app/app/preview/editor_ui_preview_layout.h"
#include "editor-app/app/preview/editor_ui_preview_scale.h"

#include <gtest/gtest.h>

namespace duct::editor {
namespace {

TEST(EditorUiPreviewScale, AutoKeepsFullHdAtAuthoredScale) {
    auto scale = ResolveEditorUiPreviewScale(EditorUiPreviewScaleMode::Auto, 1.0F, 1080);

    ASSERT_TRUE(scale.IsOk());
    EXPECT_FLOAT_EQ(scale.Unwrap().effectiveScale, 1.0F);
    EXPECT_FLOAT_EQ(scale.Unwrap().logicalScale, 1.0F);
}

TEST(EditorUiPreviewScale, AutoRaisesUnscaledQhdToOneHundredTwentyFivePercent) {
    auto scale = ResolveEditorUiPreviewScale(EditorUiPreviewScaleMode::Auto, 1.0F, 1440);

    ASSERT_TRUE(scale.IsOk());
    EXPECT_FLOAT_EQ(scale.Unwrap().effectiveScale, 1.25F);
    EXPECT_FLOAT_EQ(scale.Unwrap().logicalScale, 1.25F);
}

TEST(EditorUiPreviewScale, AutoDoesNotDoubleApplyExistingSystemScale) {
    auto scale = ResolveEditorUiPreviewScale(EditorUiPreviewScaleMode::Auto, 1.25F, 1440);

    ASSERT_TRUE(scale.IsOk());
    EXPECT_FLOAT_EQ(scale.Unwrap().effectiveScale, 1.25F);
    EXPECT_FLOAT_EQ(scale.Unwrap().logicalScale, 1.0F);
}

TEST(EditorUiPreviewScale, ManualModesSelectStableLogicalMultipliers) {
    auto oneHundred = ResolveEditorUiPreviewScale(EditorUiPreviewScaleMode::Percent100, 1.0F, 1440);
    auto oneHundredTwentyFive =
        ResolveEditorUiPreviewScale(EditorUiPreviewScaleMode::Percent125, 1.0F, 1080);
    auto oneHundredFifty =
        ResolveEditorUiPreviewScale(EditorUiPreviewScaleMode::Percent150, 1.0F, 1080);

    ASSERT_TRUE(oneHundred.IsOk());
    ASSERT_TRUE(oneHundredTwentyFive.IsOk());
    ASSERT_TRUE(oneHundredFifty.IsOk());
    EXPECT_FLOAT_EQ(oneHundred.Unwrap().logicalScale, 1.0F);
    EXPECT_FLOAT_EQ(oneHundredTwentyFive.Unwrap().logicalScale, 1.25F);
    EXPECT_FLOAT_EQ(oneHundredFifty.Unwrap().logicalScale, 1.5F);
}

TEST(EditorUiPreviewScale, RejectsInvalidScaleInputs) {
    auto invalidSystemScale =
        ResolveEditorUiPreviewScale(EditorUiPreviewScaleMode::Auto, 0.0F, 1440);
    auto invalidFramebuffer = ResolveEditorUiPreviewScale(EditorUiPreviewScaleMode::Auto, 1.0F, 0);

    EXPECT_TRUE(invalidSystemScale.IsErr());
    EXPECT_TRUE(invalidFramebuffer.IsErr());
}

TEST(EditorUiPreviewScale, AuthoredMetricsRemainExactAtOneHundredPercent) {
    const EditorUiPreviewMetrics authored{};

    auto scaled = ScaleEditorUiPreviewMetrics(authored, 1.0F);

    ASSERT_TRUE(scaled.IsOk());
    EXPECT_FLOAT_EQ(scaled.Unwrap().titleBarHeight, 44.0F);
    EXPECT_FLOAT_EQ(scaled.Unwrap().contextToolbarTopGap, 1.0F);
    EXPECT_FLOAT_EQ(scaled.Unwrap().workspaceGap, 4.0F);
    EXPECT_FLOAT_EQ(scaled.Unwrap().contextToolbarBottomGap, 2.0F);
    EXPECT_FLOAT_EQ(scaled.Unwrap().contextDeckWidth, 226.0F);
    EXPECT_FLOAT_EQ(scaled.Unwrap().rightPanelWidth, 334.0F);
    EXPECT_FLOAT_EQ(scaled.Unwrap().scenePanelRatio, 0.32F);
}

TEST(EditorUiPreviewScale, FixedMetricsScaleWithoutChangingPanelRatio) {
    const EditorUiPreviewMetrics authored{};

    auto scaled = ScaleEditorUiPreviewMetrics(authored, 1.25F);

    ASSERT_TRUE(scaled.IsOk());
    EXPECT_FLOAT_EQ(scaled.Unwrap().titleBarHeight, 55.0F);
    EXPECT_FLOAT_EQ(scaled.Unwrap().contextToolbarTopGap, 1.25F);
    EXPECT_FLOAT_EQ(scaled.Unwrap().workspaceGap, 5.0F);
    EXPECT_FLOAT_EQ(scaled.Unwrap().contextToolbarBottomGap, 2.5F);
    EXPECT_FLOAT_EQ(scaled.Unwrap().contextDeckWidth, 282.5F);
    EXPECT_FLOAT_EQ(scaled.Unwrap().rightPanelWidth, 417.5F);
    EXPECT_FLOAT_EQ(scaled.Unwrap().scenePanelRatio, 0.32F);
}

TEST(EditorUiPreviewScale, WorkspacePanelsUseDedicatedChromeStackGapsAndFourPixelGutters) {
    auto layoutResult = BuildEditorUiPreviewLayout(1920.0F, 1080.0F);

    ASSERT_TRUE(layoutResult.IsOk());
    const auto& layout = layoutResult.Unwrap();
    EXPECT_FLOAT_EQ(layout.contextToolbar.x, 4.0F);
    EXPECT_FLOAT_EQ(layout.contextToolbar.y, 79.0F);
    EXPECT_FLOAT_EQ(layout.contextToolbar.width, 1912.0F);
    EXPECT_FLOAT_EQ(layout.toolRail.x, 4.0F);
    EXPECT_FLOAT_EQ(layout.toolRail.y, 112.0F);
    EXPECT_FLOAT_EQ(
        layout.contextToolbar.y - (layout.globalToolbar.y + layout.globalToolbar.height), 1.0F);
    EXPECT_FLOAT_EQ(layout.toolRail.y - (layout.contextToolbar.y + layout.contextToolbar.height),
                    2.0F);
    EXPECT_FLOAT_EQ(layout.contextDeck.x - (layout.toolRail.x + layout.toolRail.width), 4.0F);
    EXPECT_FLOAT_EQ(layout.viewport.x - (layout.contextDeck.x + layout.contextDeck.width), 4.0F);
    EXPECT_FLOAT_EQ(layout.scenePanel.x - (layout.viewport.x + layout.viewport.width), 4.0F);
    EXPECT_FLOAT_EQ(layout.workTray.y - (layout.viewport.y + layout.viewport.height), 4.0F);
    EXPECT_FLOAT_EQ(layout.workTray.x, layout.viewport.x);
    EXPECT_FLOAT_EQ(layout.workTray.width, layout.viewport.width);
    EXPECT_FLOAT_EQ(layout.contextDeck.y + layout.contextDeck.height, layout.statusBar.y - 4.0F);
    EXPECT_FLOAT_EQ(layout.contextInspector.y - (layout.scenePanel.y + layout.scenePanel.height),
                    4.0F);
    EXPECT_FLOAT_EQ(layout.statusBar.y - (layout.workTray.y + layout.workTray.height), 4.0F);
    EXPECT_FLOAT_EQ(layout.scenePanel.x + layout.scenePanel.width, 1916.0F);
    EXPECT_FLOAT_EQ(layout.contextInspector.y,
                    layout.rightPanelSplitter.y + layout.rightPanelSplitter.height);
}

TEST(EditorUiPreviewScale, CoordinateSpaceScalesGeometryAsOneUnit) {
    auto coordinateSpace = EditorUiPreviewCoordinateSpace::Create(1.25F);

    ASSERT_TRUE(coordinateSpace.IsOk());
    const auto& space = coordinateSpace.Unwrap();
    const auto point = space.ToOutput(EditorUiPreviewPoint{.x = 17.0F, .y = 29.0F});
    const auto rect = space.ToOutput(
        EditorUiPreviewRect{.x = 31.0F, .y = 92.0F, .width = 226.0F, .height = 25.0F});

    EXPECT_FLOAT_EQ(point.x, 21.25F);
    EXPECT_FLOAT_EQ(point.y, 36.25F);
    EXPECT_FLOAT_EQ(rect.x, 38.75F);
    EXPECT_FLOAT_EQ(rect.y, 115.0F);
    EXPECT_FLOAT_EQ(rect.width, 282.5F);
    EXPECT_FLOAT_EQ(rect.height, 31.25F);
    EXPECT_FLOAT_EQ(space.ToOutput(1.5F), 1.875F);
}

TEST(EditorUiPreviewScale, AuthoredCanvasTransformsToTheScaledWorkspaceLayout) {
    constexpr float kScale = 1.25F;
    auto coordinateSpace = EditorUiPreviewCoordinateSpace::Create(kScale);
    auto authoredLayout = BuildEditorUiPreviewLayout(2560.0F / kScale, 1440.0F / kScale);
    auto scaledMetrics = ScaleEditorUiPreviewMetrics(EditorUiPreviewMetrics{}, kScale);

    ASSERT_TRUE(coordinateSpace.IsOk());
    ASSERT_TRUE(authoredLayout.IsOk());
    ASSERT_TRUE(scaledMetrics.IsOk());
    auto outputLayout = BuildEditorUiPreviewLayout(2560.0F, 1440.0F, scaledMetrics.Unwrap());
    ASSERT_TRUE(outputLayout.IsOk());

    const auto transformedDeck =
        coordinateSpace.Unwrap().ToOutput(authoredLayout.Unwrap().contextDeck);
    const auto transformedTray =
        coordinateSpace.Unwrap().ToOutput(authoredLayout.Unwrap().workTray);
    EXPECT_FLOAT_EQ(transformedDeck.x, outputLayout.Unwrap().contextDeck.x);
    EXPECT_FLOAT_EQ(transformedDeck.y, outputLayout.Unwrap().contextDeck.y);
    EXPECT_FLOAT_EQ(transformedDeck.width, outputLayout.Unwrap().contextDeck.width);
    EXPECT_FLOAT_EQ(transformedDeck.height, outputLayout.Unwrap().contextDeck.height);
    EXPECT_FLOAT_EQ(transformedTray.x, outputLayout.Unwrap().workTray.x);
    EXPECT_FLOAT_EQ(transformedTray.y, outputLayout.Unwrap().workTray.y);
    EXPECT_FLOAT_EQ(transformedTray.width, outputLayout.Unwrap().workTray.width);
    EXPECT_FLOAT_EQ(transformedTray.height, outputLayout.Unwrap().workTray.height);
}

} // namespace
} // namespace duct::editor
