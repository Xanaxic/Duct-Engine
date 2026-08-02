#include "editor-app/app/preview/editor_ui_preview_asset_browser.h"

#include <gtest/gtest.h>

#include <variant>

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

TEST(EditorUiPreviewAssetBrowser, FrameModelOwnsBorrowedSurfaceStorage) {
    EditorUiPreviewAssetBrowserState state;

    auto frame = BuildEditorUiPreviewAssetBrowserFrameModel(state);

    ASSERT_TRUE(frame.IsOk()) << frame.GetError().Message();
    const auto model = frame.Unwrap().Model(state);
    EXPECT_EQ(model.folders.size(), EditorUiPreviewAssetBrowserState::kFolderCount);
    EXPECT_EQ(model.assets.size(), kEditorUiPreviewAssetCount);
    EXPECT_EQ(model.currentFolderId, "preview.folder.test-chamber");
    EXPECT_TRUE(model.selectedAssetId.ends_with("pr-duct-module-01"));
}

TEST(EditorUiPreviewAssetBrowser, AppliesStableTypedIntentsAndResetsDependentScroll) {
    EditorUiPreviewAssetBrowserState state;
    state.uiState.contentScroll = 48.0F;
    const EditorAssetBrowserResult result{
        .intents =
            {
                EditorNavigateAssetBrowserFolderIntent{
                    .stableId = "preview.folder.meshes",
                },
                EditorSetAssetBrowserFilterIntent{
                    .filter = EditorAssetBrowserFilter::StaticMesh,
                },
                EditorSelectAssetBrowserAssetIntent{
                    .stableId = "preview.asset.sm-column-01",
                },
            },
    };

    auto applied = ApplyEditorUiPreviewAssetBrowserResult(state, result);

    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_EQ(state.folder, 5U);
    EXPECT_EQ(state.filter, EditorAssetBrowserFilter::StaticMesh);
    EXPECT_EQ(state.selectedAsset, 4U);
    EXPECT_FLOAT_EQ(state.uiState.contentScroll, 0.0F);
}

TEST(EditorUiPreviewAssetBrowser, RejectsUnknownIntentWithoutPartialMutation) {
    EditorUiPreviewAssetBrowserState state;
    const auto original = state;
    const EditorAssetBrowserResult result{
        .intents =
            {
                EditorSetAssetBrowserSearchIntent{.search = "changed"},
                EditorNavigateAssetBrowserFolderIntent{.stableId = "missing-folder"},
            },
    };

    const auto applied = ApplyEditorUiPreviewAssetBrowserResult(state, result);

    EXPECT_TRUE(applied.IsErr());
    EXPECT_EQ(state.search, original.search);
    EXPECT_EQ(state.folder, original.folder);
}

} // namespace
} // namespace duct::editor
