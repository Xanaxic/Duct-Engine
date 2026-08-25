#include "engine/ui/editor_widgets/duct_secondary_window_chrome.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <utility>

namespace duct::editor_widgets {

namespace {

constexpr float kMinimumCaptionWidth = 120.0F;
constexpr float kChromeHorizontalPadding = 12.0F;
constexpr float kChromeTitleWidth = 180.0F;

[[nodiscard]] auto OffsetRect(const DuctWindowChromeRect& rect, dgui::DguiVec2 origin)
    -> dgui::DguiRect {
    return dgui::DguiRect{
        .min = {.x = origin.x + rect.x, .y = origin.y + rect.y},
        .max = {.x = origin.x + rect.x + rect.width, .y = origin.y + rect.y + rect.height},
    };
}

} // namespace

auto BuildDuctSecondaryWindowChromeLayout(const DuctSecondaryWindowChromeLayoutDesc& desc)
    -> Result<DuctSecondaryWindowChromeLayout> {
    if (desc.logicalWidth == 0 || desc.titleBarHeight <= 0 || desc.buttonWidth <= 0) {
        return Result<DuctSecondaryWindowChromeLayout>::Err(
            ErrorCode::InvalidData,
            "Duct secondary window chrome requires positive width and metrics",
            ErrorSubsystem::Editor);
    }
    switch (desc.kind) {
    case DuctSecondaryWindowChromeKind::Workspace:
    case DuctSecondaryWindowChromeKind::Tool:
        break;
    default:
        return Result<DuctSecondaryWindowChromeLayout>::Err(
            ErrorCode::InvalidData, "Duct secondary window chrome kind is invalid",
            ErrorSubsystem::Editor);
    }

    const float width = static_cast<float>(desc.logicalWidth);
    const float height = static_cast<float>(desc.titleBarHeight);
    const float buttonWidth = static_cast<float>(desc.buttonWidth);
    const float stripWidth = buttonWidth * 3.0F;
    if (width < stripWidth + kMinimumCaptionWidth) {
        return Result<DuctSecondaryWindowChromeLayout>::Err(
            ErrorCode::InvalidData,
            "Duct secondary window chrome cannot fit caption and window controls",
            ErrorSubsystem::Editor);
    }

    const float stripX = width - stripWidth;
    const DuctWindowChromeRect firstButton{
        .x = stripX, .y = 0.0F, .width = buttonWidth, .height = height};
    const DuctWindowChromeRect maximize{
        .x = stripX + buttonWidth, .y = 0.0F, .width = buttonWidth, .height = height};
    const DuctWindowChromeRect close{
        .x = stripX + buttonWidth * 2.0F, .y = 0.0F, .width = buttonWidth, .height = height};
    const float titleWidth = std::min(kChromeTitleWidth, stripX - kChromeHorizontalPadding);
    const float contextX = kChromeHorizontalPadding + titleWidth;
    DuctSecondaryWindowChromeLayout layout{
        .kind = desc.kind,
        .titleBarRect = {.x = 0.0F, .y = 0.0F, .width = width, .height = height},
        .titleRect = {.x = kChromeHorizontalPadding,
                      .y = 0.0F,
                      .width = titleWidth,
                      .height = height},
        .contextRect = {.x = contextX,
                        .y = 0.0F,
                        .width = std::max(0.0F, stripX - contextX),
                        .height = height},
        .returnAllButtonRect = std::nullopt,
        .minimizeButtonRect = std::nullopt,
        .maximizeButtonRect = maximize,
        .closeButtonRect = close,
    };
    if (desc.kind == DuctSecondaryWindowChromeKind::Workspace) {
        layout.minimizeButtonRect = firstButton;
    } else {
        layout.returnAllButtonRect = firstButton;
    }
    return Result<DuctSecondaryWindowChromeLayout>::Ok(std::move(layout));
}

auto ResolveDuctSecondaryWindowChromeVisualRoles(bool active) noexcept
    -> DuctSecondaryWindowChromeVisualRoles {
    return DuctSecondaryWindowChromeVisualRoles{
        .background = ui_theme::UiColorRole::SurfaceChrome,
        .title = active ? ui_theme::UiColorRole::TextPrimary : ui_theme::UiColorRole::TextSecondary,
        .context = ui_theme::UiColorRole::TextSecondary,
        .divider = ui_theme::UiColorRole::Divider,
    };
}

auto DuctSecondaryWindowChrome(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                               const DuctSecondaryWindowChromeDesc& desc)
    -> Result<DuctSecondaryWindowChromeResult> {
    DUCT_TRY(detail::ValidateContext(context, "DuctSecondaryWindowChrome"));
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<DuctSecondaryWindowChromeResult>::Err(
            ErrorCode::InvalidState, "DuctSecondaryWindowChrome canvas belongs to another frame",
            ErrorSubsystem::Editor);
    }
    if (!desc.id.IsValid() || desc.title.empty() || !dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<DuctSecondaryWindowChromeResult>::Err(
            ErrorCode::InvalidState,
            "Duct secondary window chrome requires ID, title and finite geometry",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto layout, BuildDuctSecondaryWindowChromeLayout(desc.layout));
    if (std::fabs(desc.rect.Width() - layout.titleBarRect.width) > 0.01F ||
        std::fabs(desc.rect.Height() - layout.titleBarRect.height) > 0.01F) {
        return Result<DuctSecondaryWindowChromeResult>::Err(
            ErrorCode::InvalidData,
            "Duct secondary window chrome geometry does not match its layout metrics",
            ErrorSubsystem::Editor);
    }
    const auto origin = desc.rect.min;
    const auto roles = ResolveDuctSecondaryWindowChromeVisualRoles(desc.active);
    const auto& geometry = layout;
    DUCT_TRY(dgui::DrawThemeSurface(context, desc.rect, roles.background, roles.divider, 0.0F));
    DUCT_TRY(dgui::DrawThemeTextClipped(context, OffsetRect(geometry.titleRect, origin),
                                        roles.title, std::string(desc.title).c_str(),
                                        dgui::DguiTextAlign::Left));
    if (!desc.context.empty()) {
        DUCT_TRY(dgui::DrawThemeTextClipped(context, OffsetRect(geometry.contextRect, origin),
                                            roles.context, std::string(desc.context).c_str(),
                                            dgui::DguiTextAlign::Left,
                                            ui_theme::UiFontRole::Small));
    }

    DUCT_TRY_ASSIGN(auto scope, dgui::DguiIdScope::Begin(context, desc.id));
    DUCT_TRY_ASSIGN(auto layoutScale, context.LayoutScale());
    DuctSecondaryWindowChromeAction action = DuctSecondaryWindowChromeAction::None;
    const auto handle = [&](dgui::DguiId id, const DuctWindowChromeRect& rect,
                            DuctWindowChromeButtonRole role,
                            DuctSecondaryWindowChromeAction pressedAction) -> Result<void> {
        DUCT_TRY_ASSIGN(auto button, DuctWindowChromeButton(
                                         context, canvas,
                                         DuctWindowChromeButtonDesc{
                                             .id = id,
                                             .rect = OffsetRect(rect, origin),
                                             .kind = DuctWindowChromeButtonKind::SecondaryWindow,
                                             .role = role,
                                             .maximized = desc.maximized,
                                             .scale = layoutScale,
                                         }));
        if (button.pressed) {
            action = pressedAction;
        }
        return Result<void>::Ok();
    };

    if (geometry.minimizeButtonRect.has_value()) {
        auto drawn =
            handle({.value = "minimize"}, *geometry.minimizeButtonRect,
                   DuctWindowChromeButtonRole::Minimize, DuctSecondaryWindowChromeAction::Minimize);
        if (drawn.IsErr()) {
            return Result<DuctSecondaryWindowChromeResult>::Err(std::move(drawn).TakeError());
        }
    }
    if (geometry.returnAllButtonRect.has_value()) {
        auto drawn = handle({.value = "return-all"}, *geometry.returnAllButtonRect,
                            DuctWindowChromeButtonRole::ReturnAll,
                            DuctSecondaryWindowChromeAction::ReturnAll);
        if (drawn.IsErr()) {
            return Result<DuctSecondaryWindowChromeResult>::Err(std::move(drawn).TakeError());
        }
    }
    auto maximize = handle({.value = "maximize"}, geometry.maximizeButtonRect,
                           DuctWindowChromeButtonRole::MaximizeOrRestore,
                           DuctSecondaryWindowChromeAction::MaximizeOrRestore);
    if (maximize.IsErr()) {
        return Result<DuctSecondaryWindowChromeResult>::Err(std::move(maximize).TakeError());
    }
    auto close = handle({.value = "close"}, geometry.closeButtonRect,
                        DuctWindowChromeButtonRole::Close, DuctSecondaryWindowChromeAction::Close);
    if (close.IsErr()) {
        return Result<DuctSecondaryWindowChromeResult>::Err(std::move(close).TakeError());
    }
    DUCT_TRY(scope.End());
    return Result<DuctSecondaryWindowChromeResult>::Ok({
        .action = action,
        .layout = geometry,
    });
}

} // namespace duct::editor_widgets
