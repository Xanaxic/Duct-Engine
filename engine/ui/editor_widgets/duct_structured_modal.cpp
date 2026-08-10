#include "engine/ui/editor_widgets/duct_structured_modal.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_widgets/duct_action.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cmath>
#include <utility>

namespace duct::editor_widgets {

namespace {

constexpr float kModalRounding = 6.0F;
constexpr float kTitleInsetX = 20.0F;
constexpr float kTitleToCloseGap = 8.0F;
constexpr float kCloseButtonRightInset = 12.0F;
constexpr float kCloseButtonSize = 36.0F;
constexpr float kGeometryTolerance = 0.5F;

[[nodiscard]] auto IsFiniteRect(const dgui::DguiRect& rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y) && rect.Width() > 0.0F && rect.Height() > 0.0F;
}

[[nodiscard]] auto NearlyEqual(float left, float right) noexcept -> bool {
    return std::abs(left - right) <= kGeometryTolerance;
}

[[nodiscard]] auto Contains(const dgui::DguiRect& outer, const dgui::DguiRect& inner) noexcept
    -> bool {
    return inner.min.x >= outer.min.x - kGeometryTolerance &&
           inner.min.y >= outer.min.y - kGeometryTolerance &&
           inner.max.x <= outer.max.x + kGeometryTolerance &&
           inner.max.y <= outer.max.y + kGeometryTolerance;
}

[[nodiscard]] auto ResolveColor(const dgui::DguiContext& context, ui_theme::UiColorRole role)
    -> Result<dgui::DguiColor> {
    if (context.Ui() == nullptr || context.Ui()->theme == nullptr) {
        return Result<dgui::DguiColor>::Err(ErrorCode::InvalidData,
                                            "DuctStructuredModal requires theme tokens",
                                            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto color, ui_theme::TryColor(*context.Ui()->theme, role));
    return Result<dgui::DguiColor>::Ok(dgui::PackColor(color));
}

[[nodiscard]] auto ValidateRegions(const DuctStructuredModalDesc& desc) -> Result<void> {
    if (!desc.id.IsValid() || desc.title.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctStructuredModal requires a stable id and title",
                                 ErrorSubsystem::Editor);
    }
    if (!IsFiniteRect(desc.modalRect) || !IsFiniteRect(desc.headerRect) ||
        !IsFiniteRect(desc.bodyRect) || !IsFiniteRect(desc.footerRect) ||
        !std::isfinite(desc.headerDividerOffsetY)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctStructuredModal requires finite non-empty regions",
                                 ErrorSubsystem::Editor);
    }
    const bool aligned = Contains(desc.modalRect, desc.headerRect) &&
                         Contains(desc.modalRect, desc.bodyRect) &&
                         Contains(desc.modalRect, desc.footerRect) &&
                         NearlyEqual(desc.headerRect.min.x, desc.modalRect.min.x) &&
                         NearlyEqual(desc.headerRect.max.x, desc.modalRect.max.x) &&
                         NearlyEqual(desc.bodyRect.min.x, desc.modalRect.min.x) &&
                         NearlyEqual(desc.bodyRect.max.x, desc.modalRect.max.x) &&
                         NearlyEqual(desc.footerRect.min.x, desc.modalRect.min.x) &&
                         NearlyEqual(desc.footerRect.max.x, desc.modalRect.max.x) &&
                         NearlyEqual(desc.headerRect.min.y, desc.modalRect.min.y) &&
                         NearlyEqual(desc.headerRect.max.y, desc.bodyRect.min.y) &&
                         NearlyEqual(desc.bodyRect.max.y, desc.footerRect.min.y) &&
                         NearlyEqual(desc.footerRect.max.y, desc.modalRect.max.y);
    if (!aligned || desc.headerRect.Height() < kCloseButtonSize) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DuctStructuredModal header, body, and footer must tile the modal bounds",
            ErrorSubsystem::Editor);
    }
    if (desc.sidebarRect.has_value() && !IsFiniteRect(*desc.sidebarRect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctStructuredModal sidebar geometry is invalid",
                                 ErrorSubsystem::Editor);
    }
    if (desc.sidebarRect.has_value() && !Contains(desc.bodyRect, *desc.sidebarRect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctStructuredModal sidebar must stay inside the body",
                                 ErrorSubsystem::Editor);
    }
    if (desc.sidebarInsetRect.has_value() &&
        (!desc.sidebarRect.has_value() || !IsFiniteRect(*desc.sidebarInsetRect) ||
         !Contains(*desc.sidebarRect, *desc.sidebarInsetRect))) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctStructuredModal sidebar inset requires a containing sidebar",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto ResolveDuctStructuredModalGeometry(const DuctStructuredModalDesc& desc)
    -> Result<DuctStructuredModalGeometry> {
    DUCT_TRY(ValidateRegions(desc));
    const float closeTop =
        desc.headerRect.min.y + (desc.headerRect.Height() - kCloseButtonSize) * 0.5F;
    const dgui::DguiRect closeButtonRect{
        .min = {.x = desc.headerRect.max.x - kCloseButtonRightInset - kCloseButtonSize,
                .y = closeTop},
        .max = {.x = desc.headerRect.max.x - kCloseButtonRightInset,
                .y = closeTop + kCloseButtonSize},
    };
    const dgui::DguiRect titleRect{
        .min = {.x = desc.headerRect.min.x + kTitleInsetX, .y = desc.headerRect.min.y},
        .max = {.x = closeButtonRect.min.x - kTitleToCloseGap, .y = desc.headerRect.max.y},
    };
    if (!IsFiniteRect(titleRect)) {
        return Result<DuctStructuredModalGeometry>::Err(
            ErrorCode::InvalidData, "DuctStructuredModal header cannot fit title and close action",
            ErrorSubsystem::Editor);
    }
    return Result<DuctStructuredModalGeometry>::Ok({
        .titleRect = titleRect,
        .closeButtonRect = closeButtonRect,
    });
}

auto DuctStructuredModal(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                         const DuctStructuredModalDesc& desc) -> Result<DuctStructuredModalResult> {
    DUCT_TRY(detail::ValidateContext(context, "DuctStructuredModal"));
    DUCT_TRY_ASSIGN(auto geometry, ResolveDuctStructuredModalGeometry(desc));
    DUCT_TRY_ASSIGN(auto modal, ResolveColor(context, ui_theme::UiColorRole::SurfaceModal));
    DUCT_TRY_ASSIGN(auto header, ResolveColor(context, ui_theme::UiColorRole::SurfaceModalHeader));
    DUCT_TRY_ASSIGN(auto footer, ResolveColor(context, ui_theme::UiColorRole::SurfaceModalFooter));
    DUCT_TRY_ASSIGN(auto divider, ResolveColor(context, ui_theme::UiColorRole::Divider));
    DUCT_TRY_ASSIGN(auto text, ResolveColor(context, ui_theme::UiColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto heading,
                    ui_theme::TryFont(*context.Ui()->theme, ui_theme::UiFontRole::Heading));

    DUCT_TRY(canvas.AddRectFilled(desc.modalRect.min, desc.modalRect.max, modal, kModalRounding));
    DUCT_TRY(
        canvas.AddRectFilled(desc.headerRect.min, desc.headerRect.max, header, kModalRounding));
    DUCT_TRY(canvas.AddRectFilled(desc.bodyRect.min, desc.bodyRect.max, modal));
    if (desc.sidebarRect.has_value()) {
        DUCT_TRY_ASSIGN(auto sidebar,
                        ResolveColor(context, ui_theme::UiColorRole::SurfaceModalSidebar));
        DUCT_TRY(canvas.AddRectFilled(desc.sidebarRect->min, desc.sidebarRect->max, sidebar));
    }
    if (desc.sidebarInsetRect.has_value()) {
        DUCT_TRY_ASSIGN(auto inset,
                        ResolveColor(context, ui_theme::UiColorRole::SurfaceModalSidebarInset));
        DUCT_TRY(canvas.AddRectFilled(desc.sidebarInsetRect->min, desc.sidebarInsetRect->max, inset,
                                      kModalRounding));
    }
    DUCT_TRY(
        canvas.AddRectFilled(desc.footerRect.min, desc.footerRect.max, footer, kModalRounding));

    const float headerDividerY = desc.headerRect.max.y + desc.headerDividerOffsetY;
    DUCT_TRY(canvas.AddLine({.x = desc.headerRect.min.x, .y = headerDividerY},
                            {.x = desc.headerRect.max.x, .y = headerDividerY}, divider));
    DUCT_TRY(canvas.AddLine(desc.footerRect.min,
                            {.x = desc.footerRect.max.x, .y = desc.footerRect.min.y}, divider));

    DUCT_TRY_ASSIGN(auto titleSize, canvas.MeasureText(heading, desc.title));
    const dgui::DguiVec2 titlePosition{
        .x = geometry.titleRect.min.x,
        .y = geometry.titleRect.min.y + (geometry.titleRect.Height() - titleSize.y) * 0.5F - 1.0F,
    };
    DUCT_TRY(canvas.AddTextClipped(heading, titlePosition, text, desc.title, geometry.titleRect.min,
                                   geometry.titleRect.max));

    constexpr DuctActionSemantics kCloseSemantics{.role = DuctActionRole::Utility};
    static_assert(IsValid(kCloseSemantics));
    DUCT_TRY_ASSIGN(auto close,
                    canvas.HitTarget({.id = desc.id, .rect = geometry.closeButtonRect}));
    DUCT_TRY_ASSIGN(auto secondary, ResolveColor(context, ui_theme::UiColorRole::TextSecondary));
    if (close.hovered) {
        DUCT_TRY_ASSIGN(auto hover,
                        ResolveColor(context, ui_theme::UiColorRole::SurfaceControlHover));
        DUCT_TRY(canvas.AddRectFilled(geometry.closeButtonRect.min, geometry.closeButtonRect.max,
                                      hover, 4.0F));
    }
    constexpr float kCloseIconInset = 8.0F;
    DUCT_TRY(canvas.AddIcon(ui_theme::EditorIconRole::ChromeClose,
                            {.x = geometry.closeButtonRect.min.x + kCloseIconInset,
                             .y = geometry.closeButtonRect.min.y + kCloseIconInset},
                            {.x = geometry.closeButtonRect.max.x - kCloseIconInset,
                             .y = geometry.closeButtonRect.max.y - kCloseIconInset},
                            close.hovered ? text : secondary));
    return Result<DuctStructuredModalResult>::Ok({
        .geometry = geometry,
        .closeClicked = close.pressed,
    });
}

} // namespace duct::editor_widgets
