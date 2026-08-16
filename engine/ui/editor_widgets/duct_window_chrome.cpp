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

[[nodiscard]] auto OffsetRect(const DuctWindowChromeRect& rect, dgui::DguiVec2 origin)
    -> dgui::DguiRect {
    return dgui::DguiRect{
        .min = dgui::DguiVec2{.x = origin.x + rect.x, .y = origin.y + rect.y},
        .max = dgui::DguiVec2{.x = origin.x + rect.x + rect.width,
                              .y = origin.y + rect.y + rect.height},
    };
}

[[nodiscard]] auto IsButtonKindValid(DuctWindowChromeButtonKind kind) noexcept -> bool {
    switch (kind) {
    case DuctWindowChromeButtonKind::ProjectManager:
    case DuctWindowChromeButtonKind::MainWindow:
    case DuctWindowChromeButtonKind::SecondaryWindow:
        return true;
    }
    return false;
}

[[nodiscard]] auto IsButtonRoleValid(DuctWindowChromeButtonRole role) noexcept -> bool {
    switch (role) {
    case DuctWindowChromeButtonRole::Minimize:
    case DuctWindowChromeButtonRole::MaximizeOrRestore:
    case DuctWindowChromeButtonRole::ReturnAll:
    case DuctWindowChromeButtonRole::Close:
        return true;
    }
    return false;
}

[[nodiscard]] auto ValidateButtonDesc(const DuctWindowChromeButtonDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctWindowChromeButton requires a stable ID",
                                 ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctWindowChromeButton requires finite non-empty geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!IsButtonKindValid(desc.kind) || !IsButtonRoleValid(desc.role)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctWindowChromeButton kind or role is invalid",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind == DuctWindowChromeButtonKind::MainWindow &&
        desc.role == DuctWindowChromeButtonRole::ReturnAll) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctWindowChromeButton ReturnAll requires SecondaryWindow",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind == DuctWindowChromeButtonKind::ProjectManager &&
        desc.role == DuctWindowChromeButtonRole::ReturnAll) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctWindowChromeButton ReturnAll requires SecondaryWindow",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale) || desc.scale <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctWindowChromeButton requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto IconForRole(const DuctWindowChromeButtonDesc& desc) -> ui_theme::EditorIconRole {
    switch (desc.role) {
    case DuctWindowChromeButtonRole::Minimize:
        return ui_theme::EditorIconRole::ChromeMinimize;
    case DuctWindowChromeButtonRole::MaximizeOrRestore:
        return desc.maximized ? ui_theme::EditorIconRole::ChromeUnmaximize
                              : ui_theme::EditorIconRole::ChromeMaximize;
    case DuctWindowChromeButtonRole::Close:
        return ui_theme::EditorIconRole::ChromeClose;
    case DuctWindowChromeButtonRole::ReturnAll:
        break;
    }
    return ui_theme::EditorIconRole::ChromeClose;
}

[[nodiscard]] auto CenteredRect(const dgui::DguiRect& outer, float size) noexcept
    -> dgui::DguiRect {
    const float x = outer.min.x + (outer.Width() - size) * 0.5F;
    const float y = outer.min.y + (outer.Height() - size) * 0.5F;
    return dgui::DguiRect{.min = {.x = x, .y = y}, .max = {.x = x + size, .y = y + size}};
}

[[nodiscard]] auto ResolveThemeColor(const dgui::DguiContext& context, ui_theme::UiColorRole role)
    -> Result<dgui::DguiColor> {
    DUCT_TRY_ASSIGN(auto color, ui_theme::TryColor(*context.Ui()->theme, role));
    return Result<dgui::DguiColor>::Ok(dgui::PackColor(color));
}

} // namespace

auto DuctWindowChromeButtonStrip(const DuctWindowChromeButtonStripDesc& desc)
    -> Result<DuctWindowChromeButtonStripResult> {
    if (desc.logicalWidth == 0) {
        return Result<DuctWindowChromeButtonStripResult>::Err(
            ErrorCode::InvalidData, "DuctWindowChromeButtonStrip requires non-zero width",
            duct::ErrorSubsystem::Editor);
    }
    if (desc.titleBarHeight <= 0 || desc.buttonWidth <= 0) {
        return Result<DuctWindowChromeButtonStripResult>::Err(
            ErrorCode::InvalidData, "DuctWindowChromeButtonStrip requires positive button metrics",
            duct::ErrorSubsystem::Editor);
    }
    const float width = static_cast<float>(desc.logicalWidth);
    const float height = static_cast<float>(desc.titleBarHeight);
    const float requestedButtonWidth = static_cast<float>(desc.buttonWidth);
    const float stripWidth = std::min(width, requestedButtonWidth * 3.0F);
    const float buttonWidth = stripWidth / 3.0F;
    const float stripX = width - stripWidth;

    const DuctWindowChromeRect titleBar{.x = 0.0F, .y = 0.0F, .width = width, .height = height};
    const DuctWindowChromeRect strip{.x = stripX, .y = 0.0F, .width = stripWidth, .height = height};
    const DuctWindowChromeRect minimize{
        .x = stripX, .y = 0.0F, .width = buttonWidth, .height = height};
    const DuctWindowChromeRect maximize{
        .x = stripX + buttonWidth, .y = 0.0F, .width = buttonWidth, .height = height};
    const DuctWindowChromeRect close{
        .x = stripX + (buttonWidth * 2.0F), .y = 0.0F, .width = buttonWidth, .height = height};

    // Painting is owned by DGUI.  This widget retains only the stable geometry
    // contract consumed by the window/chrome controller.
    return Result<DuctWindowChromeButtonStripResult>::Ok(DuctWindowChromeButtonStripResult{
        .titleBarRect = titleBar,
        .buttonStripRect = strip,
        .minimizeButtonRect = minimize,
        .maximizeButtonRect = maximize,
        .closeButtonRect = close,
    });
}

auto DuctWindowChromeButton(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                            const DuctWindowChromeButtonDesc& desc)
    -> Result<DuctWindowChromeButtonResult> {
    DUCT_TRY(ValidateButtonDesc(desc));
    DUCT_TRY(detail::ValidateContext(context, "DuctWindowChromeButton"));
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<DuctWindowChromeButtonResult>::Err(
            ErrorCode::InvalidState, "DuctWindowChromeButton canvas belongs to another frame",
            ErrorSubsystem::Editor);
    }
    if (context.Ui()->theme == nullptr || context.Ui()->theme->Current() == nullptr) {
        return Result<DuctWindowChromeButtonResult>::Err(
            ErrorCode::InvalidData, "DuctWindowChromeButton requires an active theme",
            ErrorSubsystem::Editor);
    }

    const bool iconButton = desc.kind != DuctWindowChromeButtonKind::MainWindow &&
                            desc.role != DuctWindowChromeButtonRole::ReturnAll;
    if (iconButton) {
        DUCT_TRY(detail::ValidateIconRole(context, IconForRole(desc), "DuctWindowChromeButton"));
    }
    DUCT_TRY_ASSIGN(auto interaction,
                    canvas.HitTarget(dgui::DguiHitTargetDesc{.id = desc.id, .rect = desc.rect}));

    if (desc.kind == DuctWindowChromeButtonKind::ProjectManager) {
        if (interaction.hovered) {
            const auto hoverRole = desc.role == DuctWindowChromeButtonRole::Close
                                       ? ui_theme::UiColorRole::DangerHovered
                                       : ui_theme::UiColorRole::SurfaceControlHover;
            DUCT_TRY_ASSIGN(auto hoverColor, ResolveThemeColor(context, hoverRole));
            DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, hoverColor));
        }
        DUCT_TRY(dgui::DrawIcon(
            context, IconForRole(desc), CenteredRect(desc.rect, 20.0F * desc.scale),
            interaction.hovered ? dgui::DguiTextRole::Primary : dgui::DguiTextRole::Secondary));
    } else if (desc.kind == DuctWindowChromeButtonKind::MainWindow) {
        DUCT_TRY(dgui::DrawSurface(
            context,
            dgui::DguiSurfaceDesc{.rect = desc.rect,
                                  .surface = interaction.hovered ? dgui::DguiSurfaceRole::CardHover
                                                                 : dgui::DguiSurfaceRole::Panel,
                                  .stroke = dgui::DguiStrokeRole::Subtle,
                                  .radius = 0.0F}));
        const char* label = desc.role == DuctWindowChromeButtonRole::Minimize
                                ? "-"
                                : (desc.role == DuctWindowChromeButtonRole::Close ? "x" : "[]");
        DUCT_TRY(dgui::DrawTextClipped(context, desc.rect, dgui::DguiTextRole::Primary, label,
                                       dgui::DguiTextAlign::Center));
    } else if (desc.role == DuctWindowChromeButtonRole::ReturnAll) {
        DUCT_TRY(dgui::DrawThemeSurface(context, desc.rect,
                                        interaction.hovered
                                            ? ui_theme::UiColorRole::SurfaceRaisedHover
                                            : ui_theme::UiColorRole::SurfaceChrome,
                                        ui_theme::UiColorRole::Divider, 0.0F));
        DUCT_TRY(dgui::DrawThemeTextClipped(
            context, desc.rect, ui_theme::UiColorRole::TextSecondary, "Return All",
            dgui::DguiTextAlign::Center, ui_theme::UiFontRole::Small));
    } else {
        const bool close = desc.role == DuctWindowChromeButtonRole::Close;
        DUCT_TRY(dgui::DrawThemeSurface(context, desc.rect,
                                        interaction.hovered
                                            ? (close ? ui_theme::UiColorRole::DangerHovered
                                                     : ui_theme::UiColorRole::SurfaceRaisedHover)
                                            : ui_theme::UiColorRole::SurfaceChrome,
                                        ui_theme::UiColorRole::Divider, 0.0F));
        DUCT_TRY(dgui::DrawIcon(context, IconForRole(desc), CenteredRect(desc.rect, 14.0F),
                                dgui::DguiTextRole::Primary));
    }
    return Result<DuctWindowChromeButtonResult>::Ok({
        .interaction = interaction,
        .pressed = interaction.pressed,
    });
}

auto DuctWindowChrome(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                      const DuctWindowChromeDesc& desc) -> Result<DuctWindowChromeResult> {
    DUCT_TRY(detail::ValidateContext(context, "DuctWindowChrome"));
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<DuctWindowChromeResult>::Err(
            ErrorCode::InvalidState, "DuctWindowChrome canvas belongs to another frame",
            ErrorSubsystem::Editor);
    }
    if (!desc.id.IsValid()) {
        return Result<DuctWindowChromeResult>::Err(ErrorCode::InvalidData,
                                                   "DuctWindowChrome requires a stable ID",
                                                   duct::ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<DuctWindowChromeResult>::Err(
            ErrorCode::InvalidData, "DuctWindowChrome requires finite non-empty geometry",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto geometry, DuctWindowChromeButtonStrip(desc.strip));
    if (std::fabs(desc.rect.Width() - geometry.titleBarRect.width) > 0.01F ||
        std::fabs(desc.rect.Height() - geometry.titleBarRect.height) > 0.01F) {
        return Result<DuctWindowChromeResult>::Err(
            ErrorCode::InvalidData,
            "DuctWindowChrome geometry does not match its button strip metrics",
            ErrorSubsystem::Editor);
    }
    const dgui::DguiVec2 origin = desc.rect.min;
    const auto titleBar = desc.rect;
    auto titleSurface = dgui::DrawSurface(
        context, dgui::DguiSurfaceDesc{.rect = titleBar,
                                       .surface = dgui::DguiSurfaceRole::PanelRaised,
                                       .stroke = dgui::DguiStrokeRole::Strong,
                                       .radius = 0.0F});
    if (titleSurface.IsErr()) {
        return Result<DuctWindowChromeResult>::Err(std::move(titleSurface).TakeError());
    }

    DUCT_TRY_ASSIGN(auto scope, dgui::DguiIdScope::Begin(context, desc.id));
    const std::array<DuctWindowChromeRect, 3> buttonRects{{
        geometry.minimizeButtonRect,
        geometry.maximizeButtonRect,
        geometry.closeButtonRect,
    }};
    constexpr std::array<DuctWindowChromeButtonRole, 3> buttonRoles{
        DuctWindowChromeButtonRole::Minimize, DuctWindowChromeButtonRole::MaximizeOrRestore,
        DuctWindowChromeButtonRole::Close};
    DuctWindowChromeAction action = DuctWindowChromeAction::None;
    for (std::size_t index = 0; index < buttonRects.size(); ++index) {
        DUCT_TRY_ASSIGN(auto button,
                        DuctWindowChromeButton(
                            context, canvas,
                            DuctWindowChromeButtonDesc{
                                .id = index == 0 ? dgui::DguiId{.value = "minimize"}
                                                 : (index == 1 ? dgui::DguiId{.value = "maximize"}
                                                               : dgui::DguiId{.value = "close"}),
                                .rect = OffsetRect(buttonRects[index], origin),
                                .kind = DuctWindowChromeButtonKind::MainWindow,
                                .role = buttonRoles[index],
                            }));
        if (!button.pressed) {
            continue;
        }
        action = index == 0   ? DuctWindowChromeAction::Minimize
                 : index == 1 ? DuctWindowChromeAction::MaximizeOrRestore
                              : DuctWindowChromeAction::Close;
    }
    DUCT_TRY(scope.End());
    return Result<DuctWindowChromeResult>::Ok(DuctWindowChromeResult{
        .action = action,
        .geometry = geometry,
    });
}

} // namespace duct::editor_widgets
