#pragma once

#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"
#include "labs/ui_lab/ui_lab_app_state.h"

namespace duct::ui_lab {

void DrawViewportChromeMatrixWindow(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                                    const dgui::DguiContext* dgui);

} // namespace duct::ui_lab
