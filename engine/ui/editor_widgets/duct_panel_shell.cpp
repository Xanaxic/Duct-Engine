#include "engine/ui/editor_widgets/duct_panel_shell.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace duct::editor_widgets {

namespace {

constexpr float kRounding = 4.0F;
constexpr float kTitleInset = 10.0F;
constexpr float kMoreMinX = 22.0F;
constexpr float kMoreMaxX = 9.0F;
constexpr float kMoreMinY = 7.0F;
constexpr float kMoreMaxY = 20.0F;
constexpr float kHeaderShadowHeight = 4.0F;
constexpr std::uint8_t kHeaderShadowAlpha = 64;

struct ResolvedHeaderStyle {
    ui_theme::UiFontBinding titleFont{};
    dgui::DguiColor toolbar = 0;
    dgui::DguiColor textSecondary = 0;
    dgui::DguiColor muted = 0;
};

[[nodiscard]] auto Scale(const DuctPanelHeaderDesc& desc, float value) noexcept -> float {
    return value * desc.scale;
}

[[nodiscard]] auto ValidateDesc(const DuctPanelHeaderDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctPanelHeader requires a stable control id",
                                 ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctPanelHeader requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind != DuctPanelHeaderKind::Inspector &&
        desc.kind != DuctPanelHeaderKind::Workspace) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctPanelHeader kind is out of range",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale) || desc.scale <= 0.0F || desc.scale > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctPanelHeader requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind == DuctPanelHeaderKind::Inspector && desc.title.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctPanelHeader Inspector requires a title",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveColor(const ui_theme::UiThemeRuntimeStore& theme,
                                ui_theme::UiColorRole role) -> Result<dgui::DguiColor> {
    DUCT_TRY_ASSIGN(auto color, ui_theme::TryColor(theme, role));
    return Result<dgui::DguiColor>::Ok(dgui::PackColor(color));
}

[[nodiscard]] auto ResolveStyle(const dgui::DguiContext& context) -> Result<ResolvedHeaderStyle> {
    DUCT_TRY(detail::ValidateContext(context, "DuctPanelHeader"));
    if (context.Ui()->theme == nullptr || context.Ui()->theme->Current() == nullptr) {
        return Result<ResolvedHeaderStyle>::Err(ErrorCode::InvalidData,
                                                "DuctPanelHeader requires an active theme",
                                                ErrorSubsystem::Editor);
    }
    const auto& theme = *context.Ui()->theme;
    DUCT_TRY(
        detail::ValidateIconRole(context, ui_theme::EditorIconRole::EditorMore, "DuctPanelHeader"));
    DUCT_TRY_ASSIGN(auto titleFont, ui_theme::TryFont(theme, ui_theme::UiFontRole::PanelTitle));
    DUCT_TRY_ASSIGN(auto toolbar, ResolveColor(theme, ui_theme::UiColorRole::SurfaceToolbar));
    DUCT_TRY_ASSIGN(auto textSecondary, ResolveColor(theme, ui_theme::UiColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(auto muted, ResolveColor(theme, ui_theme::UiColorRole::TextDisabled));
    return Result<ResolvedHeaderStyle>::Ok({
        .titleFont = titleFont,
        .toolbar = toolbar,
        .textSecondary = textSecondary,
        .muted = muted,
    });
}

[[nodiscard]] auto DrawChrome(dgui::DguiCanvas& canvas, const DuctPanelHeaderDesc& desc,
                              const ResolvedHeaderStyle& style) -> Result<void> {
    return canvas.AddRectFilled(desc.rect.min, desc.rect.max, style.toolbar,
                                Scale(desc, kRounding));
}

[[nodiscard]] auto DrawTitle(dgui::DguiCanvas& canvas, const DuctPanelHeaderDesc& desc,
                             const ResolvedHeaderStyle& style) -> Result<void> {
    if (desc.title.empty()) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto measured, canvas.MeasureText(style.titleFont, desc.title));
    return canvas.AddText(style.titleFont,
                          {.x = desc.rect.min.x + Scale(desc, kTitleInset),
                           .y = desc.rect.min.y + (desc.rect.Height() - measured.y) * 0.5F},
                          style.textSecondary, desc.title);
}

[[nodiscard]] auto DrawMore(dgui::DguiCanvas& canvas, const DuctPanelHeaderDesc& desc,
                            const ResolvedHeaderStyle& style) -> Result<void> {
    return canvas.AddIcon(ui_theme::EditorIconRole::EditorMore,
                          {.x = desc.rect.max.x - Scale(desc, kMoreMinX),
                           .y = desc.rect.min.y + Scale(desc, kMoreMinY)},
                          {.x = desc.rect.max.x - Scale(desc, kMoreMaxX),
                           .y = desc.rect.min.y + Scale(desc, kMoreMaxY)},
                          style.muted);
}

[[nodiscard]] auto DrawLeadingIcon(const dgui::DguiContext& context, ui_theme::EditorIconRole role,
                                   const char* owner) -> Result<void> {
    const float size = context.Style().metrics.rowHeight;
    auto cursor = dgui::CursorScreenPosition(context);
    if (cursor.IsErr()) {
        return duct::PropagateError(std::move(cursor).TakeError(),
                                    std::string(owner) + " cursor query failed");
    }
    const dgui::DguiRect rect{
        .min = cursor.Unwrap(),
        .max = dgui::DguiVec2{.x = cursor.Unwrap().x + size, .y = cursor.Unwrap().y + size},
    };
    auto icon = dgui::DrawIcon(context, role, rect, dgui::DguiTextRole::Secondary);
    if (icon.IsErr()) {
        return duct::PropagateError(std::move(icon).TakeError(),
                                    std::string(owner) + " icon draw failed");
    }
    auto dummy = dgui::Dummy(context, dgui::DguiVec2{.x = size, .y = size});
    if (dummy.IsErr()) {
        return dummy;
    }
    auto sameLine = dgui::NextInlineItem(context);
    if (sameLine.IsErr()) {
        return sameLine;
    }
    return Result<void>::Ok();
}

} // namespace

auto DrawDuctHeaderDropShadow(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                              const DuctHeaderDropShadowDesc& desc) -> Result<void> {
    DUCT_TRY(detail::ValidateContext(context, "DuctHeaderDropShadow"));
    if (!dgui::IsFiniteNonEmptyRect(desc.headerRect) || !std::isfinite(desc.scale) ||
        desc.scale <= 0.0F || desc.scale > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctHeaderDropShadow requires finite ordered geometry and scale",
                                 ErrorSubsystem::Editor);
    }
    if (context.Ui()->theme == nullptr || context.Ui()->theme->Current() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctHeaderDropShadow requires an active theme",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto shadow,
                    ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::NavigationShadow));
    const auto rect = dgui::SnapRectToFramebufferPixelGrid(
        {.min = {.x = desc.headerRect.min.x, .y = desc.headerRect.max.y},
         .max = {.x = desc.headerRect.max.x,
                 .y = desc.headerRect.max.y + desc.scale * kHeaderShadowHeight}},
        context.Ui()->scale.framebufferScale);
    const dgui::DguiColor near = dgui::WithAlpha(shadow, kHeaderShadowAlpha);
    const dgui::DguiColor transparent = dgui::WithAlpha(shadow, 0);
    return canvas.AddRectFilledMultiColor(rect.min, rect.max, near, near, transparent, transparent);
}

auto DuctPanelHeader(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                     const DuctPanelHeaderDesc& desc) -> Result<DuctPanelHeaderResult> {
    DUCT_TRY(ValidateDesc(desc));
    DUCT_TRY_ASSIGN(const auto style, ResolveStyle(context));
    DUCT_TRY(DrawChrome(canvas, desc, style));
    DUCT_TRY(DrawTitle(canvas, desc, style));
    if (desc.kind == DuctPanelHeaderKind::Inspector) {
        DUCT_TRY(DrawMore(canvas, desc, style));
    }
    DUCT_TRY(DrawDuctHeaderDropShadow(context, canvas,
                                     {.headerRect = desc.rect, .scale = desc.scale}));
    return Result<DuctPanelHeaderResult>::Ok({});
}

auto DuctEmptyState(const dgui::DguiContext& context, const DuctEmptyStateDesc& desc)
    -> Result<DuctEmptyStateResult> {
    if (!desc.id.IsValid()) {
        return Result<DuctEmptyStateResult>::Err(ErrorCode::InvalidData,
                                                 "DuctEmptyState requires a stable DGUI id",
                                                 duct::ErrorSubsystem::Editor);
    }
    auto title = detail::ValidateStableLabel(desc.title, "DuctEmptyState");
    if (title.IsErr()) {
        return Result<DuctEmptyStateResult>::Err(std::move(title).TakeError());
    }
    auto size = detail::ValidateNonNegativeSize(desc.width, "DuctEmptyState");
    if (size.IsErr()) {
        return Result<DuctEmptyStateResult>::Err(std::move(size).TakeError());
    }
    if (desc.hasIcon) {
        auto icon = detail::ValidateIconRole(context, desc.iconRole, "DuctEmptyState");
        if (icon.IsErr()) {
            return Result<DuctEmptyStateResult>::Err(std::move(icon).TakeError());
        }
    }
    if (desc.primaryAction != nullptr) {
        auto valid = detail::ValidateAction(context, *desc.primaryAction, "DuctEmptyState");
        if (valid.IsErr()) {
            return Result<DuctEmptyStateResult>::Err(std::move(valid).TakeError());
        }
    }
    if (desc.secondaryAction != nullptr) {
        auto valid = detail::ValidateAction(context, *desc.secondaryAction, "DuctEmptyState");
        if (valid.IsErr()) {
            return Result<DuctEmptyStateResult>::Err(std::move(valid).TakeError());
        }
    }

    auto validContext = detail::ValidateContext(context, "DuctEmptyState");
    if (validContext.IsErr()) {
        return Result<DuctEmptyStateResult>::Err(std::move(validContext).TakeError());
    }
    auto idScope = dgui::DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DuctEmptyStateResult>::Err(std::move(idScope).TakeError());
    }
    auto scope = std::move(idScope).Unwrap();

    if (desc.hasIcon) {
        auto drawnIcon = DrawLeadingIcon(context, desc.iconRole, "DuctEmptyState");
        if (drawnIcon.IsErr()) {
            return Result<DuctEmptyStateResult>::Err(std::move(drawnIcon).TakeError());
        }
    }

    auto card = dgui::Card(context, dgui::DguiCardDesc{
                                        .id = dgui::DguiId{.value = "card"},
                                        .label = desc.title,
                                        .detail = desc.detail,
                                        .width = desc.width,
                                        .height = context.Style().metrics.rowHeight * 2.4F,
                                    });
    if (card.IsErr()) {
        return Result<DuctEmptyStateResult>::Err(std::move(card).TakeError());
    }

    DuctWidgetActionId clicked{};
    if (desc.primaryAction != nullptr) {
        auto primary = detail::DrawActionButton(context, *desc.primaryAction, "DuctEmptyState");
        if (primary.IsErr()) {
            return Result<DuctEmptyStateResult>::Err(std::move(primary).TakeError());
        }
        if (primary.Unwrap()) {
            clicked = desc.primaryAction->actionId;
        }
    }
    if (desc.secondaryAction != nullptr) {
        if (desc.primaryAction != nullptr) {
            auto sameLine = dgui::NextInlineItem(context);
            if (sameLine.IsErr()) {
                return Result<DuctEmptyStateResult>::Err(std::move(sameLine).TakeError());
            }
        }
        auto secondary = detail::DrawActionButton(context, *desc.secondaryAction, "DuctEmptyState");
        if (secondary.IsErr()) {
            return Result<DuctEmptyStateResult>::Err(std::move(secondary).TakeError());
        }
        if (secondary.Unwrap()) {
            clicked = desc.secondaryAction->actionId;
        }
    }

    auto endScope = scope.End();
    if (endScope.IsErr()) {
        return Result<DuctEmptyStateResult>::Err(std::move(endScope).TakeError());
    }
    return Result<DuctEmptyStateResult>::Ok(DuctEmptyStateResult{.clickedActionId = clicked});
}

} // namespace duct::editor_widgets
