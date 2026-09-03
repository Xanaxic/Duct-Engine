#pragma once

#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "editor-app/app/workspace/editor_workspace_accepted_state.h"
#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"
#include "engine/ui/editor_surfaces/editor_toolbox_surface.h"

namespace duct::editor {

struct EditorSceneContextDeckViewState {
    std::array<bool, kEditorSceneContextDeckSectionCount> sections{true, true, true, true};
    float scrollOffset = 0.0F;
};

struct EditorSceneControlsUiState {
    float toolRailScrollOffset = 0.0F;
    std::array<EditorSceneContextDeckViewState, kEditorSceneToolCount> contextDecks{};
};

struct EditorSceneControlsProjection {
    EditorToolboxModel toolbox{};
    EditorSceneContextToolbarModel contextToolbar{};
};

[[nodiscard]] auto ProjectEditorSceneControls(EditorProductFrameView frame,
                                               const EditorWorkspaceToolStationState& toolStation,
                                               const EditorSceneControlsUiState& uiState)
    -> Result<EditorSceneControlsProjection>;
[[nodiscard]] auto ValidateEditorSceneControlsUiState(const EditorSceneControlsUiState& state)
    -> Result<void>;
[[nodiscard]] auto EditorSceneToolFromProductName(std::string_view name) -> Result<EditorSceneTool>;
[[nodiscard]] auto EditorProductToolName(EditorSceneTool tool) -> Result<std::string_view>;

} // namespace duct::editor
