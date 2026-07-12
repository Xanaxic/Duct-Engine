#include "engine/ui/editor_widgets/duct_window_chrome.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_draw.h"

#include <algorithm>
#include <array>
#include <string>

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

[[nodiscard]] auto DrawChromeButton(dgui::DguiCanvas& canvas, const dgui::DguiContext& context,
                                    dgui::DguiId id, dgui::DguiRect rect, const char* label)
    -> Result<dgui::DguiInteractionResult> {
    auto interaction = canvas.HitTarget(dgui::DguiHitTargetDesc{.id = id, .rect = rect});
    if (interaction.IsErr()) {
        return Result<dgui::DguiInteractionResult>::Err(interaction.GetError(),
                                                         std::string(interaction.GetMessage()));
    }
    auto surface = dgui::DrawSurface(
        context, dgui::DguiSurfaceDesc{.rect = rect,
                                       .surface = interaction.Unwrap().hovered
                                                      ? dgui::DguiSurfaceRole::CardHover
                                                      : dgui::DguiSurfaceRole::Panel,
                                       .stroke = dgui::DguiStrokeRole::Subtle,
                                       .radius = 0.0F});
    if (surface.IsErr()) {
        return Result<dgui::DguiInteractionResult>::Err(surface.GetError(),
                                                         std::string(surface.GetMessage()));
    }
    auto text = dgui::DrawTextClipped(context, rect, dgui::DguiTextRole::Primary, label,
                                      dgui::DguiTextAlign::Center);
    if (text.IsErr()) {
        return Result<dgui::DguiInteractionResult>::Err(text.GetError(),
                                                         std::string(text.GetMessage()));
    }
    return interaction;
}

} // namespace

auto DuctWindowChromeButtonStrip(const DuctWindowChromeButtonStripDesc& desc)
    -> Result<DuctWindowChromeButtonStripResult> {
    if (desc.logicalWidth == 0) {
        return Result<DuctWindowChromeButtonStripResult>::Err(
            ErrorCode::InvalidData, "DuctWindowChromeButtonStrip requires non-zero width");
    }
    if (desc.titleBarHeight <= 0 || desc.buttonWidth <= 0) {
        return Result<DuctWindowChromeButtonStripResult>::Err(
            ErrorCode::InvalidData, "DuctWindowChromeButtonStrip requires positive button metrics");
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

auto DuctWindowChrome(dgui::DguiFrame& frame, const DuctWindowChromeDesc& desc)
    -> Result<DuctWindowChromeResult> {
    if (!frame.IsActive()) {
        return Result<DuctWindowChromeResult>::Err(ErrorCode::InvalidData,
                                                   "DuctWindowChrome requires an active DGUI frame");
    }
    if (!desc.id.IsValid()) {
        return Result<DuctWindowChromeResult>::Err(ErrorCode::InvalidData,
                                                   "DuctWindowChrome requires a stable ID");
    }
    auto geometry = DuctWindowChromeButtonStrip(desc.strip);
    if (geometry.IsErr()) {
        return Result<DuctWindowChromeResult>::Err(geometry.GetError(),
                                                   std::string(geometry.GetMessage()));
    }
    auto canvasResult = dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return Result<DuctWindowChromeResult>::Err(canvasResult.GetError(),
                                                   std::string(canvasResult.GetMessage()));
    }
    auto canvas = std::move(canvasResult).Unwrap();
    const dgui::DguiContext& context = frame.Context();
    const dgui::DguiVec2 origin = canvas.WindowPosition();
    const auto titleBar = OffsetRect(geometry.Unwrap().titleBarRect, origin);
    auto titleSurface = dgui::DrawSurface(
        context, dgui::DguiSurfaceDesc{.rect = titleBar,
                                       .surface = dgui::DguiSurfaceRole::PanelRaised,
                                       .stroke = dgui::DguiStrokeRole::Strong,
                                       .radius = 0.0F});
    if (titleSurface.IsErr()) {
        return Result<DuctWindowChromeResult>::Err(titleSurface.GetError(),
                                                   std::string(titleSurface.GetMessage()));
    }

    auto scopeResult = dgui::DguiIdScope::Begin(context, desc.id);
    if (scopeResult.IsErr()) {
        return Result<DuctWindowChromeResult>::Err(scopeResult.GetError(),
                                                   std::string(scopeResult.GetMessage()));
    }
    auto scope = std::move(scopeResult).Unwrap();
    const std::array<std::pair<dgui::DguiId, const char*>, 3> buttons{{
        {dgui::DguiId{.value = "minimize"}, "-"},
        {dgui::DguiId{.value = "maximize"}, "[]"},
        {dgui::DguiId{.value = "close"}, "x"},
    }};
    const std::array<DuctWindowChromeRect, 3> buttonRects{{
        geometry.Unwrap().minimizeButtonRect,
        geometry.Unwrap().maximizeButtonRect,
        geometry.Unwrap().closeButtonRect,
    }};
    DuctWindowChromeAction action = DuctWindowChromeAction::None;
    for (std::size_t index = 0; index < buttons.size(); ++index) {
        auto interaction = DrawChromeButton(canvas, context, buttons[index].first,
                                            OffsetRect(buttonRects[index], origin),
                                            buttons[index].second);
        if (interaction.IsErr()) {
            return Result<DuctWindowChromeResult>::Err(
                interaction.GetError(), std::string(interaction.GetMessage()));
        }
        if (!interaction.Unwrap().pressed) {
            continue;
        }
        action = index == 0 ? DuctWindowChromeAction::Minimize
                             : index == 1 ? DuctWindowChromeAction::MaximizeOrRestore
                                          : DuctWindowChromeAction::Close;
    }
    auto scopeEnd = scope.End();
    if (scopeEnd.IsErr()) {
        return Result<DuctWindowChromeResult>::Err(scopeEnd.GetError(),
                                                   std::string(scopeEnd.GetMessage()));
    }
    return Result<DuctWindowChromeResult>::Ok(DuctWindowChromeResult{
        .action = action,
        .geometry = geometry.Unwrap(),
    });
}

} // namespace duct::editor_widgets
