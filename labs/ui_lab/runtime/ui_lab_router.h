#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"
#include "labs/ui_lab/ui_lab_app_state.h"

namespace duct::ui_lab {

class UiLabRouter {
  public:
    [[nodiscard]] auto Draw(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                            const dgui::DguiContext* dgui) -> Result<void>;
};

} // namespace duct::ui_lab
