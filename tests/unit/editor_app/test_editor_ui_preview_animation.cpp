#include "editor-app/app/preview/editor_ui_preview_animation.h"
#include "editor-app/app/preview/editor_ui_preview_session.h"

#include <gtest/gtest.h>

namespace duct::editor {
namespace {

TEST(EditorUiPreviewAnimation, BuildsBorrowedModelFromSessionState) {
    EditorUiPreviewWorkspaceState state;
    state.animationView = 1;
    state.animationTool = 5;
    state.animationTrack = 3;
    state.animationFrame = 78;
    state.transport = EditorUiPreviewTransportState::Playing;

    auto model = BuildEditorUiPreviewAnimationWorkspaceModel(state);

    ASSERT_TRUE(model.IsOk()) << model.GetError().Message();
    EXPECT_EQ(model.Unwrap().view, EditorAnimationWorkspaceView::CurveEditor);
    EXPECT_EQ(model.Unwrap().tool, EditorAnimationWorkspaceTool::Curve);
    EXPECT_EQ(model.Unwrap().selectedTrackId, "preview.animation.track.arm-r");
    EXPECT_EQ(model.Unwrap().currentFrame, 78U);
    EXPECT_EQ(model.Unwrap().transport, EditorAnimationTransportState::Playing);
    EXPECT_EQ(model.Unwrap().tracks.size(), 5U);
}

TEST(EditorUiPreviewAnimation, AppliesOwningTypedIntentsAndTransportState) {
    EditorUiPreviewWorkspaceState state;
    const EditorAnimationWorkspaceResult result{
        .intents = {
            EditorSetAnimationWorkspaceViewIntent{EditorAnimationWorkspaceView::CurveEditor},
            EditorSetAnimationWorkspaceToolIntent{EditorAnimationWorkspaceTool::Key},
            EditorSelectAnimationTrackIntent{.stableId = "preview.animation.track.spine"},
            EditorSelectAnimationKeyIntent{.trackId = "preview.animation.track.arm-r", .frame = 78},
            EditorRequestAnimationTransportIntent{EditorAnimationTransportAction::Play},
            EditorRequestAnimationTransportIntent{EditorAnimationTransportAction::Pause},
            EditorSetAnimationWorkspaceOptionIntent{
                .option = EditorAnimationWorkspaceOption::FrameSnap,
                .enabled = false,
            },
        }};

    auto applied = ApplyEditorUiPreviewAnimationWorkspaceResult(state, result);

    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_EQ(state.animationView, 1U);
    EXPECT_EQ(state.animationTool, 4U);
    EXPECT_EQ(state.animationTrack, 3U);
    EXPECT_EQ(state.animationFrame, 78U);
    EXPECT_EQ(state.transport, EditorUiPreviewTransportState::Paused);
    EXPECT_FALSE(state.animationSnap);
}

TEST(EditorUiPreviewAnimation, RejectsUnknownKeyWithoutPartialMutation) {
    EditorUiPreviewWorkspaceState state;
    const EditorUiPreviewWorkspaceState original = state;
    const EditorAnimationWorkspaceResult result{
        .intents = {
            EditorSetAnimationWorkspaceViewIntent{EditorAnimationWorkspaceView::CurveEditor},
            EditorSelectAnimationKeyIntent{.trackId = "preview.animation.track.pelvis",
                                           .frame = 23},
        }};

    auto applied = ApplyEditorUiPreviewAnimationWorkspaceResult(state, result);

    EXPECT_TRUE(applied.IsErr());
    EXPECT_EQ(state.animationView, original.animationView);
    EXPECT_EQ(state.animationTrack, original.animationTrack);
    EXPECT_EQ(state.animationFrame, original.animationFrame);
}

TEST(EditorUiPreviewAnimation, RejectsPauseFromStoppedWithoutMutation) {
    EditorUiPreviewWorkspaceState state;
    const EditorAnimationWorkspaceResult result{
        .intents = {
            EditorSetAnimationWorkspaceOptionIntent{
                .option = EditorAnimationWorkspaceOption::AutoKey,
                .enabled = false,
            },
            EditorRequestAnimationTransportIntent{EditorAnimationTransportAction::Pause},
        }};

    auto applied = ApplyEditorUiPreviewAnimationWorkspaceResult(state, result);

    EXPECT_TRUE(applied.IsErr());
    EXPECT_TRUE(state.animationAutoKey);
    EXPECT_EQ(state.transport, EditorUiPreviewTransportState::Stopped);
}

} // namespace
} // namespace duct::editor
