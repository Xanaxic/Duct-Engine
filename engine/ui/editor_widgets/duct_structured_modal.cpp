#include "engine/ui/editor_widgets/duct_structured_modal.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_action.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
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

[[nodiscard]] auto NearlyEqual(float left, float right) noexcept -> bool {
    return std::abs(left - right) <= kGeometryTolerance;
}

[[nodiscard]] auto Contains(const dgui::Rect& outer, const dgui::Rect& inner) noexcept -> bool {
    return inner.min.x >= outer.min.x - kGeometryTolerance &&
           inner.min.y >= outer.min.y - kGeometryTolerance &&
           inner.max.x <= outer.max.x + kGeometryTolerance &&
           inner.max.y <= outer.max.y + kGeometryTolerance;
}

[[nodiscard]] auto ResolveColor(const dgui::Context& context, ui_theme::ColorRole role)
    -> Result<dgui::Color> {
    return context.ResolveColor(role);
}

[[nodiscard]] auto ValidateRegions(const StructuredModalDesc& desc) -> Result<void> {
    if (!desc.id.IsValid() || desc.title.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "StructuredModal requires a stable id and title",
                                 ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.modalRect) ||
        !dgui::IsFiniteNonEmptyRect(desc.headerRect) ||
        !dgui::IsFiniteNonEmptyRect(desc.bodyRect) ||
        !dgui::IsFiniteNonEmptyRect(desc.footerRect) || !std::isfinite(desc.headerDividerOffsetY)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "StructuredModal requires finite non-empty regions",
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
            "StructuredModal header, body, and footer must tile the modal bounds",
            ErrorSubsystem::Editor);
    }
    if (desc.sidebarRect.has_value() && !dgui::IsFiniteNonEmptyRect(*desc.sidebarRect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "StructuredModal sidebar geometry is invalid",
                                 ErrorSubsystem::Editor);
    }
    if (desc.sidebarRect.has_value() && !Contains(desc.bodyRect, *desc.sidebarRect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "StructuredModal sidebar must stay inside the body",
                                 ErrorSubsystem::Editor);
    }
    if (desc.sidebarInsetRect.has_value() &&
        (!desc.sidebarRect.has_value() || !dgui::IsFiniteNonEmptyRect(*desc.sidebarInsetRect) ||
         !Contains(*desc.sidebarRect, *desc.sidebarInsetRect))) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "StructuredModal sidebar inset requires a containing sidebar",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto ResolveStructuredModalRegions(dgui::Rect modalRect, float headerHeight, float footerHeight)
    -> Result<StructuredModalRegions> {
    if (!dgui::IsFiniteNonEmptyRect(modalRect) || !std::isfinite(headerHeight) ||
        !std::isfinite(footerHeight) || headerHeight <= 0.0F || footerHeight <= 0.0F) {
        return Result<StructuredModalRegions>::Err(
            ErrorCode::InvalidData,
            "StructuredModal regions require a finite modal rect and positive band heights",
            ErrorSubsystem::Editor);
    }
    if (headerHeight < kCloseButtonSize) {
        return Result<StructuredModalRegions>::Err(
            ErrorCode::InvalidData, "StructuredModal header cannot fit the close action",
            ErrorSubsystem::Editor);
    }
    if (headerHeight + footerHeight >= modalRect.Height()) {
        return Result<StructuredModalRegions>::Err(
            ErrorCode::InvalidData, "StructuredModal header and footer leave no body region",
            ErrorSubsystem::Editor);
    }
    const dgui::Rect headerRect{
        .min = modalRect.min,
        .max = {.x = modalRect.max.x, .y = modalRect.min.y + headerHeight},
    };
    const dgui::Rect footerRect{
        .min = {.x = modalRect.min.x, .y = modalRect.max.y - footerHeight},
        .max = modalRect.max,
    };
    const dgui::Rect bodyRect{
        .min = {.x = modalRect.min.x, .y = headerRect.max.y},
        .max = {.x = modalRect.max.x, .y = footerRect.min.y},
    };
    if (!dgui::IsFiniteNonEmptyRect(headerRect) || !dgui::IsFiniteNonEmptyRect(bodyRect) ||
        !dgui::IsFiniteNonEmptyRect(footerRect)) {
        return Result<StructuredModalRegions>::Err(
            ErrorCode::InvalidData, "StructuredModal tiled regions must be finite and non-empty",
            ErrorSubsystem::Editor);
    }
    return Result<StructuredModalRegions>::Ok({
        .headerRect = headerRect,
        .bodyRect = bodyRect,
        .footerRect = footerRect,
    });
}

auto ResolveStructuredModalGeometry(const StructuredModalDesc& desc)
    -> Result<StructuredModalGeometry> {
    DUCT_TRY(ValidateRegions(desc));
    const float closeTop =
        desc.headerRect.min.y + (desc.headerRect.Height() - kCloseButtonSize) * 0.5F;
    const dgui::Rect closeButtonRect{
        .min = {.x = desc.headerRect.max.x - kCloseButtonRightInset - kCloseButtonSize,
                .y = closeTop},
        .max = {.x = desc.headerRect.max.x - kCloseButtonRightInset,
                .y = closeTop + kCloseButtonSize},
    };
    const dgui::Rect titleRect{
        .min = {.x = desc.headerRect.min.x + kTitleInsetX, .y = desc.headerRect.min.y},
        .max = {.x = closeButtonRect.min.x - kTitleToCloseGap, .y = desc.headerRect.max.y},
    };
    if (!dgui::IsFiniteNonEmptyRect(titleRect)) {
        return Result<StructuredModalGeometry>::Err(
            ErrorCode::InvalidData, "StructuredModal header cannot fit title and close action",
            ErrorSubsystem::Editor);
    }
    return Result<StructuredModalGeometry>::Ok({
        .titleRect = titleRect,
        .closeButtonRect = closeButtonRect,
    });
}

auto StructuredModal(const dgui::Context& context, dgui::Canvas& canvas,
                     const StructuredModalDesc& desc) -> Result<StructuredModalResult> {
    DUCT_TRY(detail::ValidateContext(context, "StructuredModal"));
    DUCT_TRY_ASSIGN(auto geometry, ResolveStructuredModalGeometry(desc));
    DUCT_TRY_ASSIGN(auto modal, ResolveColor(context, ui_theme::ColorRole::SurfaceModal));
    DUCT_TRY_ASSIGN(auto header, ResolveColor(context, ui_theme::ColorRole::SurfaceModalHeader));
    DUCT_TRY_ASSIGN(auto footer, ResolveColor(context, ui_theme::ColorRole::SurfaceModalFooter));
    DUCT_TRY_ASSIGN(auto divider, ResolveColor(context, ui_theme::ColorRole::Divider));
    DUCT_TRY_ASSIGN(auto text, ResolveColor(context, ui_theme::ColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto heading, context.ResolveFont(desc.titleFontRole));

    DUCT_TRY_ASSIGN(auto layoutScale, context.LayoutScale());
    DUCT_TRY_ASSIGN(auto border, ResolveColor(context, ui_theme::ColorRole::Border));
    const float r = kModalRounding * layoutScale.Value();
    DUCT_TRY(canvas.AddRectFilled(desc.modalRect.min, desc.modalRect.max, modal, r));
    DUCT_TRY(canvas.AddRectFilled(desc.headerRect.min, desc.headerRect.max, header, r));
    DUCT_TRY(canvas.AddRectFilled({desc.headerRect.min.x, desc.headerRect.max.y - r},
                                  desc.headerRect.max, header));
    DUCT_TRY(canvas.AddRectFilled(desc.bodyRect.min, desc.bodyRect.max, modal));
    if (desc.sidebarRect) {
        DUCT_TRY_ASSIGN(auto sidebar,
                        ResolveColor(context, ui_theme::ColorRole::SurfaceModalSidebar));
        DUCT_TRY(canvas.AddRectFilled(desc.sidebarRect->min, desc.sidebarRect->max, sidebar));
    }
    if (desc.sidebarInsetRect) {
        DUCT_TRY_ASSIGN(auto inset,
                        ResolveColor(context, ui_theme::ColorRole::SurfaceModalSidebarInset));
        DUCT_TRY(
            canvas.AddRectFilled(desc.sidebarInsetRect->min, desc.sidebarInsetRect->max, inset, r));
    }
    DUCT_TRY(canvas.AddRectFilled(desc.footerRect.min, desc.footerRect.max, footer, r));
    DUCT_TRY(canvas.AddRectFilled(
        desc.footerRect.min,
        {desc.footerRect.max.x, std::min(desc.footerRect.max.y, desc.footerRect.min.y + r)},
        footer));
    const float headerY = desc.headerRect.max.y + desc.headerDividerOffsetY;
    DUCT_TRY(canvas.AddLine({desc.headerRect.min.x, headerY}, {desc.headerRect.max.x, headerY},
                            divider, 1.0F));
    DUCT_TRY(canvas.AddLine(desc.footerRect.min, {desc.footerRect.max.x, desc.footerRect.min.y},
                            divider, 1.0F));
    if (desc.sidebarRect)
        DUCT_TRY(canvas.AddLine({desc.sidebarRect->max.x, desc.sidebarRect->min.y},
                                desc.sidebarRect->max, divider, 1.0F));
    DUCT_TRY(canvas.AddRect(desc.modalRect.min, desc.modalRect.max, border, r, 1.0F));

    DUCT_TRY_ASSIGN(auto titleSize, canvas.MeasureText(heading, desc.title));
    const dgui::Vec2 titlePosition{
        .x = geometry.titleRect.min.x,
        .y = geometry.titleRect.min.y + (geometry.titleRect.Height() - titleSize.y) * 0.5F - 1.0F,
    };
    DUCT_TRY(canvas.AddTextClipped(heading, titlePosition, text, desc.title, geometry.titleRect.min,
                                   geometry.titleRect.max));

    constexpr ActionSemantics kCloseSemantics{.role = ActionRole::Utility};
    static_assert(IsValid(kCloseSemantics));
    DUCT_TRY_ASSIGN(auto close, Button(context, canvas,
                                       {
                                           .id = desc.id,
                                           .rect = geometry.closeButtonRect,
                                           .kind = ButtonKind::ModalClose,
                                           .semantics = kCloseSemantics,
                                           .presentation = ButtonPresentation::Icon,
                                           .iconRole = ui_theme::EditorIconRole::ChromeClose,
                                           .scale = layoutScale,
                                       }));
    return Result<StructuredModalResult>::Ok({
        .geometry = geometry,
        .closeClicked = close.clicked,
    });
}

} // namespace duct::editor_widgets
