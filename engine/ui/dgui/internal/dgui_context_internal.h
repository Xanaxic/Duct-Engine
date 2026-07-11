#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

namespace duct::dgui::detail {

[[nodiscard]] auto BuildDguiContext(DguiRuntime& runtime,
                                    ui_runtime::UiHostFrameToken hostToken,
                                    const ui_runtime::UiDrawContext& ui)
    -> Result<DguiContext>;

} // namespace duct::dgui::detail
