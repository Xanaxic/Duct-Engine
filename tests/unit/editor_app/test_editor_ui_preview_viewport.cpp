#include "editor-app/app/preview/editor_ui_preview_viewport.h"

#include <gtest/gtest.h>

namespace {

using namespace duct::editor;

TEST(EditorUiPreviewViewport, MapsSingleAndQuadStateToStableSurfaceIdentity) {
    EditorUiPreviewWorkspaceState state{};
    state.activeViewportCell = 3;

    auto single = BuildEditorUiPreviewSceneViewportModel(state);
    ASSERT_TRUE(single.IsOk());
    EXPECT_EQ(single.Unwrap().layoutMode, EditorSceneViewportLayoutMode::Single);
    EXPECT_EQ(single.Unwrap().activeCellId, "perspective");

    state.viewportQuad = true;
    auto quad = BuildEditorUiPreviewSceneViewportModel(state);
    ASSERT_TRUE(quad.IsOk());
    EXPECT_EQ(quad.Unwrap().layoutMode, EditorSceneViewportLayoutMode::Quad);
    EXPECT_EQ(quad.Unwrap().activeCellId, "side");
}

TEST(EditorUiPreviewViewport, RejectsStateOutsideThePreviewDomain) {
    EditorUiPreviewWorkspaceState state{};
    state.activeViewportCell = 4;
    EXPECT_TRUE(BuildEditorUiPreviewSceneViewportModel(state).IsErr());

    state.activeViewportCell = 0;
    state.transport = static_cast<EditorUiPreviewTransportState>(255);
    EXPECT_TRUE(BuildEditorUiPreviewSceneViewportModel(state).IsErr());
}

TEST(EditorUiPreviewViewport, AppliesLayoutSelectionAndTransportIntents) {
    EditorUiPreviewWorkspaceState state{};
    EditorSceneViewportResult result{};
    result.intents.emplace_back(
        EditorSetSceneViewportLayoutIntent{.mode = EditorSceneViewportLayoutMode::Quad});
    result.intents.emplace_back(EditorSelectSceneViewportCellIntent{.stableId = "front"});
    result.intents.emplace_back(EditorRequestSceneViewportTransportIntent{
        .action = EditorSceneViewportTransportAction::Play});

    ASSERT_TRUE(ApplyEditorUiPreviewSceneViewportResult(state, result).IsOk());
    EXPECT_TRUE(state.viewportQuad);
    EXPECT_EQ(state.activeViewportCell, 2U);
    EXPECT_EQ(state.transport, EditorUiPreviewTransportState::Playing);
}

TEST(EditorUiPreviewViewport, RejectsInvalidIntentBatchAtomically) {
    EditorUiPreviewWorkspaceState state{};
    state.transport = EditorUiPreviewTransportState::Playing;
    EditorSceneViewportResult result{};
    result.intents.emplace_back(
        EditorSetSceneViewportLayoutIntent{.mode = EditorSceneViewportLayoutMode::Quad});
    result.intents.emplace_back(EditorSelectSceneViewportCellIntent{.stableId = "missing"});

    EXPECT_TRUE(ApplyEditorUiPreviewSceneViewportResult(state, result).IsErr());
    EXPECT_FALSE(state.viewportQuad);
    EXPECT_EQ(state.activeViewportCell, 0U);
    EXPECT_EQ(state.transport, EditorUiPreviewTransportState::Playing);
}

TEST(EditorUiPreviewViewport, CannotPauseAStoppedTransport) {
    EditorUiPreviewWorkspaceState state{};
    EditorSceneViewportResult result{};
    result.intents.emplace_back(EditorRequestSceneViewportTransportIntent{
        .action = EditorSceneViewportTransportAction::Pause});

    EXPECT_TRUE(ApplyEditorUiPreviewSceneViewportResult(state, result).IsErr());
    EXPECT_EQ(state.transport, EditorUiPreviewTransportState::Stopped);
}

} // namespace
