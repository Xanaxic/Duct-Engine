#include "engine/ui/dgui/internal/dgui_native_style.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_controls.h"

#include <imgui.h>

#include <cmath>
#include <cstddef>

namespace duct::dgui::detail {

namespace {

constexpr std::uint8_t kCountMask = 0x0FU;
constexpr std::uint8_t kColorShift = 4U;

[[nodiscard]] constexpr auto EncodeStyleDepth(std::uint8_t colorCount,
                                              std::uint8_t variableCount) noexcept
    -> DguiNativeStyleToken {
    return static_cast<DguiNativeStyleToken>((colorCount << kColorShift) | variableCount);
}

[[nodiscard]] constexpr auto ColorCount(DguiNativeStyleToken token) noexcept -> std::uint8_t {
    return static_cast<std::uint8_t>(token >> kColorShift);
}

[[nodiscard]] constexpr auto VariableCount(DguiNativeStyleToken token) noexcept -> std::uint8_t {
    return static_cast<std::uint8_t>(token & kCountMask);
}

[[nodiscard]] auto ToImVec2(DguiVec2 value) noexcept -> ImVec2 {
    return ImVec2{value.x, value.y};
}

[[nodiscard]] auto ToImVec4(std::uint32_t color) noexcept -> ImVec4 {
    return ImGui::ColorConvertU32ToFloat4(color);
}

[[nodiscard]] auto ToImVec4(const math::float4& color) noexcept -> ImVec4 {
    return ImVec4{color.x, color.y, color.z, color.w};
}

} // namespace

auto PushNativeStylePreset(const DguiContext& context, const DguiStyleScopeDesc& desc)
    -> Result<DguiNativeStyleToken> {
    if (!std::isfinite(desc.padding.x) || !std::isfinite(desc.padding.y) || desc.padding.x < 0.0F ||
        desc.padding.y < 0.0F || !std::isfinite(desc.popupRounding) || desc.popupRounding < 0.0F ||
        !std::isfinite(desc.scrollbarSize) || desc.scrollbarSize < 0.0F ||
        !std::isfinite(desc.scrollbarRounding) || desc.scrollbarRounding < 0.0F) {
        return Result<DguiNativeStyleToken>::Err(ErrorCode::InvalidData,
                                                 "DGUI style scope metrics are invalid",
                                                 duct::ErrorSubsystem::Editor);
    }

    const DguiStyle& style = context.Style();
    switch (desc.preset) {
    case DguiStylePreset::TransparentInput:
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ToImVec2(desc.padding));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0F);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ToImVec4(desc.firstColor));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ToImVec4(desc.firstColor));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ToImVec4(desc.firstColor));
        {
            std::uint8_t colorCount = 3;
            if (desc.secondColor != 0) {
                ImGui::PushStyleColor(ImGuiCol_Text, ToImVec4(desc.secondColor));
                ++colorCount;
            }
            if (desc.thirdColor != 0) {
                ImGui::PushStyleColor(ImGuiCol_TextDisabled, ToImVec4(desc.thirdColor));
                ++colorCount;
            }
            return Result<DguiNativeStyleToken>::Ok(EncodeStyleDepth(colorCount, 2));
        }
    case DguiStylePreset::Popup:
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ToImVec2(desc.padding));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, desc.popupRounding);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, ToImVec4(desc.firstColor));
        ImGui::PushStyleColor(ImGuiCol_Border, ToImVec4(desc.secondColor));
        return Result<DguiNativeStyleToken>::Ok(EncodeStyleDepth(2, 2));
    case DguiStylePreset::ModalPopup:
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ToImVec2(desc.padding));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, desc.popupRounding);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, ToImVec4(desc.firstColor));
        ImGui::PushStyleColor(ImGuiCol_Border, ToImVec4(desc.secondColor));
        ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, ToImVec4(desc.thirdColor));
        return Result<DguiNativeStyleToken>::Ok(EncodeStyleDepth(3, 2));
    case DguiStylePreset::ChildList:
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ToImVec2(desc.padding));
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, desc.scrollbarSize);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, desc.scrollbarRounding);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{style.metrics.gapSm, 0.0F});
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ToImVec4(desc.firstColor));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ToImVec4(desc.secondColor));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, ToImVec4(desc.thirdColor));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, ToImVec4(desc.fourthColor));
        return Result<DguiNativeStyleToken>::Ok(EncodeStyleDepth(4, 4));
    }
    return Result<DguiNativeStyleToken>::Err(ErrorCode::InvalidData,
                                             "DGUI style scope preset is out of range",
                                             duct::ErrorSubsystem::Editor);
}

auto PushNativeModalPopupStyle(const DguiContext& context) -> Result<DguiNativeStyleToken> {
    const ui_runtime::UiDrawContext* ui = context.Ui();
    if (ui == nullptr || ui->theme == nullptr || ui->theme->Current() == nullptr) {
        return Result<DguiNativeStyleToken>::Err(ErrorCode::InvalidData,
                                                 "DGUI modal popup requires resolved theme tokens",
                                                 duct::ErrorSubsystem::Editor);
    }

    const DguiStyle& style = context.Style();
    const auto& theme = *ui->theme->Current();
    const math::float4 dim{0.0F, 0.0F, 0.0F, theme.modalDimOpacity};
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2{style.metrics.padLg, style.metrics.padLg});
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, style.metrics.radiusMd);
    ImGui::PushStyleColor(
        ImGuiCol_PopupBg,
        ToImVec4(style.surfaces[static_cast<std::size_t>(DguiSurfaceRole::PanelRaised)]));
    ImGui::PushStyleColor(
        ImGuiCol_Border, ToImVec4(style.strokes[static_cast<std::size_t>(DguiStrokeRole::Strong)]));
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, ToImVec4(dim));
    return Result<DguiNativeStyleToken>::Ok(EncodeStyleDepth(3, 2));
}

auto PushNativeWindowStyle(bool noWindowPadding, bool noWindowBorder) noexcept
    -> DguiNativeStyleToken {
    std::uint8_t variableCount = 0;
    if (noWindowPadding) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0F, 0.0F});
        ++variableCount;
    }
    if (noWindowBorder) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
        ++variableCount;
    }
    return EncodeStyleDepth(0, variableCount);
}

void PopNativeStyle(DguiNativeStyleToken token) noexcept {
    const std::uint8_t colorCount = ColorCount(token);
    const std::uint8_t variableCount = VariableCount(token);
    if (colorCount > 0) {
        ImGui::PopStyleColor(static_cast<int>(colorCount));
    }
    if (variableCount > 0) {
        ImGui::PopStyleVar(static_cast<int>(variableCount));
    }
}

} // namespace duct::dgui::detail
