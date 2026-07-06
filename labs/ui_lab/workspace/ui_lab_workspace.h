#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"
#include "labs/ui_lab/ui_lab_app_state.h"
#include "labs/ui_lab/workspace/ui_lab_workspace_surfaces.h"

namespace duct::ui_lab {

// Each workflow experiment is its own top-level page window so UI layout work on one page never
// crowds another. Shared fixture presets and the action recorder live in the Control window.
[[nodiscard]] auto DrawUiLabProjectLauncherPage(UiLabAppState& state,
                                                const ui_runtime::UiDrawContext& ui,
                                                const dgui::DguiContext* dgui,
                                                const UiLabWorkspaceSurfaces& surfaces = {})
    -> Result<void>;

[[nodiscard]] auto DrawUiLabEditorWorkspacePage(UiLabAppState& state,
                                                const ui_runtime::UiDrawContext& ui,
                                                const dgui::DguiContext* dgui,
                                                const UiLabWorkspaceSurfaces& surfaces = {})
    -> Result<void>;

[[nodiscard]] auto DrawUiLabWindowChromePage(UiLabAppState& state,
                                             const ui_runtime::UiDrawContext& ui,
                                             const dgui::DguiContext* dgui,
                                             const UiLabWorkspaceSurfaces& surfaces = {})
    -> Result<void>;

} // namespace duct::ui_lab
