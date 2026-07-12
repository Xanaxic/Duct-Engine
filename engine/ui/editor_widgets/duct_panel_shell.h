#pragma once

#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_id.h"

#include "engine/core/error/result.h"
#include "engine/ui/editor_widgets/duct_widget_action.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <span>

namespace duct::editor_widgets {

enum class DuctPanelHeaderState {
    Normal,
    Active,
    Dirty,
    Error,
};

struct DuctPanelHeaderDesc {
    dgui::DguiId id{};
    const char* title = nullptr;
    const char* subtitle = nullptr;
    DuctPanelHeaderState state = DuctPanelHeaderState::Normal;
    bool hasLeadingIcon = false;
    ui_theme::EditorIconRole leadingIconRole = ui_theme::EditorIconRole::DuctLogo;
    std::span<const DuctWidgetActionDesc> actions{};
    // Total grouped header width, including optional icon, status badge, and actions.
    float width = 0.0F;
};

struct DuctPanelHeaderResult {
    bool hovered = false;
    DuctWidgetActionId clickedActionId{};
};

// Draws a grouped header row and does not leave DGUI inline layout state active for the caller.
[[nodiscard]] auto DuctPanelHeader(const dgui::DguiContext& context,
                                   const DuctPanelHeaderDesc& desc)
    -> Result<DuctPanelHeaderResult>;

struct DuctEmptyStateDesc {
    dgui::DguiId id{};
    ui_theme::EditorIconRole iconRole = ui_theme::EditorIconRole::DuctLogo;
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

[[nodiscard]] auto DuctEmptyState(const dgui::DguiContext& context, const DuctEmptyStateDesc& desc)
    -> Result<DuctEmptyStateResult>;

} // namespace duct::editor_widgets
