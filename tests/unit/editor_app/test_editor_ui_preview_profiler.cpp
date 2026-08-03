#include "editor-app/app/preview/editor_ui_preview_profiler.h"
#include "editor-app/app/preview/editor_ui_preview_session.h"

#include <gtest/gtest.h>

namespace duct::editor {
namespace {

TEST(EditorUiPreviewProfiler, BuildsBorrowedModelFromSessionState) {
    EditorUiPreviewWorkspaceState state;
    state.profilerDomain = 2;
    state.profilerTool = 4;
    state.profilerFrame = 1230;
    state.profilerCapturing = true;

    auto model = BuildEditorUiPreviewProfilerWorkspaceModel(state);

    ASSERT_TRUE(model.IsOk()) << model.GetError().Message();
    EXPECT_EQ(model.Unwrap().domain, EditorProfilerDomain::Memory);
    EXPECT_EQ(model.Unwrap().tool, EditorProfilerWorkspaceTool::Memory);
    EXPECT_EQ(model.Unwrap().captureState, EditorProfilerCaptureState::Capturing);
    EXPECT_EQ(model.Unwrap().selectedFrameId, 1230U);
    EXPECT_EQ(model.Unwrap().frames.size(), 48U);
    EXPECT_EQ(model.Unwrap().lanes.size(), 5U);
    EXPECT_EQ(model.Unwrap().hotspots.front().value, "812 MB");
}

TEST(EditorUiPreviewProfiler, AppliesDomainToolFrameAndCaptureIntents) {
    EditorUiPreviewWorkspaceState state;
    const EditorProfilerWorkspaceResult result{
        .intents = {
            EditorSetProfilerDomainIntent{EditorProfilerDomain::Gpu},
            EditorSetProfilerWorkspaceToolIntent{EditorProfilerWorkspaceTool::Events},
            EditorSelectProfilerFrameIntent{.frameId = 1237},
            EditorRequestProfilerCaptureIntent{EditorProfilerCaptureAction::Start},
        }};

    auto applied = ApplyEditorUiPreviewProfilerWorkspaceResult(state, result);

    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_EQ(state.profilerDomain, 1U);
    EXPECT_EQ(state.profilerTool, 5U);
    EXPECT_EQ(state.profilerFrame, 1237U);
    EXPECT_TRUE(state.profilerCapturing);
}

TEST(EditorUiPreviewProfiler, AppliesValidCaptureStopTransition) {
    EditorUiPreviewWorkspaceState state;
    state.profilerCapturing = true;
    const EditorProfilerWorkspaceResult result{
        .intents = {EditorRequestProfilerCaptureIntent{EditorProfilerCaptureAction::Stop}}};

    auto applied = ApplyEditorUiPreviewProfilerWorkspaceResult(state, result);

    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_FALSE(state.profilerCapturing);
}

TEST(EditorUiPreviewProfiler, RejectsUnknownFrameWithoutPartialMutation) {
    EditorUiPreviewWorkspaceState state;
    const EditorUiPreviewWorkspaceState original = state;
    const EditorProfilerWorkspaceResult result{
        .intents = {
            EditorSetProfilerDomainIntent{EditorProfilerDomain::Gpu},
            EditorSelectProfilerFrameIntent{.frameId = 9999},
        }};

    auto applied = ApplyEditorUiPreviewProfilerWorkspaceResult(state, result);

    EXPECT_TRUE(applied.IsErr());
    EXPECT_EQ(state.profilerDomain, original.profilerDomain);
    EXPECT_EQ(state.profilerFrame, original.profilerFrame);
}

TEST(EditorUiPreviewProfiler, RejectsDuplicateCaptureTransitionWithoutMutation) {
    EditorUiPreviewWorkspaceState state;
    const EditorProfilerWorkspaceResult result{
        .intents = {
            EditorSetProfilerWorkspaceToolIntent{EditorProfilerWorkspaceTool::Cpu},
            EditorRequestProfilerCaptureIntent{EditorProfilerCaptureAction::Stop},
        }};

    auto applied = ApplyEditorUiPreviewProfilerWorkspaceResult(state, result);

    EXPECT_TRUE(applied.IsErr());
    EXPECT_EQ(state.profilerTool, 0U);
    EXPECT_FALSE(state.profilerCapturing);
}

} // namespace
} // namespace duct::editor
