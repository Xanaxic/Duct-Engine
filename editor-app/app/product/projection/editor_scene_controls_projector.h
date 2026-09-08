#pragma once

#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "editor-app/app/workspace/editor_workspace_accepted_state.h"
#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"
#include "engine/ui/editor_surfaces/editor_toolbox_surface.h"

namespace duct::editor {

struct SceneContextDeckViewState {
    std::array<bool, kSceneContextDeckSectionCount> sections{true, true, true, true};
    float scrollOffset = 0.0F;
};

struct SceneControlsUiState {
    float toolRailScrollOffset = 0.0F;
    std::array<SceneContextDeckViewState, kSceneToolCount> contextDecks{};
};

struct SceneControlsProjection {
    ToolboxModel toolbox{};
    SceneContextToolbarModel contextToolbar{};
};

[[nodiscard]] auto ProjectSceneControls(ProductFrameView frame,
                                               const WorkspaceToolStationState& toolStation,
                                               const SceneControlsUiState& uiState)
    -> Result<SceneControlsProjection>;
[[nodiscard]] auto ValidateSceneControlsUiState(const SceneControlsUiState& state)
    -> Result<void>;
[[nodiscard]] auto SceneToolFromProductName(std::string_view name) -> Result<SceneTool>;
[[nodiscard]] auto ProductToolName(SceneTool tool) -> Result<std::string_view>;

} // namespace duct::editor
