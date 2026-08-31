#include "engine/ui/editor_widgets/duct_tool_window_chrome.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace duct::editor_widgets {

namespace {

constexpr float kChromeHorizontalPadding = 10.0F;

[[nodiscard]] auto OffsetRect(const DuctWindowChromeRect& rect, dgui::DguiVec2 origin)
    -> dgui::DguiRect {
    return dgui::DguiRect{
        .min = {.x = origin.x + rect.x, .y = origin.y + rect.y},
        .max = {.x = origin.x + rect.x + rect.width, .y = origin.y + rect.y + rect.height},
    };
}

} // namespace

auto BuildDuctToolWindowChromeLayout(const DuctToolWindowChromeLayoutDesc& desc)
    -> Result<DuctToolWindowChromeLayout> {
    if (desc.logicalWidth == 0 || desc.titleBarHeight <= 0 || desc.buttonWidth <= 0) {
        return Result<DuctToolWindowChromeLayout>::Err(
            ErrorCode::InvalidData, "Duct Tool Window chrome requires positive width and metrics",
            ErrorSubsystem::Editor);
    }
    const float width = static_cast<float>(desc.logicalWidth);
    const float height = static_cast<float>(desc.titleBarHeight);
    const float buttonWidth = static_cast<float>(desc.buttonWidth);
    float contentRight = width;
    const auto takeTrailingControl = [&]() -> std::optional<DuctWindowChromeRect> {
        if (contentRight < buttonWidth) {
            return std::nullopt;
        }
        contentRight -= buttonWidth;
        return DuctWindowChromeRect{
            .x = contentRight, .y = 0.0F, .width = buttonWidth, .height = height};
    };
    const auto close = takeTrailingControl();
    const auto maximize = takeTrailingControl();

    DuctToolWindowChromeLayout layout{
        .titleBarRect = {.x = 0.0F, .y = 0.0F, .width = width, .height = height},
        .titleRect = std::nullopt,
        .maximizeButtonRect = maximize,
        .closeButtonRect = close,
    };

    const float titleWidth = (std::max)(0.0F, contentRight - kChromeHorizontalPadding * 2.0F);
    if (titleWidth > 0.0F) {
        layout.titleRect = DuctWindowChromeRect{
            .x = kChromeHorizontalPadding, .y = 0.0F, .width = titleWidth, .height = height};
    }
    return Result<DuctToolWindowChromeLayout>::Ok(std::move(layout));
}

auto ResolveDuctToolWindowChromeVisualRoles(bool active) noexcept
    -> DuctToolWindowChromeVisualRoles {
    return DuctToolWindowChromeVisualRoles{
        .background = ui_theme::UiColorRole::SurfaceChrome,
        .title = active ? ui_theme::UiColorRole::TextPrimary : ui_theme::UiColorRole::TextSecondary,
        .divider = ui_theme::UiColorRole::Divider,
    };
}

auto DuctToolWindowChrome(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                          const DuctToolWindowChromeDesc& desc)
    -> Result<DuctToolWindowChromeResult> {
    DUCT_TRY(detail::ValidateContext(context, "DuctToolWindowChrome"));
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<DuctToolWindowChromeResult>::Err(
            ErrorCode::InvalidState, "DuctToolWindowChrome canvas belongs to another frame",
            ErrorSubsystem::Editor);
    }
    if (!desc.id.IsValid() || desc.title.empty() || !dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<DuctToolWindowChromeResult>::Err(
            ErrorCode::InvalidState,
            "Duct Tool Window chrome requires ID, title and finite geometry",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto layout, BuildDuctToolWindowChromeLayout(desc.layout));
    if (std::fabs(desc.rect.Width() - layout.titleBarRect.width) > 0.01F ||
        std::fabs(desc.rect.Height() - layout.titleBarRect.height) > 0.01F) {
        return Result<DuctToolWindowChromeResult>::Err(
            ErrorCode::InvalidData,
            "Duct Tool Window chrome geometry does not match its layout metrics",
            ErrorSubsystem::Editor);
    }
    const auto origin = desc.rect.min;
    const auto roles = ResolveDuctToolWindowChromeVisualRoles(desc.active);
    const auto& geometry = layout;
    DUCT_TRY(dgui::DrawThemeSurface(context, desc.rect, roles.background, roles.divider, 0.0F));
    if (geometry.titleRect.has_value()) {
        DUCT_TRY(dgui::DrawThemeTextClipped(context, OffsetRect(*geometry.titleRect, origin),
                                            roles.title, std::string(desc.title).c_str(),
                                            dgui::DguiTextAlign::Left));
    }
    DUCT_TRY_ASSIGN(auto scope, dgui::DguiIdScope::Begin(context, desc.id));
    DUCT_TRY_ASSIGN(auto layoutScale, context.LayoutScale());
    DuctToolWindowChromeAction action = DuctToolWindowChromeAction::None;
    const auto handle = [&](dgui::DguiId id, const DuctWindowChromeRect& rect,
                            DuctWindowChromeButtonRole role,
                            DuctToolWindowChromeAction pressedAction) -> Result<void> {
        DUCT_TRY_ASSIGN(auto button,
                        DuctWindowChromeButton(context, canvas,
                                               DuctWindowChromeButtonDesc{
                                                   .id = id,
                                                   .rect = OffsetRect(rect, origin),
                                                   .kind = DuctWindowChromeButtonKind::ToolWindow,
                                                   .role = role,
                                                   .maximized = desc.maximized,
                                                   .scale = layoutScale,
                                               }));
        if (button.pressed) {
            action = pressedAction;
        }
        return Result<void>::Ok();
    };

    if (geometry.maximizeButtonRect.has_value()) {
        auto maximize = handle({.value = "maximize"}, *geometry.maximizeButtonRect,
                               DuctWindowChromeButtonRole::MaximizeOrRestore,
                               DuctToolWindowChromeAction::MaximizeOrRestore);
        if (maximize.IsErr()) {
            return Result<DuctToolWindowChromeResult>::Err(std::move(maximize).TakeError());
        }
    }
    if (geometry.closeButtonRect.has_value()) {
        auto close = handle({.value = "close"}, *geometry.closeButtonRect,
                            DuctWindowChromeButtonRole::Close, DuctToolWindowChromeAction::Close);
        if (close.IsErr()) {
            return Result<DuctToolWindowChromeResult>::Err(std::move(close).TakeError());
        }
    }
    DUCT_TRY(scope.End());
    return Result<DuctToolWindowChromeResult>::Ok({
        .action = action,
        .layout = geometry,
    });
}

} // namespace duct::editor_widgets
