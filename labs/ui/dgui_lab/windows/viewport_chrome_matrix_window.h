#pragma once

#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"
#include "labs/ui/dgui_lab/dgui_lab_app_state.h"

namespace duct::dgui_lab {

void DrawViewportChromeMatrixWindow(DguiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                                    const dgui::DguiContext* dgui);

} // namespace duct::dgui_lab
