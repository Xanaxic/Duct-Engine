#include "engine/ui/editor_widgets/duct_window_chrome.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto OffsetRect(const WindowChromeRect& rect, dgui::Vec2 origin) -> dgui::Rect {
    return dgui::Rect{
        .min = dgui::Vec2{.x = origin.x + rect.x, .y = origin.y + rect.y},
        .max =
            dgui::Vec2{.x = origin.x + rect.x + rect.width, .y = origin.y + rect.y + rect.height},
    };
}

[[nodiscard]] auto IsButtonKindValid(WindowChromeButtonKind kind) noexcept -> bool {
    switch (kind) {
    case WindowChromeButtonKind::ProjectManager:
    case WindowChromeButtonKind::MainWindow:
    case WindowChromeButtonKind::ToolWindow:
        return true;
    }
    return false;
}

[[nodiscard]] auto IsButtonRoleValid(WindowChromeButtonRole role) noexcept -> bool {
    switch (role) {
    case WindowChromeButtonRole::Minimize:
    case WindowChromeButtonRole::ToggleMaximize:
    case WindowChromeButtonRole::Close:
        return true;
    }
    return false;
}

[[nodiscard]] auto ValidateButtonDesc(const WindowChromeButtonDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "WindowChromeButton requires a stable ID",
                                 ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WindowChromeButton requires finite non-empty geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!IsButtonKindValid(desc.kind) || !IsButtonRoleValid(desc.role)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WindowChromeButton kind or role is invalid",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale.Value()) || desc.scale.Value() <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WindowChromeButton requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto IconForRole(const WindowChromeButtonDesc& desc) -> ui_theme::EditorIconRole {
    switch (desc.role) {
    case WindowChromeButtonRole::Minimize:
        return ui_theme::EditorIconRole::ChromeMinimize;
    case WindowChromeButtonRole::ToggleMaximize:
        return desc.maximized ? ui_theme::EditorIconRole::ChromeUnmaximize
                              : ui_theme::EditorIconRole::ChromeMaximize;
    case WindowChromeButtonRole::Close:
        return ui_theme::EditorIconRole::ChromeClose;
    }
    return ui_theme::EditorIconRole::ChromeClose;
}

[[nodiscard]] auto ResolveThemeColor(const dgui::Context& context, ui_theme::ColorRole role)
    -> Result<dgui::Color> {
    return context.ResolveColor(role);
}

} // namespace

auto WindowChromeButtonStrip(const WindowChromeButtonStripDesc& desc)
    -> Result<WindowChromeButtonStripResult> {
    if (desc.logicalWidth == 0) {
        return Result<WindowChromeButtonStripResult>::Err(
            ErrorCode::InvalidData, "WindowChromeButtonStrip requires non-zero width",
            duct::ErrorSubsystem::Editor);
    }
    if (desc.titleBarHeight <= 0 || desc.buttonWidth <= 0) {
        return Result<WindowChromeButtonStripResult>::Err(
            ErrorCode::InvalidData, "WindowChromeButtonStrip requires positive button metrics",
            duct::ErrorSubsystem::Editor);
    }
    const float width = static_cast<float>(desc.logicalWidth);
    const float height = static_cast<float>(desc.titleBarHeight);
    const float requestedButtonWidth = static_cast<float>(desc.buttonWidth);
    const float stripWidth = std::min(width, requestedButtonWidth * 3.0F);
    const float buttonWidth = stripWidth / 3.0F;
    const float stripX = width - stripWidth;

    const WindowChromeRect titleBar{.x = 0.0F, .y = 0.0F, .width = width, .height = height};
    const WindowChromeRect strip{.x = stripX, .y = 0.0F, .width = stripWidth, .height = height};
    const WindowChromeRect minimize{.x = stripX, .y = 0.0F, .width = buttonWidth, .height = height};
    const WindowChromeRect maximize{
        .x = stripX + buttonWidth, .y = 0.0F, .width = buttonWidth, .height = height};
    const WindowChromeRect close{
        .x = stripX + (buttonWidth * 2.0F), .y = 0.0F, .width = buttonWidth, .height = height};

    // Painting is owned by DGUI.  This widget retains only the stable geometry
    // contract consumed by the window/chrome controller.
    return Result<WindowChromeButtonStripResult>::Ok(WindowChromeButtonStripResult{
        .titleBarRect = titleBar,
        .buttonStripRect = strip,
        .minimizeButtonRect = minimize,
        .maximizeButtonRect = maximize,
        .closeButtonRect = close,
    });
}

auto WindowChromeButton(const dgui::Context& context, dgui::Canvas& canvas,
                        const WindowChromeButtonDesc& desc) -> Result<WindowChromeButtonResult> {
    DUCT_TRY(ValidateButtonDesc(desc));
    DUCT_TRY(detail::ValidateContext(context, "WindowChromeButton"));
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<WindowChromeButtonResult>::Err(
            ErrorCode::InvalidState, "WindowChromeButton canvas belongs to another frame",
            ErrorSubsystem::Editor);
    }

    DUCT_TRY(detail::ValidateIconRole(context, IconForRole(desc), "WindowChromeButton"));
    DUCT_TRY_ASSIGN(auto interaction, canvas.HitTarget(dgui::HitTargetDesc{
                                          .id = desc.id,
                                          .rect = desc.rect,
                                          .disabled = !desc.interactionEnabled,
                                      }));

    if (desc.kind != WindowChromeButtonKind::ToolWindow) {
        if (interaction.hovered) {
            const auto hoverRole = desc.role == WindowChromeButtonRole::Close
                                       ? ui_theme::ColorRole::DangerHovered
                                       : ui_theme::ColorRole::SurfaceControlHover;
            DUCT_TRY_ASSIGN(auto hoverColor, ResolveThemeColor(context, hoverRole));
            DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, hoverColor));
        }
        DUCT_TRY(dgui::DrawIcon(
            context, IconForRole(desc),
            dgui::CenterInRect(desc.rect,
                               {.x = 20.0F * desc.scale.Value(), .y = 20.0F * desc.scale.Value()}),
            interaction.hovered ? dgui::TextRole::Primary : dgui::TextRole::Secondary));
    } else {
        const bool close = desc.role == WindowChromeButtonRole::Close;
        if (interaction.hovered) {
            DUCT_TRY_ASSIGN(
                auto hoverColor,
                ResolveThemeColor(context, close ? ui_theme::ColorRole::DangerHovered
                                                 : ui_theme::ColorRole::SurfaceRaisedHover));
            DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, hoverColor));
        }
        DUCT_TRY(dgui::DrawIcon(
            context, IconForRole(desc), dgui::CenterInRect(desc.rect, {.x = 14.0F, .y = 14.0F}),
            interaction.hovered ? dgui::TextRole::Primary : dgui::TextRole::Secondary));
    }
    return Result<WindowChromeButtonResult>::Ok({
        .interaction = interaction,
        .pressed = interaction.pressed,
    });
}

auto WindowChrome(const dgui::Context& context, dgui::Canvas& canvas, const WindowChromeDesc& desc)
    -> Result<WindowChromeResult> {
    DUCT_TRY(detail::ValidateContext(context, "WindowChrome"));
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<WindowChromeResult>::Err(ErrorCode::InvalidState,
                                               "WindowChrome canvas belongs to another frame",
                                               ErrorSubsystem::Editor);
    }
    if (!desc.id.IsValid()) {
        return Result<WindowChromeResult>::Err(ErrorCode::InvalidData,
                                               "WindowChrome requires a stable ID",
                                               duct::ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<WindowChromeResult>::Err(ErrorCode::InvalidData,
                                               "WindowChrome requires finite non-empty geometry",
                                               ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto geometry, WindowChromeButtonStrip(desc.strip));
    if (std::fabs(desc.rect.Width() - geometry.titleBarRect.width) > 0.01F ||
        std::fabs(desc.rect.Height() - geometry.titleBarRect.height) > 0.01F) {
        return Result<WindowChromeResult>::Err(
            ErrorCode::InvalidData, "WindowChrome geometry does not match its button strip metrics",
            ErrorSubsystem::Editor);
    }
    const dgui::Vec2 origin = desc.rect.min;
    const auto titleBar = desc.rect;
    auto titleSurface =
        dgui::DrawSurface(context, dgui::SurfaceDesc{.rect = titleBar,
                                                     .surface = dgui::SurfaceRole::PanelRaised,
                                                     .stroke = dgui::StrokeRole::Strong,
                                                     .radius = 0.0F});
    if (titleSurface.IsErr()) {
        return Result<WindowChromeResult>::Err(std::move(titleSurface).TakeError());
    }

    DUCT_TRY_ASSIGN(auto scope, dgui::IdScope::Begin(context, desc.id));
    DUCT_TRY_ASSIGN(auto layoutScale, context.LayoutScale());
    const std::array<WindowChromeRect, 3> buttonRects{{
        geometry.minimizeButtonRect,
        geometry.maximizeButtonRect,
        geometry.closeButtonRect,
    }};
    constexpr std::array<WindowChromeButtonRole, 3> buttonRoles{
        WindowChromeButtonRole::Minimize, WindowChromeButtonRole::ToggleMaximize,
        WindowChromeButtonRole::Close};
    WindowChromeAction action = WindowChromeAction::None;
    for (std::size_t index = 0; index < buttonRects.size(); ++index) {
        DUCT_TRY_ASSIGN(
            auto button,
            WindowChromeButton(context, canvas,
                               WindowChromeButtonDesc{
                                   .id = index == 0 ? dgui::Id{.value = "minimize"}
                                                    : (index == 1 ? dgui::Id{.value = "maximize"}
                                                                  : dgui::Id{.value = "close"}),
                                   .rect = OffsetRect(buttonRects[index], origin),
                                   .kind = WindowChromeButtonKind::MainWindow,
                                   .role = buttonRoles[index],
                                   .scale = layoutScale,
                               }));
        if (!button.pressed) {
            continue;
        }
        action = index == 0   ? WindowChromeAction::Minimize
                 : index == 1 ? WindowChromeAction::ToggleMaximize
                              : WindowChromeAction::Close;
    }
    DUCT_TRY(scope.End());
    return Result<WindowChromeResult>::Ok(WindowChromeResult{
        .action = action,
        .geometry = geometry,
    });
}

} // namespace duct::editor_widgets
