#include "engine/ui/editor_widgets/duct_status_pill.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_style.h"
#include "engine/ui/imgui_theme/imgui_theme.h"

#include <imgui.h>

#include <string>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ValidateTheme(const ui_runtime::UiDrawContext& ui)
    -> Result<const imgui_theme::EditorThemeRuntimeStore*> {
    if (ui.theme == nullptr) {
        return Result<const imgui_theme::EditorThemeRuntimeStore*>::Err(
            ErrorCode::InvalidData, "DuctStatusPill requires theme store");
    }
    if (ui.theme->Current() == nullptr) {
        return Result<const imgui_theme::EditorThemeRuntimeStore*>::Err(
            ErrorCode::InvalidData, "DuctStatusPill theme store is empty");
    }
    return Result<const imgui_theme::EditorThemeRuntimeStore*>::Ok(ui.theme);
}

[[nodiscard]] auto MakeDguiContext(const ui_runtime::UiDrawContext& ui,
                                   const DuctStatusPillDesc& desc) -> Result<dgui::DguiContext> {
    const auto theme = ValidateTheme(ui);
    if (theme.IsErr()) {
        return Result<dgui::DguiContext>::Err(theme.GetError(), std::string(theme.GetMessage()));
    }

    auto style = dgui::ResolveDguiStyle(*theme.Unwrap());
    if (style.IsErr()) {
        return Result<dgui::DguiContext>::Err(
            style.GetError(), "DuctStatusPill DGUI style: " + std::string(style.GetMessage()));
    }

    auto fill = imgui_theme::TryColor(*theme.Unwrap(), desc.fillRole);
    if (fill.IsErr()) {
        return Result<dgui::DguiContext>::Err(fill.GetError(), "DuctStatusPill fill color: " +
                                                                   std::string(fill.GetMessage()));
    }
    auto text = imgui_theme::TryColor(*theme.Unwrap(), desc.textRole);
    if (text.IsErr()) {
        return Result<dgui::DguiContext>::Err(text.GetError(), "DuctStatusPill text color: " +
                                                                   std::string(text.GetMessage()));
    }
    auto border = imgui_theme::TryColor(*theme.Unwrap(), desc.borderRole);
    if (border.IsErr()) {
        return Result<dgui::DguiContext>::Err(
            border.GetError(), "DuctStatusPill border color: " + std::string(border.GetMessage()));
    }

    dgui::DguiStyle resolved = style.Unwrap();
    resolved.surfaces[static_cast<std::size_t>(dgui::DguiSurfaceRole::Inset)] = fill.Unwrap();
    resolved.texts[static_cast<std::size_t>(dgui::DguiTextRole::Secondary)] = text.Unwrap();
    resolved.strokes[static_cast<std::size_t>(dgui::DguiStrokeRole::Subtle)] = border.Unwrap();

    return Result<dgui::DguiContext>::Ok(dgui::DguiContext{
        .ui = &ui,
        .style = resolved,
    });
}

} // namespace

auto DuctStatusPill(const ui_runtime::UiDrawContext& ui, const DuctStatusPillDesc& desc)
    -> Result<void> {
    if (desc.label == nullptr || desc.label[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctStatusPill requires a label");
    }

    auto context = MakeDguiContext(ui, desc);
    if (context.IsErr()) {
        return Result<void>::Err(context.GetError(), std::string(context.GetMessage()));
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctStatusPill requires a live ImGui context");
    }
    if (ImGui::GetWindowDrawList() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctStatusPill requires an active ImGui window");
    }

    const dgui::DguiContext ctx = context.Unwrap();
    const float padding = ctx.style.metrics.padSm;
    auto textSize = dgui::MeasureText(ctx, desc.label, imgui_theme::EditorFontRole::Small);
    if (textSize.IsErr()) {
        return Result<void>::Err(textSize.GetError(), std::string(textSize.GetMessage()));
    }
    const dgui::DguiRect rect{
        .min =
            dgui::DguiVec2{.x = ImGui::GetCursorScreenPos().x, .y = ImGui::GetCursorScreenPos().y},
        .max = dgui::DguiVec2{.x = ImGui::GetCursorScreenPos().x + textSize.Unwrap().x +
                                   padding * 2.0F,
                              .y = ImGui::GetCursorScreenPos().y + textSize.Unwrap().y + padding},
    };
    ImGui::Dummy(ImVec2{rect.Width(), rect.Height()});

    auto surface = dgui::DrawSurface(ctx, dgui::DguiSurfaceDesc{
                                              .rect = rect,
                                              .surface = dgui::DguiSurfaceRole::Inset,
                                              .stroke = dgui::DguiStrokeRole::Subtle,
                                              .radius = ctx.style.metrics.radiusXs,
                                          });
    if (surface.IsErr()) {
        return surface;
    }
    return dgui::DrawTextClipped(
        ctx,
        dgui::DguiRect{
            .min = dgui::DguiVec2{.x = rect.min.x + padding, .y = rect.min.y},
            .max = dgui::DguiVec2{.x = rect.max.x - padding, .y = rect.max.y},
        },
        dgui::DguiTextRole::Secondary, desc.label, dgui::DguiTextAlign::Center,
        imgui_theme::EditorFontRole::Small);
}

} // namespace duct::editor_widgets
