#pragma once

#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "editor-app/app/workspace/editor_workspace_accepted_state.h"
#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_binding_registry.h"
#include "engine/ui/editor_framework/editor_command_registry.h"
#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"
#include "engine/ui/editor_surfaces/editor_toolbox_surface.h"

namespace duct::editor {

struct SceneToolSettings;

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

[[nodiscard]] auto
ProjectSceneControls(ProductFrameView frame, const workspace::ToolStationState& toolStation,
                     const SceneControlsUiState& uiState, const SceneToolSettings& toolSettings,
                     const editor_framework::CommandRegistry& commands,
                     const editor_framework::BindingRegistry& bindings,
                     const editor_framework::CommandInvokeContext& context)
    -> Result<SceneControlsProjection>;
[[nodiscard]] auto ValidateSceneControlsUiState(const SceneControlsUiState& state) -> Result<void>;

} // namespace duct::editor
