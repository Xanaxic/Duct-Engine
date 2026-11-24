#include "engine/ui/dgui/internal/dgui_native_style.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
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
    -> NativeStyleToken {
    return static_cast<NativeStyleToken>((colorCount << kColorShift) | variableCount);
}

[[nodiscard]] constexpr auto ColorCount(NativeStyleToken token) noexcept -> std::uint8_t {
    return static_cast<std::uint8_t>(token >> kColorShift);
}

[[nodiscard]] constexpr auto VariableCount(NativeStyleToken token) noexcept -> std::uint8_t {
    return static_cast<std::uint8_t>(token & kCountMask);
}

[[nodiscard]] auto ToImVec2(Vec2 value) noexcept -> ImVec2 {
    return ImVec2{value.x, value.y};
}

[[nodiscard]] auto ToImVec4(std::uint32_t color) noexcept -> ImVec4 {
    return ImGui::ColorConvertU32ToFloat4(color);
}

[[nodiscard]] auto ToImVec4(const math::float4& color) noexcept -> ImVec4 {
    return ImVec4{color.x, color.y, color.z, color.w};
}

[[nodiscard]] auto ResolvedTheme(const Context& context, const char* owner)
    -> Result<const ui_theme::RuntimeTokens*> {
    const ui_runtime::UiDrawContext* ui = detail::ContextAccess::DrawContext(context);
    if (!context.IsActive() || ui == nullptr || ui->theme == nullptr ||
        ui->theme->Current() == nullptr) {
        return Result<const ui_theme::RuntimeTokens*>::Err(
            ErrorCode::InvalidData, std::string(owner) + " requires resolved theme tokens",
            ErrorSubsystem::Editor);
    }
    return Result<const ui_theme::RuntimeTokens*>::Ok(ui->theme->Current());
}

[[nodiscard]] auto ThemeColor(const ui_theme::RuntimeTokens& tokens,
                              ui_theme::ColorRole role) noexcept -> ImVec4 {
    return ToImVec4(tokens.colors[static_cast<std::size_t>(role)]);
}

} // namespace

auto PushNativeStylePreset(const Context& context, const StyleScopeDesc& desc)
    -> Result<NativeStyleToken> {
    if (!std::isfinite(desc.padding.x) || !std::isfinite(desc.padding.y) || desc.padding.x < 0.0F ||
        desc.padding.y < 0.0F || !std::isfinite(desc.popupRounding) || desc.popupRounding < 0.0F ||
        !std::isfinite(desc.scrollbarSize) || desc.scrollbarSize < 0.0F ||
        !std::isfinite(desc.scrollbarRounding) || desc.scrollbarRounding < 0.0F) {
        return Result<NativeStyleToken>::Err(ErrorCode::InvalidData,
                                             "DGUI style scope metrics are invalid",
                                             duct::ErrorSubsystem::Editor);
    }

    const Style& style = context.Style();
    switch (desc.preset) {
    case StylePreset::TransparentInput:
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
            return Result<NativeStyleToken>::Ok(EncodeStyleDepth(colorCount, 2));
        }
    case StylePreset::Popup:
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ToImVec2(desc.padding));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, desc.popupRounding);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, ToImVec4(desc.firstColor));
        ImGui::PushStyleColor(ImGuiCol_Border, ToImVec4(desc.secondColor));
        return Result<NativeStyleToken>::Ok(EncodeStyleDepth(2, 2));
    case StylePreset::ModalPopup:
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ToImVec2(desc.padding));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, desc.popupRounding);
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, desc.popupRounding);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, ToImVec4(desc.firstColor));
        ImGui::PushStyleColor(ImGuiCol_Border, ToImVec4(desc.secondColor));
        ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, ToImVec4(desc.thirdColor));
        return Result<NativeStyleToken>::Ok(EncodeStyleDepth(3, 3));
    case StylePreset::ChildList:
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ToImVec2(desc.padding));
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, desc.scrollbarSize);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, desc.scrollbarRounding);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{style.metrics.gapSm, 0.0F});
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ToImVec4(desc.firstColor));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ToImVec4(desc.secondColor));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, ToImVec4(desc.thirdColor));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, ToImVec4(desc.fourthColor));
        return Result<NativeStyleToken>::Ok(EncodeStyleDepth(4, 4));
    }
    return Result<NativeStyleToken>::Err(ErrorCode::InvalidData,
                                         "DGUI style scope preset is out of range",
                                         duct::ErrorSubsystem::Editor);
}

auto PushNativeModalPopupStyle(const Context& context) -> Result<NativeStyleToken> {
    const ui_runtime::UiDrawContext* ui = detail::ContextAccess::DrawContext(context);
    if (ui == nullptr || ui->theme == nullptr || ui->theme->Current() == nullptr) {
        return Result<NativeStyleToken>::Err(ErrorCode::InvalidData,
                                             "DGUI modal popup requires resolved theme tokens",
                                             duct::ErrorSubsystem::Editor);
    }

    const Style& style = context.Style();
    const auto& theme = *ui->theme->Current();
    const math::float4 dim{0.0F, 0.0F, 0.0F, theme.modalDimOpacity};
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2{style.metrics.padLg, style.metrics.padLg});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, style.metrics.radiusMd);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, style.metrics.radiusMd);
    ImGui::PushStyleColor(
        ImGuiCol_PopupBg,
        ToImVec4(style.surfaces[static_cast<std::size_t>(SurfaceRole::PanelRaised)]));
    ImGui::PushStyleColor(ImGuiCol_Border,
                          ToImVec4(style.strokes[static_cast<std::size_t>(StrokeRole::Strong)]));
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, ToImVec4(dim));
    return Result<NativeStyleToken>::Ok(EncodeStyleDepth(3, 3));
}

auto PushNativeDockHostStyle(const Context& context,
                             std::optional<ui_theme::FontBinding> fontOverride,
                             const std::optional<DockSplitResizePolicy>& splitResize)
    -> Result<NativeDockStyleToken> {
    auto themeResult = ResolvedTheme(context, "DGUI dock host style");
    if (themeResult.IsErr()) {
        return Result<NativeDockStyleToken>::Err(std::move(themeResult).TakeError());
    }
    const auto& theme = *themeResult.Unwrap();
    const auto fontBinding =
        fontOverride.value_or(theme.fonts[static_cast<std::size_t>(ui_theme::FontRole::Ui)]);
    if (!fontBinding.handle.IsValid() || !std::isfinite(fontBinding.sizePx) ||
        fontBinding.sizePx <= 0.0F) {
        return Result<NativeDockStyleToken>::Err(
            ErrorCode::InvalidData, "DGUI dock host style requires a resolved Duct UI font",
            ErrorSubsystem::Editor);
    }
    auto nativeFont = ResolveNativeFont(fontBinding.handle, "DGUI dock host style");
    if (nativeFont.IsErr()) {
        return Result<NativeDockStyleToken>::Err(std::move(nativeFont).TakeError());
    }
    const float padding =
        theme.metrics[static_cast<std::size_t>(ui_theme::MetricRole::DockTabPadding)];
    const float rounding =
        theme.metrics[static_cast<std::size_t>(ui_theme::MetricRole::BorderRadius)];
    if (!std::isfinite(padding) || padding < 0.0F || !std::isfinite(rounding) || rounding < 0.0F) {
        return Result<NativeDockStyleToken>::Err(ErrorCode::InvalidData,
                                                 "DGUI dock host style metrics are invalid",
                                                 ErrorSubsystem::Editor);
    }
    const float verticalPadding = std::max(2.0F, padding * 0.5F);
    const float tabBarHeight = fontBinding.sizePx + verticalPadding * 2.0F;
    const ImVec4 backdrop = ThemeColor(theme, ui_theme::ColorRole::SurfaceChrome);
    const ImVec4 transparent = ThemeColor(theme, ui_theme::ColorRole::OverlayTransparent);
    const ImVec4 inactive = ThemeColor(theme, ui_theme::ColorRole::TabInactive);
    const ImVec4 hovered = ThemeColor(theme, ui_theme::ColorRole::SurfaceRaisedHover);
    const ImVec4 selected = ThemeColor(theme, ui_theme::ColorRole::SurfaceSelected);
    ImVec2 minimumPaneExtent{ImGui::GetStyle().WindowMinSize.x, tabBarHeight};
    if (splitResize.has_value()) {
        const auto* ui = detail::ContextAccess::DrawContext(context);
        if (ui == nullptr) {
            return Result<NativeDockStyleToken>::Err(
                ErrorCode::InvalidState,
                "DGUI dock split resize policy requires an active UI scale environment",
                ErrorSubsystem::Editor);
        }
        const float resolvedMinimum = splitResize->minimumPaneExtentLogical * ui->scale.userScale;
        if (splitResize->axis == DockSplitAxis::Horizontal) {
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
    ImGui::PushStyleColor(ImGuiCol_Text, ThemeColor(theme, ui_theme::ColorRole::TextPrimary));
    ImGui::PushFont(nativeFont.Unwrap(), fontBinding.sizePx);

    NativeDockStyleToken token{.style = EncodeStyleDepth(15, 8), .fontPushed = true};
    token.restoreNativeWindowBorderHoverPadding = true;
    token.previousNativeWindowBorderHoverPadding = GImGui->WindowsBorderHoverPadding;
    GImGui->WindowsBorderHoverPadding = 4.0F;
    return Result<NativeDockStyleToken>::Ok(token);
}

auto PushNativeDockPaneStyle(const Context& context,
                             std::optional<ui_theme::FontBinding> fontOverride,
                             NativeDockPaneChromeMode chromeMode) -> Result<NativeDockStyleToken> {
    auto themeResult = ResolvedTheme(context, "DGUI dock pane style");
    if (themeResult.IsErr()) {
        return Result<NativeDockStyleToken>::Err(std::move(themeResult).TakeError());
    }
    const auto& theme = *themeResult.Unwrap();
    const auto fontBinding =
        fontOverride.value_or(theme.fonts[static_cast<std::size_t>(ui_theme::FontRole::Ui)]);
    if (!fontBinding.handle.IsValid() || !std::isfinite(fontBinding.sizePx) ||
        fontBinding.sizePx <= 0.0F) {
        return Result<NativeDockStyleToken>::Err(
            ErrorCode::InvalidData, "DGUI dock pane style requires the resolved Duct UI font",
            ErrorSubsystem::Editor);
    }
    auto nativeFont = ResolveNativeFont(fontBinding.handle, "DGUI dock pane style");
    if (nativeFont.IsErr()) {
        return Result<NativeDockStyleToken>::Err(std::move(nativeFont).TakeError());
    }

    const float padding =
        theme.metrics[static_cast<std::size_t>(ui_theme::MetricRole::DockTabPadding)];
    const float rounding =
        theme.metrics[static_cast<std::size_t>(ui_theme::MetricRole::BorderRadius)];
    if (!std::isfinite(padding) || padding < 0.0F || !std::isfinite(rounding) || rounding < 0.0F) {
        return Result<NativeDockStyleToken>::Err(ErrorCode::InvalidData,
                                                 "DGUI dock pane style metrics are invalid",
                                                 ErrorSubsystem::Editor);
    }
    if (chromeMode != NativeDockPaneChromeMode::Docked &&
        chromeMode != NativeDockPaneChromeMode::Floating) {
        return Result<NativeDockStyleToken>::Err(ErrorCode::InvalidData,
                                                 "DGUI dock pane chrome mode is invalid",
                                                 ErrorSubsystem::Editor);
    }
    const bool floating = chromeMode == NativeDockPaneChromeMode::Floating;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0F, 0.0F});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, floating ? 1.0F : 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, floating ? rounding : 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                        ImVec2{padding, std::max(2.0F, padding * 0.5F)});
    ImGui::PushStyleVar(ImGuiStyleVar_TabRounding, rounding);
    ImGui::PushStyleVar(ImGuiStyleVar_TabBorderSize, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_TabBarBorderSize, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_TabBarOverlineSize, 0.0F);

    const ImVec4 transparent = ThemeColor(theme, ui_theme::ColorRole::OverlayTransparent);
    const ImVec4 inactive = ThemeColor(theme, ui_theme::ColorRole::TabInactive);
    const ImVec4 hovered = ThemeColor(theme, ui_theme::ColorRole::SurfaceRaisedHover);
    const ImVec4 selected = ThemeColor(theme, ui_theme::ColorRole::SurfaceSelected);
    const ImVec4 titleBar = ThemeColor(theme, ui_theme::ColorRole::SurfaceChrome);
    ImGui::PushStyleColor(ImGuiCol_WindowBg,
                          floating ? ThemeColor(theme, ui_theme::ColorRole::SurfacePanel)
                                   : transparent);
    ImGui::PushStyleColor(ImGuiCol_Border,
                          floating ? ThemeColor(theme, ui_theme::ColorRole::Divider) : transparent);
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
    ImGui::PushStyleColor(ImGuiCol_Text, ThemeColor(theme, ui_theme::ColorRole::TextPrimary));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled,
                          ThemeColor(theme, ui_theme::ColorRole::TextSecondary));
    ImGui::PushFont(nativeFont.Unwrap(), fontBinding.sizePx);
    return Result<NativeDockStyleToken>::Ok(NativeDockStyleToken{
        .style = EncodeStyleDepth(15, 8),
        .fontPushed = true,
    });
}

auto PushNativeWindowStyle(bool noWindowPadding, bool noWindowBorder) noexcept -> NativeStyleToken {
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

auto PushNativeAuxiliaryHostStyle() noexcept -> NativeStyleToken {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0F, 0.0F});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
    return EncodeStyleDepth(0, 3);
}

auto PushNativePointerPreviewStyle() noexcept -> NativeStyleToken {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0F, 0.0F});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2{1.0F, 1.0F});
    return EncodeStyleDepth(0, 4);
}

auto PushNativeDragPreviewStyle(const Context& context) -> Result<NativeStyleToken> {
    DUCT_TRY_ASSIGN(auto text, context.ResolveColor(ui_theme::ColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(auto background, context.ResolveColor(ui_theme::ColorRole::SurfaceChrome));
    DUCT_TRY_ASSIGN(auto border, context.ResolveColor(ui_theme::ColorRole::Border));
    DUCT_TRY_ASSIGN(auto scale, context.LayoutScale());
    ImGui::PushStyleColor(ImGuiCol_Text, text);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, background);
    ImGui::PushStyleColor(ImGuiCol_Border, border);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2(6.0F * scale.Value(), 4.0F * scale.Value()));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 3.0F * scale.Value());
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, scale.Value());
    return Result<NativeStyleToken>::Ok(EncodeStyleDepth(3, 3));
}

auto PushNativeDragTargetStyle(const Context& context) -> Result<NativeStyleToken> {
    DUCT_TRY_ASSIGN(auto accent, context.ResolveColor(ui_theme::ColorRole::Accent));
    ImGui::PushStyleColor(ImGuiCol_DragDropTarget, accent);
    return Result<NativeStyleToken>::Ok(EncodeStyleDepth(1, 0));
}

auto PushNativeDockLeadingAccessoryStyle(const Context& context, float verticalPadding)
    -> Result<NativeStyleToken> {
    if (!std::isfinite(verticalPadding) || verticalPadding < 0.0F) {
        return Result<NativeStyleToken>::Err(
            ErrorCode::InvalidData,
            "DGUI dock leading accessory requires finite tab-bar vertical padding",
            ErrorSubsystem::Editor);
    }
    auto themeResult = ResolvedTheme(context, "DGUI dock leading accessory style");
    if (themeResult.IsErr()) {
        return Result<NativeStyleToken>::Err(std::move(themeResult).TakeError());
    }
    const auto& theme = *themeResult.Unwrap();
    const ImVec4 transparent = ThemeColor(theme, ui_theme::ColorRole::OverlayTransparent);
    ImGui::PushStyleColor(ImGuiCol_Tab, transparent);
    ImGui::PushStyleColor(ImGuiCol_TabHovered, transparent);
    ImGui::PushStyleColor(ImGuiCol_TabSelected, transparent);
    ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline, transparent);
    ImGui::PushStyleColor(ImGuiCol_TabDimmed, transparent);
    ImGui::PushStyleColor(ImGuiCol_TabDimmedSelected, transparent);
    ImGui::PushStyleColor(ImGuiCol_TabDimmedSelectedOverline, transparent);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                        ImVec2{ImGui::GetStyle().FramePadding.x, verticalPadding});
    return Result<NativeStyleToken>::Ok(EncodeStyleDepth(7, 1));
}

void PopNativeStyle(NativeStyleToken token) noexcept {
    const std::uint8_t colorCount = ColorCount(token);
    const std::uint8_t variableCount = VariableCount(token);
    if (colorCount > 0) {
        ImGui::PopStyleColor(static_cast<int>(colorCount));
    }
    if (variableCount > 0) {
        ImGui::PopStyleVar(static_cast<int>(variableCount));
    }
}

void PopNativeDockStyle(NativeDockStyleToken token) noexcept {
    if (token.fontPushed) {
        ImGui::PopFont();
    }
    PopNativeStyle(token.style);
    if (token.restoreNativeWindowBorderHoverPadding) {
        GImGui->WindowsBorderHoverPadding = token.previousNativeWindowBorderHoverPadding;
    }
}

} // namespace duct::dgui::detail
