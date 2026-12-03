#include "engine/ui/editor_widgets/duct_checkbox.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_raised_surface.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cmath>

namespace duct::editor_widgets {

namespace {

constexpr float kCheckboxSize = 18.0F;
constexpr float kCheckboxRounding = 3.0F;
constexpr float kCheckedMarkSize = 12.0F;
constexpr float kIndeterminateMarkWidth = 8.0F;
constexpr float kIndeterminateMarkHeight = 2.0F;
constexpr float kGeometryTolerance = 0.01F;

[[nodiscard]] auto IsKnownState(CheckboxState state) noexcept -> bool {
    switch (state) {
    case CheckboxState::Unchecked:
    case CheckboxState::Checked:
    case CheckboxState::Indeterminate:
        return true;
    }
    return false;
}

[[nodiscard]] auto ValidateDesc(const CheckboxDesc& desc) -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(desc.rect) || !std::isfinite(desc.scale.Value()) ||
        desc.scale.Value() <= 0.0F || !IsKnownState(desc.state)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctCheckbox requires a finite catalog contract",
                                 ErrorSubsystem::Editor);
    }
    const float expectedExtent = (desc.compact ? 14.0F : kCheckboxSize) * desc.scale.Value();
    if (std::fabs(desc.rect.Width() - expectedExtent) > kGeometryTolerance ||
        std::fabs(desc.rect.Height() - expectedExtent) > kGeometryTolerance) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctCheckbox requires its catalog logical extent",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CenteredPixelRect(const dgui::Rect& bounds, float logicalWidth,
                                     float logicalHeight, ui_runtime::LayoutScale scale) noexcept
    -> dgui::Rect {
    const float width = std::round(logicalWidth * scale.Value());
    const float height = std::round(logicalHeight * scale.Value());
    const float centerX = (bounds.min.x + bounds.max.x) * 0.5F;
    const float centerY = (bounds.min.y + bounds.max.y) * 0.5F;
    const float minX = std::round(centerX - width * 0.5F);
    const float minY = std::round(centerY - height * 0.5F);
    return {
        .min = {.x = minX, .y = minY},
        .max = {.x = minX + width, .y = minY + height},
    };
}

} // namespace

auto DrawCheckbox(const dgui::Context& context, dgui::Canvas& canvas, const CheckboxDesc& desc)
    -> Result<void> {
    DUCT_TRY(ValidateDesc(desc));
    if (desc.compact) {
        const auto fill = dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(20, 20, 20));
        const auto border = dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(58, 58, 58));
        const auto rounding = 2.0F * desc.scale.Value();
        DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, fill, rounding));
        DUCT_TRY(canvas.AddRect(desc.rect.min, desc.rect.max, border, rounding));
    } else {
        DUCT_TRY(DrawInsetSurface(context, canvas,
                                  {.rect = desc.rect,
                                   .rounding = kCheckboxRounding * desc.scale.Value(),
                                   .scale = desc.scale}));
    }
    if (desc.state == CheckboxState::Unchecked) {
        return Result<void>::Ok();
    }

    DUCT_TRY_ASSIGN(const auto accent, context.ResolveColor(ui_theme::ColorRole::Accent));
    if (desc.state == CheckboxState::Checked) {
        const auto mark =
            CenteredPixelRect(desc.rect, kCheckedMarkSize, kCheckedMarkSize, desc.scale);
        return canvas.AddIcon(ui_theme::EditorIconRole::EditorCheck, mark.min, mark.max, accent);
    }

    const auto mark =
        CenteredPixelRect(desc.rect, kIndeterminateMarkWidth, kIndeterminateMarkHeight, desc.scale);
    return canvas.AddRectFilled(mark.min, mark.max, accent);
}

} // namespace duct::editor_widgets
