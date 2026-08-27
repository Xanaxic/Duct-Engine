#include "engine/ui/editor_widgets/duct_checkbox.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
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

[[nodiscard]] auto IsKnownState(DuctCheckboxState state) noexcept -> bool {
    switch (state) {
    case DuctCheckboxState::Unchecked:
    case DuctCheckboxState::Checked:
    case DuctCheckboxState::Indeterminate:
        return true;
    }
    return false;
}

[[nodiscard]] auto ValidateDesc(const DuctCheckboxDesc& desc) -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(desc.rect) || !std::isfinite(desc.scale.Value()) ||
        desc.scale.Value() <= 0.0F || !IsKnownState(desc.state)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctCheckbox requires a finite catalog contract",
                                 ErrorSubsystem::Editor);
    }
    const float expectedExtent = kCheckboxSize * desc.scale.Value();
    if (std::fabs(desc.rect.Width() - expectedExtent) > kGeometryTolerance ||
        std::fabs(desc.rect.Height() - expectedExtent) > kGeometryTolerance) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctCheckbox requires the catalog 18 logical pixel extent",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CenteredPixelRect(const dgui::DguiRect& bounds, float logicalWidth,
                                     float logicalHeight, ui_runtime::UiLayoutScale scale) noexcept
    -> dgui::DguiRect {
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

auto DrawDuctCheckbox(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                      const DuctCheckboxDesc& desc) -> Result<void> {
    DUCT_TRY(ValidateDesc(desc));
    DUCT_TRY(DrawDuctInsetSurface(context, canvas,
                                  {.rect = desc.rect,
                                   .rounding = kCheckboxRounding * desc.scale.Value(),
                                   .scale = desc.scale}));
    if (desc.state == DuctCheckboxState::Unchecked) {
        return Result<void>::Ok();
    }

    DUCT_TRY_ASSIGN(const auto accent, context.ResolveColor(ui_theme::UiColorRole::Accent));
    if (desc.state == DuctCheckboxState::Checked) {
        const auto mark =
            CenteredPixelRect(desc.rect, kCheckedMarkSize, kCheckedMarkSize, desc.scale);
        return canvas.AddIcon(ui_theme::EditorIconRole::EditorCheck, mark.min, mark.max, accent);
    }

    const auto mark =
        CenteredPixelRect(desc.rect, kIndeterminateMarkWidth, kIndeterminateMarkHeight, desc.scale);
    return canvas.AddRectFilled(mark.min, mark.max, accent);
}

} // namespace duct::editor_widgets
