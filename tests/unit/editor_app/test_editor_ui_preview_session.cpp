#include "editor-app/app/preview/editor_ui_preview_session.h"

#include <gtest/gtest.h>

namespace duct::editor::tests {

TEST(EditorUiPreviewSession, DefaultsToApprovedSceneState) {
    const EditorUiPreviewSession session;

    EXPECT_EQ(session.surface.activeWorkspacePage, EditorUiPreviewWorkspacePage::Scene);
    EXPECT_EQ(session.surface.selectedDebugConfiguration, 0U);
    EXPECT_FALSE(session.surface.debugSessionActive);
    EXPECT_EQ(session.workspace.selectedTool, EditorSceneTool::Select);
    EXPECT_EQ(session.workspace.sceneTab, 0U);
    EXPECT_EQ(session.workspace.assetBrowser.folder, 3U);
    EXPECT_TRUE(session.workspace.contextDeckOpen);
    EXPECT_TRUE(session.workspace.trayOpen);
    EXPECT_EQ(session.workspace.volumeShape, 0U);
    EXPECT_EQ(session.workspace.transport, EditorUiPreviewTransportState::Stopped);
}

TEST(EditorUiPreviewSession, InstancesDoNotShareMutableState) {
    EditorUiPreviewSession first;
    const EditorUiPreviewSession second;

    first.surface.activeWorkspacePage = EditorUiPreviewWorkspacePage::Materials;
    first.surface.debugSessionActive = true;
    first.workspace.assetBrowser.folder = 7;
    first.workspace.volumeShape = 2;

    EXPECT_EQ(second.surface.activeWorkspacePage, EditorUiPreviewWorkspacePage::Scene);
    EXPECT_FALSE(second.surface.debugSessionActive);
    EXPECT_EQ(second.workspace.assetBrowser.folder, 3U);
    EXPECT_EQ(second.workspace.volumeShape, 0U);
}

} // namespace duct::editor::tests
