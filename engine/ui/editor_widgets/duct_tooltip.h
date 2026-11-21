#pragma once

#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include <string_view>

namespace duct::editor_widgets {

struct TooltipStyle {
    ui_theme::FontBinding bodyFont{};
    ui_theme::FontBinding annotationFont{};
    dgui::Color surface = 0;
    dgui::Color border = 0;
    dgui::Color title = 0;
    dgui::Color shortcut = 0;
    dgui::Color hint = 0;
};

struct TooltipMetrics {
    float minimumWidth = 174.0F;
    float maximumWidth = 280.0F;
    float height = 43.0F;
    float offset = 7.0F;
    float rounding = 2.0F;
    float textInset = 9.0F;
    float labelTop = 6.0F;
    float shortcutTop = 7.0F;
    float hintTop = 23.0F;
    float shortcutGap = 18.0F;
};

struct TooltipDesc {
    dgui::Rect rect{};
    std::string_view title;
    std::string_view shortcut{};
    std::string_view hint{};
    bool elideText = true;
    bool wrapTitle = false;
};

[[nodiscard]] auto TooltipReady(const dgui::Context& context, dgui::Id id, bool hovered,
                                bool focused = false) -> Result<bool>;

[[nodiscard]] auto DrawStandardTooltip(const dgui::Context& context, dgui::Canvas& canvas,
                                       TooltipDesc desc, dgui::Rect anchor, dgui::Rect hostBounds,
                                       ui_runtime::LayoutScale scale) -> Result<void>;

[[nodiscard]] auto PositionTooltip(dgui::Canvas& canvas, const TooltipDesc& desc, dgui::Rect anchor,
                                   dgui::Rect hostBounds, const TooltipStyle& style,
                                   const TooltipMetrics& metrics, ui_runtime::LayoutScale scale)
    -> Result<dgui::Rect>;

[[nodiscard]] auto Tooltip(dgui::Canvas& canvas, const TooltipDesc& desc, const TooltipStyle& style,
                           const TooltipMetrics& metrics, ui_runtime::LayoutScale scale)
    -> Result<void>;

} // namespace duct::editor_widgets
