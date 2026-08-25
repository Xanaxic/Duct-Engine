#include "engine/ui/dgui/internal/dgui_native_style.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/internal/dgui_context_internal.h"
#include "engine/ui/dgui/internal/dgui_native_font.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>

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

[[nodiscard]] auto ResolvedTheme(const DguiContext& context, const char* owner)
    -> Result<const ui_theme::UiThemeRuntimeTokens*> {
    const ui_runtime::UiDrawContext* ui = detail::DguiContextAccess::DrawContext(context);
    if (!context.IsActive() || ui == nullptr || ui->theme == nullptr ||
        ui->theme->Current() == nullptr) {
        return Result<const ui_theme::UiThemeRuntimeTokens*>::Err(
            ErrorCode::InvalidData, std::string(owner) + " requires resolved theme tokens",
            ErrorSubsystem::Editor);
    }
    return Result<const ui_theme::UiThemeRuntimeTokens*>::Ok(ui->theme->Current());
}

[[nodiscard]] auto ThemeColor(const ui_theme::UiThemeRuntimeTokens& tokens,
                              ui_theme::UiColorRole role) noexcept -> ImVec4 {
    return ToImVec4(tokens.colors[static_cast<std::size_t>(role)]);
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
    case DguiStylePreset::CommandMenuPopup: {
        auto themeResult = ResolvedTheme(context, "DGUI command menu popup style");
        if (themeResult.IsErr()) {
            return Result<DguiNativeStyleToken>::Err(std::move(themeResult).TakeError());
        }
        const auto* ui = detail::DguiContextAccess::DrawContext(context);
        const auto& theme = *themeResult.Unwrap();
        const auto& font = theme.fonts[static_cast<std::size_t>(ui_theme::UiFontRole::PanelTitle)];
        if (ui == nullptr || !std::isfinite(ui->scale.userScale) || ui->scale.userScale <= 0.0F ||
            !std::isfinite(font.sizePx) || font.sizePx <= 0.0F) {
            return Result<DguiNativeStyleToken>::Err(
                ErrorCode::InvalidData,
                "DGUI command menu popup style requires valid scale and font",
                ErrorSubsystem::Editor);
        }
        const float scale = ui->scale.userScale;
        const DguiMetrics& metrics = style.metrics;
        // Compact 24px row is the Command Menu recipe, not DguiMetrics.rowHeight.
        const float rowHeight = 24.0F * scale;
        const float verticalPadding = std::max(0.0F, (rowHeight - font.sizePx) * 0.5F);
        const float verticalSpacing = std::max(0.0F, rowHeight - font.sizePx);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{metrics.padXs, metrics.padXs});
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{metrics.padSm, verticalPadding});
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{metrics.padXs, verticalSpacing});
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, metrics.radiusXs);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, metrics.border);
        ImGui::PushStyleColor(ImGuiCol_PopupBg,
                              ThemeColor(theme, ui_theme::UiColorRole::SurfaceChrome));
        ImGui::PushStyleColor(ImGuiCol_Border, ThemeColor(theme, ui_theme::UiColorRole::Border));
        ImGui::PushStyleColor(ImGuiCol_Text,
                              ThemeColor(theme, ui_theme::UiColorRole::TextSecondary));
        ImGui::PushStyleColor(ImGuiCol_TextDisabled,
                              ThemeColor(theme, ui_theme::UiColorRole::TextDisabled));
        ImGui::PushStyleColor(ImGuiCol_Header,
                              ThemeColor(theme, ui_theme::UiColorRole::OverlayTransparent));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered,
                              ThemeColor(theme, ui_theme::UiColorRole::SurfaceControlHover));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive,
                              ThemeColor(theme, ui_theme::UiColorRole::SurfaceActive));
        ImGui::PushStyleColor(ImGuiCol_CheckMark, ThemeColor(theme, ui_theme::UiColorRole::Accent));
        ImGui::PushStyleColor(ImGuiCol_Separator,
                              ThemeColor(theme, ui_theme::UiColorRole::Divider));
        ImGui::PushStyleColor(ImGuiCol_SeparatorHovered,
                              ThemeColor(theme, ui_theme::UiColorRole::Divider));
        ImGui::PushStyleColor(ImGuiCol_SeparatorActive,
                              ThemeColor(theme, ui_theme::UiColorRole::Divider));
        return Result<DguiNativeStyleToken>::Ok(EncodeStyleDepth(11, 5));
    }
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
    const ui_runtime::UiDrawContext* ui = detail::DguiContextAccess::DrawContext(context);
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

auto PushNativeDockHostStyle(const DguiContext& context,
                             std::optional<ui_theme::UiFontBinding> fontOverride,
                             const std::optional<DguiDockSplitResizePolicy>& splitResize)
    -> Result<DguiNativeDockStyleToken> {
    auto themeResult = ResolvedTheme(context, "DGUI dock host style");
    if (themeResult.IsErr()) {
        return Result<DguiNativeDockStyleToken>::Err(std::move(themeResult).TakeError());
    }
    const auto& theme = *themeResult.Unwrap();
    const auto fontBinding =
        fontOverride.value_or(theme.fonts[static_cast<std::size_t>(ui_theme::UiFontRole::Ui)]);
    if (!fontBinding.handle.IsValid() || !std::isfinite(fontBinding.sizePx) ||
        fontBinding.sizePx <= 0.0F) {
        return Result<DguiNativeDockStyleToken>::Err(
            ErrorCode::InvalidData, "DGUI dock host style requires a resolved Duct UI font",
            ErrorSubsystem::Editor);
    }
    auto nativeFont = ResolveNativeFont(fontBinding.handle, "DGUI dock host style");
    if (nativeFont.IsErr()) {
        return Result<DguiNativeDockStyleToken>::Err(std::move(nativeFont).TakeError());
    }
    const float padding =
        theme.metrics[static_cast<std::size_t>(ui_theme::UiMetricRole::DockTabPadding)];
    const float rounding =
        theme.metrics[static_cast<std::size_t>(ui_theme::UiMetricRole::BorderRadius)];
    if (!std::isfinite(padding) || padding < 0.0F || !std::isfinite(rounding) || rounding < 0.0F) {
        return Result<DguiNativeDockStyleToken>::Err(ErrorCode::InvalidData,
                                                     "DGUI dock host style metrics are invalid",
                                                     ErrorSubsystem::Editor);
    }
    const float verticalPadding = std::max(2.0F, padding * 0.5F);
    const float tabBarHeight = fontBinding.sizePx + verticalPadding * 2.0F;
    const ImVec4 backdrop = ThemeColor(theme, ui_theme::UiColorRole::SurfaceChrome);
    const ImVec4 transparent = ThemeColor(theme, ui_theme::UiColorRole::OverlayTransparent);
    const ImVec4 inactive = ThemeColor(theme, ui_theme::UiColorRole::TabInactive);
    const ImVec4 hovered = ThemeColor(theme, ui_theme::UiColorRole::SurfaceRaisedHover);
    const ImVec4 selected = ThemeColor(theme, ui_theme::UiColorRole::SurfaceSelected);
    ImVec2 minimumPaneExtent{ImGui::GetStyle().WindowMinSize.x, tabBarHeight};
    if (splitResize.has_value()) {
        const auto* ui = detail::DguiContextAccess::DrawContext(context);
        if (ui == nullptr) {
            return Result<DguiNativeDockStyleToken>::Err(
                ErrorCode::InvalidState,
                "DGUI dock split resize policy requires an active UI scale environment",
                ErrorSubsystem::Editor);
        }
        const float resolvedMinimum = splitResize->minimumPaneExtentLogical * ui->scale.userScale;
        if (splitResize->axis == DguiDockSplitAxis::Horizontal) {
            minimumPaneExtent.x = std::max(minimumPaneExtent.x, resolvedMinimum);
        } else {
            minimumPaneExtent.y = std::max(minimumPaneExtent.y, resolvedMinimum);
        }
    }

    ImGui::PushStyleVar(ImGuiStyleVar_DockingSeparatorSize, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, minimumPaneExtent);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{0.0F, verticalPadding});
    ImGui::PushStyleVar(ImGuiStyleVar_TabRounding, rounding);
    ImGui::PushStyleVar(ImGuiStyleVar_TabBorderSize, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_TabBarBorderSize, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_TabBarOverlineSize, 0.0F);
    ImGui::PushStyleColor(ImGuiCol_Separator, backdrop);
    ImGui::PushStyleColor(ImGuiCol_SeparatorHovered, backdrop);
    ImGui::PushStyleColor(ImGuiCol_SeparatorActive, backdrop);
    ImGui::PushStyleColor(ImGuiCol_DockingEmptyBg, backdrop);
    ImGui::PushStyleColor(ImGuiCol_TitleBg, backdrop);
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, backdrop);
    ImGui::PushStyleColor(ImGuiCol_TitleBgCollapsed, backdrop);
    ImGui::PushStyleColor(ImGuiCol_TabHovered, hovered);
    ImGui::PushStyleColor(ImGuiCol_Tab, inactive);
    ImGui::PushStyleColor(ImGuiCol_TabSelected, selected);
    ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline, transparent);
    ImGui::PushStyleColor(ImGuiCol_TabDimmed, inactive);
    ImGui::PushStyleColor(ImGuiCol_TabDimmedSelected, selected);
    ImGui::PushStyleColor(ImGuiCol_TabDimmedSelectedOverline, transparent);
    ImGui::PushStyleColor(ImGuiCol_Text, ThemeColor(theme, ui_theme::UiColorRole::TextPrimary));
    ImGui::PushFont(nativeFont.Unwrap(), fontBinding.sizePx);

    DguiNativeDockStyleToken token{.style = EncodeStyleDepth(15, 8), .fontPushed = true};
    token.restoreNativeWindowBorderHoverPadding = true;
    token.previousNativeWindowBorderHoverPadding = GImGui->WindowsBorderHoverPadding;
    GImGui->WindowsBorderHoverPadding = 4.0F;
    return Result<DguiNativeDockStyleToken>::Ok(token);
}

auto PushNativeDockPaneStyle(const DguiContext& context,
                             std::optional<ui_theme::UiFontBinding> fontOverride,
                             DguiNativeDockPaneChromeMode chromeMode)
    -> Result<DguiNativeDockStyleToken> {
    auto themeResult = ResolvedTheme(context, "DGUI dock pane style");
    if (themeResult.IsErr()) {
        return Result<DguiNativeDockStyleToken>::Err(std::move(themeResult).TakeError());
    }
    const auto& theme = *themeResult.Unwrap();
    const auto fontBinding =
        fontOverride.value_or(theme.fonts[static_cast<std::size_t>(ui_theme::UiFontRole::Ui)]);
    if (!fontBinding.handle.IsValid() || !std::isfinite(fontBinding.sizePx) ||
        fontBinding.sizePx <= 0.0F) {
        return Result<DguiNativeDockStyleToken>::Err(
            ErrorCode::InvalidData, "DGUI dock pane style requires the resolved Duct UI font",
            ErrorSubsystem::Editor);
    }
    auto nativeFont = ResolveNativeFont(fontBinding.handle, "DGUI dock pane style");
    if (nativeFont.IsErr()) {
        return Result<DguiNativeDockStyleToken>::Err(std::move(nativeFont).TakeError());
    }

    const float padding =
        theme.metrics[static_cast<std::size_t>(ui_theme::UiMetricRole::DockTabPadding)];
    const float rounding =
        theme.metrics[static_cast<std::size_t>(ui_theme::UiMetricRole::BorderRadius)];
    if (!std::isfinite(padding) || padding < 0.0F || !std::isfinite(rounding) || rounding < 0.0F) {
        return Result<DguiNativeDockStyleToken>::Err(ErrorCode::InvalidData,
                                                     "DGUI dock pane style metrics are invalid",
                                                     ErrorSubsystem::Editor);
    }
    if (chromeMode != DguiNativeDockPaneChromeMode::Docked &&
        chromeMode != DguiNativeDockPaneChromeMode::Floating) {
        return Result<DguiNativeDockStyleToken>::Err(ErrorCode::InvalidData,
                                                     "DGUI dock pane chrome mode is invalid",
                                                     ErrorSubsystem::Editor);
    }
    const bool floating = chromeMode == DguiNativeDockPaneChromeMode::Floating;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0F, 0.0F});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, floating ? 1.0F : 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, floating ? rounding : 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                        ImVec2{padding, std::max(2.0F, padding * 0.5F)});
    ImGui::PushStyleVar(ImGuiStyleVar_TabRounding, rounding);
    ImGui::PushStyleVar(ImGuiStyleVar_TabBorderSize, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_TabBarBorderSize, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_TabBarOverlineSize, 0.0F);

    const ImVec4 transparent = ThemeColor(theme, ui_theme::UiColorRole::OverlayTransparent);
    const ImVec4 inactive = ThemeColor(theme, ui_theme::UiColorRole::TabInactive);
    const ImVec4 hovered = ThemeColor(theme, ui_theme::UiColorRole::SurfaceRaisedHover);
    const ImVec4 selected = ThemeColor(theme, ui_theme::UiColorRole::SurfaceSelected);
    const ImVec4 titleBar = ThemeColor(theme, ui_theme::UiColorRole::SurfaceChrome);
    ImGui::PushStyleColor(ImGuiCol_WindowBg,
                          floating ? ThemeColor(theme, ui_theme::UiColorRole::SurfacePanel)
                                   : transparent);
    ImGui::PushStyleColor(ImGuiCol_Border, floating
                                               ? ThemeColor(theme, ui_theme::UiColorRole::Divider)
                                               : transparent);
    ImGui::PushStyleColor(ImGuiCol_BorderShadow, transparent);
    ImGui::PushStyleColor(ImGuiCol_TitleBg, titleBar);
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, titleBar);
    ImGui::PushStyleColor(ImGuiCol_TitleBgCollapsed, titleBar);
    ImGui::PushStyleColor(ImGuiCol_TabHovered, hovered);
    ImGui::PushStyleColor(ImGuiCol_Tab, inactive);
    ImGui::PushStyleColor(ImGuiCol_TabSelected, selected);
    ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline, transparent);
    ImGui::PushStyleColor(ImGuiCol_TabDimmed, inactive);
    ImGui::PushStyleColor(ImGuiCol_TabDimmedSelected, selected);
    ImGui::PushStyleColor(ImGuiCol_TabDimmedSelectedOverline, transparent);
    ImGui::PushStyleColor(ImGuiCol_Text, ThemeColor(theme, ui_theme::UiColorRole::TextPrimary));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled,
                          ThemeColor(theme, ui_theme::UiColorRole::TextSecondary));
    ImGui::PushFont(nativeFont.Unwrap(), fontBinding.sizePx);
    return Result<DguiNativeDockStyleToken>::Ok(DguiNativeDockStyleToken{
        .style = EncodeStyleDepth(15, 8),
        .fontPushed = true,
    });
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

auto PushNativeAuxiliaryHostStyle() noexcept -> DguiNativeStyleToken {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0F, 0.0F});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
    return EncodeStyleDepth(0, 3);
}

auto PushNativeDockLeadingAccessoryStyle(const DguiContext& context, float verticalPadding)
    -> Result<DguiNativeStyleToken> {
    if (!std::isfinite(verticalPadding) || verticalPadding < 0.0F) {
        return Result<DguiNativeStyleToken>::Err(
            ErrorCode::InvalidData,
            "DGUI dock leading accessory requires finite tab-bar vertical padding",
            ErrorSubsystem::Editor);
    }
    auto themeResult = ResolvedTheme(context, "DGUI dock leading accessory style");
    if (themeResult.IsErr()) {
        return Result<DguiNativeStyleToken>::Err(std::move(themeResult).TakeError());
    }
    const auto& theme = *themeResult.Unwrap();
    const ImVec4 transparent = ThemeColor(theme, ui_theme::UiColorRole::OverlayTransparent);
    ImGui::PushStyleColor(ImGuiCol_Tab, transparent);
    ImGui::PushStyleColor(ImGuiCol_TabHovered, transparent);
    ImGui::PushStyleColor(ImGuiCol_TabSelected, transparent);
    ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline, transparent);
    ImGui::PushStyleColor(ImGuiCol_TabDimmed, transparent);
    ImGui::PushStyleColor(ImGuiCol_TabDimmedSelected, transparent);
    ImGui::PushStyleColor(ImGuiCol_TabDimmedSelectedOverline, transparent);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                        ImVec2{ImGui::GetStyle().FramePadding.x, verticalPadding});
    return Result<DguiNativeStyleToken>::Ok(EncodeStyleDepth(7, 1));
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

void PopNativeDockStyle(DguiNativeDockStyleToken token) noexcept {
    if (token.fontPushed) {
        ImGui::PopFont();
    }
    PopNativeStyle(token.style);
    if (token.restoreNativeWindowBorderHoverPadding) {
        GImGui->WindowsBorderHoverPadding = token.previousNativeWindowBorderHoverPadding;
    }
}

} // namespace duct::dgui::detail
