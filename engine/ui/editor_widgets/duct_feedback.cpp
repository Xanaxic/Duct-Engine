#include "engine/ui/editor_widgets/duct_feedback.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>

namespace duct::editor_widgets {

auto DuctFeedbackBanner(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                        const DuctFeedbackBannerDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctFeedbackBanner requires a stable DGUI id",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctFeedbackBanner requires finite non-empty geometry",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.diagnostic.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctFeedbackBanner requires a diagnostic",
                                 duct::ErrorSubsystem::Editor);
    }
    DUCT_TRY(detail::ValidateContext(context, "DuctFeedbackBanner"));
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DuctFeedbackBanner canvas belongs to another frame",
                                 duct::ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto background, context.ResolveColor(ui_theme::UiColorRole::SurfacePopup));
    DUCT_TRY_ASSIGN(auto error, context.ResolveColor(ui_theme::UiColorRole::Error));
    DUCT_TRY_ASSIGN(auto primary, context.ResolveColor(ui_theme::UiColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto secondary, context.ResolveColor(ui_theme::UiColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(auto heading, context.ResolveFont(ui_theme::UiFontRole::Heading));
    DUCT_TRY_ASSIGN(auto body, context.ResolveFont(ui_theme::UiFontRole::Ui));
    DUCT_TRY_ASSIGN(auto scope, dgui::DguiIdScope::Begin(context, desc.id));

    constexpr float kRadius = 6.0F;
    DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, background, kRadius));
    DUCT_TRY(canvas.AddRect(desc.rect.min, desc.rect.max, error, kRadius, 1.0F));
    DUCT_TRY(canvas.AddRectFilled(desc.rect.min, {desc.rect.min.x + 4.0F, desc.rect.max.y}, error,
                                  kRadius));
    const float contentLeft = desc.rect.min.x + 20.0F;
    const float contentRight = std::max(contentLeft, desc.rect.max.x - 20.0F);
    DUCT_TRY(canvas.AddTextClipped(heading, {contentLeft, desc.rect.min.y + 18.0F}, primary,
                                   "Editor UI frame recovered", {contentLeft, desc.rect.min.y},
                                   {contentRight, desc.rect.max.y}));
    DUCT_TRY(canvas.AddTextClipped(body, {contentLeft, desc.rect.min.y + 55.0F}, secondary,
                                   desc.diagnostic, {contentLeft, desc.rect.min.y + 45.0F},
                                   {contentRight, desc.rect.max.y - 16.0F}));
    return scope.End();
}

} // namespace duct::editor_widgets
