#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_widget_action.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

namespace duct::editor_widgets::detail {

[[nodiscard]] auto ValidateStableLabel(const char* label, const char* owner) -> Result<void>;
[[nodiscard]] auto ValidateNonNegativeSize(float width, const char* owner) -> Result<void>;
[[nodiscard]] auto MakeDguiContext(const ui_runtime::UiDrawContext& ui, const char* owner)
    -> Result<dgui::DguiContext>;
[[nodiscard]] auto ValidateIconRole(const ui_runtime::UiDrawContext& ui,
                                    imgui_theme::EditorIconRole role, const char* owner)
    -> Result<void>;
[[nodiscard]] auto ValidateAction(const ui_runtime::UiDrawContext& ui,
                                  const DuctWidgetActionDesc& action, const char* owner)
    -> Result<void>;
[[nodiscard]] auto MeasureActionButtonWidth(const dgui::DguiContext& context,
                                            const DuctWidgetActionDesc& action) noexcept -> float;
[[nodiscard]] auto MeasureStatusBadgeWidth(const dgui::DguiContext& context,
                                           const char* label) noexcept -> float;
[[nodiscard]] auto DrawActionButton(const ui_runtime::UiDrawContext& ui,
                                    const DuctWidgetActionDesc& action, const char* owner)
    -> Result<bool>;
[[nodiscard]] auto ToStatusKind(DuctButtonVariant variant) noexcept -> dgui::DguiStatusKind;

} // namespace duct::editor_widgets::detail
