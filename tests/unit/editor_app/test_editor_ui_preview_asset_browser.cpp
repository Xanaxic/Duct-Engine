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

} // namespace
} // namespace duct::editor
