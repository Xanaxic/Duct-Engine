#pragma once

#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"
#include "engine/ui/editor_surfaces/editor_toolbox_pane_surface.h"

namespace duct::editor {

struct EditorSceneControlsUiState {
    bool contextDeckOpen = true;
};

struct EditorSceneControlsProjection {
    EditorToolboxPaneModel toolbox{};
    EditorSceneContextToolbarModel contextToolbar{};
};

[[nodiscard]] auto ProjectEditorSceneControls(EditorProductFrameView frame,
                                              const EditorSceneControlsUiState& state)
    -> Result<EditorSceneControlsProjection>;
[[nodiscard]] auto EditorSceneToolFromProductName(std::string_view name) -> Result<EditorSceneTool>;
[[nodiscard]] auto EditorProductToolName(EditorSceneTool tool) -> Result<std::string_view>;

} // namespace duct::editor
