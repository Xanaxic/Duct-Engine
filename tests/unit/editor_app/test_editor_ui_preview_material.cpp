#include "editor-app/app/preview/editor_ui_preview_material.h"
#include "editor-app/app/preview/editor_ui_preview_session.h"

#include <gtest/gtest.h>

namespace duct::editor {
namespace {

TEST(EditorUiPreviewMaterial, BuildsBorrowedModelFromSessionState) {
    EditorUiPreviewWorkspaceState state;
    state.materialView = 1;
    state.materialTool = 3;
    state.materialNode = 1;
    state.materialTwoSided = true;

    auto model = BuildEditorUiPreviewMaterialWorkspaceModel(state);

    ASSERT_TRUE(model.IsOk()) << model.GetError().Message();
    EXPECT_EQ(model.Unwrap().view, EditorMaterialWorkspaceView::Preview);
    EXPECT_EQ(model.Unwrap().tool, EditorMaterialWorkspaceTool::Texture);
    EXPECT_EQ(model.Unwrap().selectedNodeId, "preview.material.node.multiply");
    EXPECT_TRUE(model.Unwrap().twoSided);
    EXPECT_EQ(model.Unwrap().nodes.size(), 3U);
}

TEST(EditorUiPreviewMaterial, AppliesOwningTypedIntents) {
    EditorUiPreviewWorkspaceState state;
    const EditorMaterialWorkspaceResult result{
        .intents = {
            EditorSetMaterialWorkspaceViewIntent{EditorMaterialWorkspaceView::Preview},
            EditorSetMaterialWorkspaceToolIntent{EditorMaterialWorkspaceTool::Math},
            EditorSelectMaterialNodeIntent{.stableId =
                                               "preview.material.node.painted-steel-texture"},
            EditorSetMaterialWorkspaceOptionIntent{
                .option = EditorMaterialWorkspaceOption::TwoSided,
                .enabled = true,
            },
        }};

    auto applied = ApplyEditorUiPreviewMaterialWorkspaceResult(state, result);

    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_EQ(state.materialView, 1U);
    EXPECT_EQ(state.materialTool, 4U);
    EXPECT_EQ(state.materialNode, 0U);
    EXPECT_TRUE(state.materialTwoSided);
}

TEST(EditorUiPreviewMaterial, RejectsUnknownNodeWithoutPartialMutation) {
    EditorUiPreviewWorkspaceState state;
    const EditorUiPreviewWorkspaceState original = state;
    const EditorMaterialWorkspaceResult result{
        .intents = {
            EditorSetMaterialWorkspaceViewIntent{EditorMaterialWorkspaceView::Preview},
            EditorSelectMaterialNodeIntent{.stableId = "missing-node"},
        }};

    auto applied = ApplyEditorUiPreviewMaterialWorkspaceResult(state, result);

    EXPECT_TRUE(applied.IsErr());
    EXPECT_EQ(state.materialView, original.materialView);
    EXPECT_EQ(state.materialNode, original.materialNode);
}

} // namespace
} // namespace duct::editor
