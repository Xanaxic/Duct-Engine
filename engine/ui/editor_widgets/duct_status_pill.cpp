#include "engine/ui/editor_widgets/duct_status_pill.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/vec4.h"
#include "engine/ui/imgui_theme/imgui_theme.h"

#include <imgui.h>

#include <string>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ToImGuiColor(const duct::math::float4& c) noexcept -> ImU32 {
    return ImGui::ColorConvertFloat4ToU32(ImVec4{c.x, c.y, c.z, c.w});
}

struct StatusPillTheme {
    duct::math::float4 fill{};
    duct::math::float4 text{};
    duct::math::float4 border{};
    float padding = 0.0F;
    float rounding = 0.0F;
    float borderSize = 0.0F;
};

[[nodiscard]] auto ValidateTheme(const ui_runtime::UiDrawContext& ui)
    -> Result<const imgui_theme::EditorThemeRuntimeTokens*> {
    if (ui.theme == nullptr) {
        return Result<const imgui_theme::EditorThemeRuntimeTokens*>::Err(
            ErrorCode::InvalidData, "DuctStatusPill requires theme store");
    }

    const imgui_theme::EditorThemeRuntimeTokens* tokens = ui.theme->Current();
    if (tokens == nullptr) {
        return Result<const imgui_theme::EditorThemeRuntimeTokens*>::Err(
            ErrorCode::InvalidData, "DuctStatusPill theme store is empty");
    }

    return Result<const imgui_theme::EditorThemeRuntimeTokens*>::Ok(tokens);
}

[[nodiscard]] auto ResolveTheme(const ui_runtime::UiDrawContext& ui, const DuctStatusPillDesc& desc)
    -> Result<StatusPillTheme> {
    const auto tokens = ValidateTheme(ui);
    if (tokens.IsErr()) {
        return Result<StatusPillTheme>::Err(tokens.GetError(), std::string(tokens.GetMessage()));
    }

    auto fill = imgui_theme::TryColor(*ui.theme, desc.fillRole);
    if (fill.IsErr()) {
        return Result<StatusPillTheme>::Err(fill.GetError(), "DuctStatusPill fill color: " +
                                                                 std::string(fill.GetMessage()));
    }
    auto text = imgui_theme::TryColor(*ui.theme, desc.textRole);
    if (text.IsErr()) {
        return Result<StatusPillTheme>::Err(text.GetError(), "DuctStatusPill text color: " +
                                                                 std::string(text.GetMessage()));
    }
    auto border = imgui_theme::TryColor(*ui.theme, desc.borderRole);
    if (border.IsErr()) {
        return Result<StatusPillTheme>::Err(
            border.GetError(), "DuctStatusPill border color: " + std::string(border.GetMessage()));
    }
    auto padding =
        imgui_theme::TrySpacing(*ui.theme, imgui_theme::EditorSpacingRole::ToolbarPadding);
    if (padding.IsErr()) {
        return Result<StatusPillTheme>::Err(
            padding.GetError(), "DuctStatusPill padding: " + std::string(padding.GetMessage()));
    }

    const auto* runtimeTokens = tokens.Unwrap();
    return Result<StatusPillTheme>::Ok(StatusPillTheme{
        .fill = fill.Unwrap(),
        .text = text.Unwrap(),
        .border = border.Unwrap(),
        .padding = padding.Unwrap(),
        .rounding = runtimeTokens->rounding,
        .borderSize = runtimeTokens->borderSize,
    });
}

} // namespace

auto DuctStatusPill(const ui_runtime::UiDrawContext& ui, const DuctStatusPillDesc& desc)
    -> Result<void> {
    if (desc.label == nullptr || desc.label[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctStatusPill requires a label");
    }

    const auto theme = ResolveTheme(ui, desc);
    if (theme.IsErr()) {
        return Result<void>::Err(theme.GetError(), std::string(theme.GetMessage()));
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctStatusPill requires a live ImGui context");
    }

    const StatusPillTheme runtimeTheme = theme.Unwrap();
    const float padding = runtimeTheme.padding;
    const ImVec2 textSize = ImGui::CalcTextSize(desc.label);
    const ImVec2 size{textSize.x + padding * 2.0F, textSize.y + padding};
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 max{min.x + size.x, min.y + size.y};

    ImGui::Dummy(size);

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(min, max, ToImGuiColor(runtimeTheme.fill), runtimeTheme.rounding);
    drawList->AddRect(min, max, ToImGuiColor(runtimeTheme.border), runtimeTheme.rounding, 0,
                      runtimeTheme.borderSize);
    drawList->AddText(ImVec2{min.x + padding, min.y + padding * 0.5F},
                      ToImGuiColor(runtimeTheme.text), desc.label);

    return Result<void>::Ok();
}

} // namespace duct::editor_widgets
