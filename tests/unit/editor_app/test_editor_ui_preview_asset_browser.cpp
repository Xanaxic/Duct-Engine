#include "editor-app/app/preview/editor_ui_preview_asset_browser.h"

#include <gtest/gtest.h>

namespace duct::editor {
namespace {

TEST(EditorUiPreviewAssetBrowser, NavigationHistoryTruncatesForwardBranch) {
    EditorUiPreviewAssetBrowserState state;

    NavigateEditorUiPreviewAssetFolder(state, 5);
    NavigateEditorUiPreviewAssetFolder(state, 6);
    NavigateEditorUiPreviewAssetBack(state);
    ASSERT_TRUE(CanNavigateEditorUiPreviewAssetForward(state));

    NavigateEditorUiPreviewAssetFolder(state, 7);

    EXPECT_EQ(state.folder, 7U);
    EXPECT_FALSE(CanNavigateEditorUiPreviewAssetForward(state));
    NavigateEditorUiPreviewAssetBack(state);
    EXPECT_EQ(state.folder, 5U);
}

TEST(EditorUiPreviewAssetBrowser, GridScrollbarReservesLayoutWidthOnlyWhenNeeded) {
    const auto fitting = ComputeEditorUiPreviewAssetContentLayout(
        1400.0F, 260.0F, 12, EditorUiPreviewAssetViewMode::Grid, 1);
    const auto overflowing = ComputeEditorUiPreviewAssetContentLayout(
        520.0F, 120.0F, 12, EditorUiPreviewAssetViewMode::Grid, 2);

    EXPECT_FALSE(fitting.scrollbarVisible);
    EXPECT_FLOAT_EQ(fitting.contentWidth, 1400.0F);
    EXPECT_TRUE(overflowing.scrollbarVisible);
    EXPECT_FLOAT_EQ(overflowing.contentWidth, 509.0F);
    EXPECT_GT(overflowing.maxScroll, 0.0F);
}

TEST(EditorUiPreviewAssetBrowser, ListScrollbarReservesARealGutter) {
    const auto layout = ComputeEditorUiPreviewAssetContentLayout(
        600.0F, 120.0F, 12, EditorUiPreviewAssetViewMode::List, 1);

    EXPECT_TRUE(layout.scrollbarVisible);
    EXPECT_FLOAT_EQ(layout.contentWidth, 589.0F);
    EXPECT_FLOAT_EQ(layout.itemWidth, 589.0F);
    EXPECT_FLOAT_EQ(layout.contentHeight, 288.0F);
}

} // namespace
} // namespace duct::editor
