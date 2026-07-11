#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_widget_action.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

namespace duct::editor_widgets::detail {

[[nodiscard]] auto ValidateStableLabel(const char* label, const char* owner) -> Result<void>;
[[nodiscard]] auto ValidateNonNegativeSize(float width, const char* owner) -> Result<void>;
[[nodiscard]] auto ValidateContext(const dgui::DguiContext& context, const char* owner)
    -> Result<void>;
[[nodiscard]] auto ValidateIconRole(const dgui::DguiContext& context,
                                    ui_theme::EditorIconRole role, const char* owner)
    -> Result<void>;
[[nodiscard]] auto ValidateAction(const dgui::DguiContext& context,
                                  const DuctWidgetActionDesc& action, const char* owner)
    -> Result<void>;
[[nodiscard]] auto MeasureActionButtonWidth(const dgui::DguiContext& context,
                                            const DuctWidgetActionDesc& action) -> Result<float>;
[[nodiscard]] auto MeasureStatusBadgeWidth(const dgui::DguiContext& context, const char* label)
    -> Result<float>;
[[nodiscard]] auto DrawActionButton(const dgui::DguiContext& context,
                                    const DuctWidgetActionDesc& action, const char* owner)
    -> Result<bool>;
[[nodiscard]] auto ToStatusKind(DuctButtonVariant variant) noexcept -> dgui::DguiStatusKind;

} // namespace duct::editor_widgets::detail
