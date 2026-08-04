#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_workspace_page.h"

#include <array>

namespace duct::editor {

// Workspace geometry is authored in logical UI units. The composition owner resolves page-state
// mutations here, then projects the complete result to output coordinates exactly once.
struct EditorWorkspaceRect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

struct EditorWorkspaceLayout {
    EditorWorkspaceRect workspaceBackground{};
    EditorWorkspaceRect contextToolbar{};
    EditorWorkspaceRect toolRail{};
    EditorWorkspaceRect contextDeck{};
    EditorWorkspaceRect viewport{};
    std::array<EditorWorkspaceRect, 4> viewportCells{};
    EditorWorkspaceRect viewportToolbar{};
    EditorWorkspaceRect primarySidePanel{};
    EditorWorkspaceRect sidePanelSplitter{};
    EditorWorkspaceRect secondarySidePanel{};
    EditorWorkspaceRect workTray{};
    EditorWorkspaceRect statusBar{};
};

[[nodiscard]] auto BuildEditorWorkspaceViewportCells(const EditorWorkspaceRect& viewport, float gap)
    -> Result<std::array<EditorWorkspaceRect, 4>>;

[[nodiscard]] auto ResolveEditorWorkspaceLayout(const EditorWorkspaceLayout& authored,
                                                EditorWorkspacePage page, bool sceneContextDeckOpen,
                                                float viewportCellGap)
    -> Result<EditorWorkspaceLayout>;

} // namespace duct::editor
