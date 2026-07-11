#pragma once

#include "engine/ui/dgui/dgui_context.h"

#include "engine/core/error/result.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

namespace duct::editor_widgets {

struct DuctStatusPillDesc {
    const char* label = nullptr;
    ui_theme::UiColorRole fillRole = ui_theme::UiColorRole::SurfaceRaised;
    ui_theme::UiColorRole textRole = ui_theme::UiColorRole::TextSecondary;
    ui_theme::UiColorRole borderRole = ui_theme::UiColorRole::Border;
};

[[nodiscard]] auto DuctStatusPill(const dgui::DguiContext& context,
                                  const DuctStatusPillDesc& desc) -> Result<void>;

} // namespace duct::editor_widgets
