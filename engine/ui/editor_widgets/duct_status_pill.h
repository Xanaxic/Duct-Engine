#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

namespace duct::editor_widgets {

struct DuctStatusPillDesc {
    const char* label = nullptr;
    imgui_theme::EditorColorRole fillRole = imgui_theme::EditorColorRole::PanelBgAlt;
    imgui_theme::EditorColorRole textRole = imgui_theme::EditorColorRole::TextSecondary;
    imgui_theme::EditorColorRole borderRole = imgui_theme::EditorColorRole::Border;
};

[[nodiscard]] auto DuctStatusPill(const ui_runtime::UiDrawContext& ui,
                                  const DuctStatusPillDesc& desc) -> Result<void>;

} // namespace duct::editor_widgets
