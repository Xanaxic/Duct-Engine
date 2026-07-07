#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_widgets/duct_widget_action.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

#include <span>

namespace duct::editor_widgets {

enum class DuctPanelHeaderState {
    Normal,
    Active,
    Dirty,
    Error,
};

struct DuctPanelHeaderDesc {
    const char* title = nullptr;
    const char* subtitle = nullptr;
    DuctPanelHeaderState state = DuctPanelHeaderState::Normal;
    bool hasLeadingIcon = false;
    imgui_theme::EditorIconRole leadingIconRole = imgui_theme::EditorIconRole::DuctLogo;
    std::span<const DuctWidgetActionDesc> actions{};
    // Total grouped header width, including optional icon, status badge, and actions.
    float width = 0.0F;
};

struct DuctPanelHeaderResult {
    bool hovered = false;
    DuctWidgetActionId clickedActionId{};
};

// Draws a grouped header row and does not leave ImGui SameLine state active for the caller.
[[nodiscard]] auto DuctPanelHeader(const ui_runtime::UiDrawContext& ui,
                                   const DuctPanelHeaderDesc& desc)
    -> Result<DuctPanelHeaderResult>;

struct DuctEmptyStateDesc {
    imgui_theme::EditorIconRole iconRole = imgui_theme::EditorIconRole::DuctLogo;
    bool hasIcon = false;
    const char* title = nullptr;
    const char* detail = nullptr;
    const DuctWidgetActionDesc* primaryAction = nullptr;
    const DuctWidgetActionDesc* secondaryAction = nullptr;
    float width = 0.0F;
};

struct DuctEmptyStateResult {
    DuctWidgetActionId clickedActionId{};
};

[[nodiscard]] auto DuctEmptyState(const ui_runtime::UiDrawContext& ui,
                                  const DuctEmptyStateDesc& desc) -> Result<DuctEmptyStateResult>;

} // namespace duct::editor_widgets
