#include "editor_product_style_sheet.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"

#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto FontForRole(const ui_theme::UiThemeRuntimeTokens& tokens,
                               ui_theme::UiFontRole role) -> Result<ui_theme::UiFontBinding> {
    const auto index = static_cast<std::size_t>(role);
    if (index >= tokens.fonts.size()) {
        return Result<ui_theme::UiFontBinding>::Err(
            ErrorCode::InvalidData, "Editor product font role is invalid", ErrorSubsystem::Editor);
    }
    const auto value = tokens.fonts[index];
    if (!value.handle.IsValid() || !std::isfinite(value.sizePx) || value.sizePx <= 0.0F) {
        return Result<ui_theme::UiFontBinding>::Err(
            ErrorCode::InvalidData, "Editor product theme contains an invalid font binding",
            ErrorSubsystem::Editor);
    }
    return Result<ui_theme::UiFontBinding>::Ok(value);
}

[[nodiscard]] auto BuildStyle(const EditorProductStyleSheetDesc& desc,
                              std::uint64_t styleGeneration) -> Result<EditorProductResolvedStyle> {
    if (desc.theme == nullptr || desc.theme->Current() == nullptr || desc.theme->Revision() == 0 ||
        desc.dpiGeneration == 0 || styleGeneration == 0) {
        return Result<EditorProductResolvedStyle>::Err(
            ErrorCode::InvalidData,
            "Editor product style sheet requires live theme and UI generations",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY(ui_runtime::ValidateUiScaleEnvironment(desc.scale));

    const auto& tokens = *desc.theme->Current();
    EditorProductResolvedStyle style{
        .disabledAlpha = tokens.disabledAlpha,
        .modalDimOpacity = tokens.modalDimOpacity,
        .scale = desc.scale,
        .themeRevision = desc.theme->Revision(),
        .dpiGeneration = desc.dpiGeneration,
        .styleGeneration = styleGeneration,
    };
    for (std::size_t index = 0; index < tokens.colors.size(); ++index) {
        const auto& color = tokens.colors[index];
        if (!std::isfinite(color.x) || !std::isfinite(color.y) || !std::isfinite(color.z) ||
            !std::isfinite(color.w)) {
            return Result<EditorProductResolvedStyle>::Err(
                ErrorCode::InvalidData, "Editor product style sheet found a non-finite theme color",
                ErrorSubsystem::Editor);
        }
        style.colors[index] = dgui::PackColor(color);
    }
    for (std::size_t index = 0; index < tokens.metrics.size(); ++index) {
        if (!std::isfinite(tokens.metrics[index]) || tokens.metrics[index] < 0.0F) {
            return Result<EditorProductResolvedStyle>::Err(
                ErrorCode::InvalidData, "Editor product style sheet found an invalid theme metric",
                ErrorSubsystem::Editor);
        }
        style.metrics[index] = tokens.metrics[index];
    }

    DUCT_TRY_ASSIGN(style.typography.chromeTitle,
                    FontForRole(tokens, ui_theme::UiFontRole::ChromeTitle));
    DUCT_TRY_ASSIGN(style.typography.panelTitle,
                    FontForRole(tokens, ui_theme::UiFontRole::PanelTitle));
    DUCT_TRY_ASSIGN(style.typography.deckSectionTitle,
                    FontForRole(tokens, ui_theme::UiFontRole::PanelTitleStrong));
    DUCT_TRY_ASSIGN(style.typography.body, FontForRole(tokens, ui_theme::UiFontRole::Body));
    DUCT_TRY_ASSIGN(style.typography.annotation,
                    FontForRole(tokens, ui_theme::UiFontRole::Annotation));
    return Result<EditorProductResolvedStyle>::Ok(std::move(style));
}

} // namespace

auto EditorProductResolvedStyle::Color(ui_theme::UiColorRole role) const
    -> Result<dgui::DguiColor> {
    const auto index = static_cast<std::size_t>(role);
    if (index >= colors.size()) {
        return Result<dgui::DguiColor>::Err(
            ErrorCode::InvalidData, "Editor product color role is invalid", ErrorSubsystem::Editor);
    }
    return Result<dgui::DguiColor>::Ok(colors[index]);
}

auto EditorProductResolvedStyle::Metric(ui_theme::UiMetricRole role) const -> Result<float> {
    const auto index = static_cast<std::size_t>(role);
    if (index >= metrics.size()) {
        return Result<float>::Err(ErrorCode::InvalidData, "Editor product metric role is invalid",
                                  ErrorSubsystem::Editor);
    }
    return Result<float>::Ok(metrics[index]);
}

auto EditorProductStyleSheet::Resolve(const EditorProductStyleSheetDesc& desc)
    -> Result<std::reference_wrapper<const EditorProductResolvedStyle>> {
    if (desc.theme == nullptr || desc.theme->Current() == nullptr || desc.theme->Revision() == 0 ||
        desc.dpiGeneration == 0) {
        return Result<std::reference_wrapper<const EditorProductResolvedStyle>>::Err(
            ErrorCode::InvalidData,
            "Editor product style sheet requires live theme and UI generation services",
            ErrorSubsystem::Editor);
    }
    auto scaleValid = ui_runtime::ValidateUiScaleEnvironment(desc.scale);
    if (scaleValid.IsErr()) {
        return Result<std::reference_wrapper<const EditorProductResolvedStyle>>::Err(
            std::move(scaleValid).TakeError());
    }
    const CacheKey requested{
        .theme = desc.theme,
        .scale = desc.scale,
        .themeRevision = desc.theme->Revision(),
        .dpiGeneration = desc.dpiGeneration,
    };
    if (hasValue_ && requested == key_) {
        return Result<std::reference_wrapper<const EditorProductResolvedStyle>>::Ok(
            std::cref(style_));
    }
    if (style_.styleGeneration == std::numeric_limits<std::uint64_t>::max()) {
        return Result<std::reference_wrapper<const EditorProductResolvedStyle>>::Err(
            ErrorCode::InvalidState, "Editor product style generation space is exhausted",
            ErrorSubsystem::Editor);
    }
    const std::uint64_t nextGeneration = style_.styleGeneration + 1;
    DUCT_TRY_ASSIGN(auto next, BuildStyle(desc, nextGeneration));
    style_ = std::move(next);
    key_ = requested;
    hasValue_ = true;
    return Result<std::reference_wrapper<const EditorProductResolvedStyle>>::Ok(std::cref(style_));
}

void EditorProductStyleSheet::Reset() noexcept {
    hasValue_ = false;
    key_ = {};
    style_ = {};
}

auto EditorProductStyleSheet::Generation() const noexcept -> std::uint64_t {
    return hasValue_ ? style_.styleGeneration : 0;
}

} // namespace duct::editor
