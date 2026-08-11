#include "engine/ui/editor_widgets/duct_secondary_window_chrome.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_draw.h"

#include <algorithm>
#include <array>
#include <string>
#include <utility>

namespace duct::editor_widgets {

namespace {

constexpr float kMinimumCaptionWidth = 120.0F;
constexpr float kChromeHorizontalPadding = 12.0F;
constexpr float kChromeTitleWidth = 180.0F;
constexpr float kChromeIconSize = 14.0F;

[[nodiscard]] auto OffsetRect(const DuctWindowChromeRect& rect, dgui::DguiVec2 origin)
    -> dgui::DguiRect {
    return dgui::DguiRect{
        .min = {.x = origin.x + rect.x, .y = origin.y + rect.y},
        .max = {.x = origin.x + rect.x + rect.width, .y = origin.y + rect.y + rect.height},
    };
}

[[nodiscard]] auto CenteredIconRect(const dgui::DguiRect& rect) noexcept -> dgui::DguiRect {
    const float x = rect.min.x + (rect.Width() - kChromeIconSize) * 0.5F;
    const float y = rect.min.y + (rect.Height() - kChromeIconSize) * 0.5F;
    return dgui::DguiRect{
        .min = {.x = x, .y = y},
        .max = {.x = x + kChromeIconSize, .y = y + kChromeIconSize},
    };
}

[[nodiscard]] auto DrawChromeButton(dgui::DguiCanvas& canvas, const dgui::DguiContext& context,
                                    dgui::DguiId id, const dgui::DguiRect& rect,
                                    std::optional<ui_theme::EditorIconRole> icon,
                                    std::string_view label, bool closeButton)
    -> Result<dgui::DguiInteractionResult> {
    auto interaction = canvas.HitTarget(dgui::DguiHitTargetDesc{.id = id, .rect = rect});
    if (interaction.IsErr()) {
        return Result<dgui::DguiInteractionResult>::Err(std::move(interaction).TakeError());
    }
    const ui_theme::UiColorRole fill =
        interaction.Unwrap().hovered ? (closeButton ? ui_theme::UiColorRole::DangerHovered
                                                    : ui_theme::UiColorRole::SurfaceRaisedHover)
                                     : ui_theme::UiColorRole::SurfaceChrome;
    auto surface =
        dgui::DrawThemeSurface(context, rect, fill, ui_theme::UiColorRole::Divider, 0.0F);
    if (surface.IsErr()) {
        return Result<dgui::DguiInteractionResult>::Err(std::move(surface).TakeError());
    }
    Result<void> content =
        icon.has_value()
            ? dgui::DrawIcon(context, *icon, CenteredIconRect(rect), dgui::DguiTextRole::Primary)
            : dgui::DrawThemeTextClipped(context, rect, ui_theme::UiColorRole::TextSecondary,
                                         std::string(label).c_str(), dgui::DguiTextAlign::Center,
                                         ui_theme::UiFontRole::Small);
    if (content.IsErr()) {
        return Result<dgui::DguiInteractionResult>::Err(std::move(content).TakeError());
    }
    return interaction;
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

auto DuctSecondaryWindowChrome(dgui::DguiFrame& frame, const DuctSecondaryWindowChromeDesc& desc)
    -> Result<DuctSecondaryWindowChromeResult> {
    if (!frame.IsActive() || !desc.id.IsValid() || desc.title.empty()) {
        return Result<DuctSecondaryWindowChromeResult>::Err(
            ErrorCode::InvalidState,
            "Duct secondary window chrome requires an active frame, ID and title",
            ErrorSubsystem::Editor);
    }
    auto layout = BuildDuctSecondaryWindowChromeLayout(desc.layout);
    if (layout.IsErr()) {
        return Result<DuctSecondaryWindowChromeResult>::Err(std::move(layout).TakeError());
    }
    auto canvasResult = dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return Result<DuctSecondaryWindowChromeResult>::Err(std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    const auto origin = canvas.WindowPosition();
    const auto roles = ResolveDuctSecondaryWindowChromeVisualRoles(desc.active);
    const auto& geometry = layout.Unwrap();
    auto background =
        dgui::DrawThemeSurface(frame.Context(), OffsetRect(geometry.titleBarRect, origin),
                               roles.background, roles.divider, 0.0F);
    if (background.IsErr()) {
        return Result<DuctSecondaryWindowChromeResult>::Err(std::move(background).TakeError());
    }
    auto title = dgui::DrawThemeTextClipped(frame.Context(), OffsetRect(geometry.titleRect, origin),
                                            roles.title, std::string(desc.title).c_str(),
                                            dgui::DguiTextAlign::Left);
    if (title.IsErr()) {
        return Result<DuctSecondaryWindowChromeResult>::Err(std::move(title).TakeError());
    }
    if (!desc.context.empty()) {
        auto context =
            dgui::DrawThemeTextClipped(frame.Context(), OffsetRect(geometry.contextRect, origin),
                                       roles.context, std::string(desc.context).c_str(),
                                       dgui::DguiTextAlign::Left, ui_theme::UiFontRole::Small);
        if (context.IsErr()) {
            return Result<DuctSecondaryWindowChromeResult>::Err(std::move(context).TakeError());
        }
    }

    auto idScope = dgui::DguiIdScope::Begin(frame.Context(), desc.id);
    if (idScope.IsErr()) {
        return Result<DuctSecondaryWindowChromeResult>::Err(std::move(idScope).TakeError());
    }
    auto scope = std::move(idScope).Unwrap();
    DuctSecondaryWindowChromeAction action = DuctSecondaryWindowChromeAction::None;
    const auto handle = [&](dgui::DguiId id, const DuctWindowChromeRect& rect,
                            std::optional<ui_theme::EditorIconRole> icon, std::string_view label,
                            bool closeButton,
                            DuctSecondaryWindowChromeAction pressedAction) -> Result<void> {
        auto interaction = DrawChromeButton(canvas, frame.Context(), id, OffsetRect(rect, origin),
                                            icon, label, closeButton);
        if (interaction.IsErr()) {
            return Result<void>::Err(std::move(interaction).TakeError());
        }
        if (interaction.Unwrap().pressed) {
            action = pressedAction;
        }
        return Result<void>::Ok();
    };

    if (geometry.minimizeButtonRect.has_value()) {
        auto drawn = handle({.value = "minimize"}, *geometry.minimizeButtonRect,
                            ui_theme::EditorIconRole::ChromeMinimize, {}, false,
                            DuctSecondaryWindowChromeAction::Minimize);
        if (drawn.IsErr()) {
            return Result<DuctSecondaryWindowChromeResult>::Err(std::move(drawn).TakeError());
        }
    }
    if (geometry.returnAllButtonRect.has_value()) {
        auto drawn = handle({.value = "return-all"}, *geometry.returnAllButtonRect, std::nullopt,
                            "Return All", false, DuctSecondaryWindowChromeAction::ReturnAll);
        if (drawn.IsErr()) {
            return Result<DuctSecondaryWindowChromeResult>::Err(std::move(drawn).TakeError());
        }
    }
    auto maximize = handle({.value = "maximize"}, geometry.maximizeButtonRect,
                           desc.maximized ? ui_theme::EditorIconRole::ChromeUnmaximize
                                          : ui_theme::EditorIconRole::ChromeMaximize,
                           {}, false, DuctSecondaryWindowChromeAction::MaximizeOrRestore);
    if (maximize.IsErr()) {
        return Result<DuctSecondaryWindowChromeResult>::Err(std::move(maximize).TakeError());
    }
    auto close =
        handle({.value = "close"}, geometry.closeButtonRect, ui_theme::EditorIconRole::ChromeClose,
               {}, true, DuctSecondaryWindowChromeAction::Close);
    if (close.IsErr()) {
        return Result<DuctSecondaryWindowChromeResult>::Err(std::move(close).TakeError());
    }
    auto scopeEnd = scope.End();
    if (scopeEnd.IsErr()) {
        return Result<DuctSecondaryWindowChromeResult>::Err(std::move(scopeEnd).TakeError());
    }
    return Result<DuctSecondaryWindowChromeResult>::Ok({
        .action = action,
        .layout = geometry,
    });
}

} // namespace duct::editor_widgets
