#include "engine/ui/editor_widgets/duct_panel_shell.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cmath>
#include <cstdint>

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
    dgui::Color toolbar = 0;
    dgui::Color textSecondary = 0;
    dgui::Color muted = 0;
};

[[nodiscard]] auto Scale(const PanelHeaderDesc& desc, float value) noexcept -> float {
    return value * desc.scale.Value();
}

[[nodiscard]] auto ValidateDesc(const PanelHeaderDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PanelHeader requires a stable control id",
                                 ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PanelHeader requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind != PanelHeaderKind::Inspector &&
        desc.kind != PanelHeaderKind::Workspace) {
        return Result<void>::Err(ErrorCode::InvalidData, "PanelHeader kind is out of range",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale.Value()) || desc.scale.Value() <= 0.0F ||
        desc.scale.Value() > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PanelHeader requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind == PanelHeaderKind::Inspector && desc.title.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PanelHeader Inspector requires a title",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveStyle(const dgui::Context& context) -> Result<ResolvedHeaderStyle> {
    DUCT_TRY(detail::ValidateContext(context, "PanelHeader"));
    DUCT_TRY(
        detail::ValidateIconRole(context, ui_theme::EditorIconRole::EditorMore, "PanelHeader"));
    DUCT_TRY_ASSIGN(auto titleFont, context.ResolveFont(ui_theme::UiFontRole::PanelTitle));
    DUCT_TRY_ASSIGN(auto toolbar, context.ResolveColor(ui_theme::UiColorRole::SurfaceToolbar));
    DUCT_TRY_ASSIGN(auto textSecondary, context.ResolveColor(ui_theme::UiColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(auto muted, context.ResolveColor(ui_theme::UiColorRole::TextDisabled));
    return Result<ResolvedHeaderStyle>::Ok({
        .titleFont = titleFont,
        .toolbar = toolbar,
        .textSecondary = textSecondary,
        .muted = muted,
    });
}

[[nodiscard]] auto DrawChrome(dgui::Canvas& canvas, const PanelHeaderDesc& desc,
                              const ResolvedHeaderStyle& style) -> Result<void> {
    return canvas.AddRectFilled(desc.rect.min, desc.rect.max, style.toolbar,
                                Scale(desc, kRounding));
}

[[nodiscard]] auto DrawTitle(dgui::Canvas& canvas, const PanelHeaderDesc& desc,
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

[[nodiscard]] auto DrawMore(dgui::Canvas& canvas, const PanelHeaderDesc& desc,
                            const ResolvedHeaderStyle& style) -> Result<void> {
    return canvas.AddIcon(ui_theme::EditorIconRole::EditorMore,
                          {.x = desc.rect.max.x - Scale(desc, kMoreMinX),
                           .y = desc.rect.min.y + Scale(desc, kMoreMinY)},
                          {.x = desc.rect.max.x - Scale(desc, kMoreMaxX),
                           .y = desc.rect.min.y + Scale(desc, kMoreMaxY)},
                          style.muted);
}

} // namespace

auto DrawHeaderDropShadow(const dgui::Context& context, dgui::Canvas& canvas,
                              const HeaderDropShadowDesc& desc) -> Result<void> {
    DUCT_TRY(detail::ValidateContext(context, "DuctHeaderDropShadow"));
    if (!dgui::IsFiniteNonEmptyRect(desc.headerRect) || !std::isfinite(desc.scale.Value()) ||
        desc.scale.Value() <= 0.0F || desc.scale.Value() > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctHeaderDropShadow requires finite ordered geometry and scale",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto shadow, context.ResolveColor(ui_theme::UiColorRole::NavigationShadow));
    const auto rect = dgui::SnapRectToFramebufferPixelGrid(
        {.min = {.x = desc.headerRect.min.x, .y = desc.headerRect.max.y},
         .max = {.x = desc.headerRect.max.x,
                 .y = desc.headerRect.max.y + desc.scale.Value() * kHeaderShadowHeight}},
        canvas.FramebufferScale());
    const dgui::Color near = dgui::WithAlpha(shadow, kHeaderShadowAlpha);
    const dgui::Color transparent = dgui::WithAlpha(shadow, 0);
    return canvas.AddRectFilledMultiColor(rect.min, rect.max, near, near, transparent, transparent);
}

auto PanelHeader(const dgui::Context& context, dgui::Canvas& canvas,
                     const PanelHeaderDesc& desc) -> Result<PanelHeaderResult> {
    DUCT_TRY(ValidateDesc(desc));
    DUCT_TRY_ASSIGN(const auto style, ResolveStyle(context));
    DUCT_TRY(DrawChrome(canvas, desc, style));
    DUCT_TRY(DrawTitle(canvas, desc, style));
    if (desc.kind == PanelHeaderKind::Inspector) {
        DUCT_TRY(DrawMore(canvas, desc, style));
    }
    DUCT_TRY(
        DrawHeaderDropShadow(context, canvas, {.headerRect = desc.rect, .scale = desc.scale}));
    return Result<PanelHeaderResult>::Ok({});
}

} // namespace duct::editor_widgets
