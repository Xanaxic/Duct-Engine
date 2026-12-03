#include "editor-app/app/product/editor_product_style_sheet.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"

#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto FontForRole(const ui_theme::RuntimeTokens& tokens, ui_theme::FontRole role)
    -> Result<ui_theme::FontBinding> {
    const auto index = static_cast<std::size_t>(role);
    if (index >= tokens.fonts.size()) {
        return Result<ui_theme::FontBinding>::Err(
            ErrorCode::InvalidData, "Editor product font role is invalid", ErrorSubsystem::Editor);
    }
    const auto value = tokens.fonts[index];
    if (!value.handle.IsValid() || !std::isfinite(value.sizePx) || value.sizePx <= 0.0F) {
        return Result<ui_theme::FontBinding>::Err(
            ErrorCode::InvalidData, "Editor product theme contains an invalid font binding",
            ErrorSubsystem::Editor);
    }
    return Result<ui_theme::FontBinding>::Ok(value);
}

[[nodiscard]] auto BuildStyle(const ProductStyleSheetDesc& desc, std::uint64_t styleGeneration)
    -> Result<ProductResolvedStyle> {
    if (desc.theme == nullptr || desc.theme->Current() == nullptr || desc.theme->Revision() == 0 ||
        desc.dpiGeneration == 0 || styleGeneration == 0) {
        return Result<ProductResolvedStyle>::Err(
            ErrorCode::InvalidData,
            "Editor product style sheet requires live theme and UI generations",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY(ui_runtime::ValidateScaleEnvironment(desc.scale));

    const auto& tokens = *desc.theme->Current();
    ProductResolvedStyle style{
        .modalDim = dgui::PackColor({0.0F, 0.0F, 0.0F, tokens.modalDimOpacity}),
        .scale = desc.scale,
        .styleGeneration = styleGeneration,
    };
    for (std::size_t index = 0; index < tokens.colors.size(); ++index) {
        const auto& color = tokens.colors[index];
        if (!std::isfinite(color.x) || !std::isfinite(color.y) || !std::isfinite(color.z) ||
            !std::isfinite(color.w)) {
            return Result<ProductResolvedStyle>::Err(
                ErrorCode::InvalidData, "Editor product style sheet found a non-finite theme color",
                ErrorSubsystem::Editor);
        }
        style.colors[index] = dgui::PackColor(color);
    }
    for (std::size_t index = 0; index < tokens.metrics.size(); ++index) {
        if (!std::isfinite(tokens.metrics[index]) || tokens.metrics[index] < 0.0F) {
            return Result<ProductResolvedStyle>::Err(
                ErrorCode::InvalidData, "Editor product style sheet found an invalid theme metric",
                ErrorSubsystem::Editor);
        }
        style.metrics[index] = tokens.metrics[index];
    }

    DUCT_TRY_ASSIGN(style.typography.chromeTitle,
                    FontForRole(tokens, ui_theme::FontRole::ChromeTitle));
    DUCT_TRY_ASSIGN(style.typography.panelTitle,
                    FontForRole(tokens, ui_theme::FontRole::PanelTitle));
    DUCT_TRY_ASSIGN(style.typography.deckSectionTitle,
                    FontForRole(tokens, ui_theme::FontRole::PanelTitleStrong));
    DUCT_TRY_ASSIGN(style.typography.body, FontForRole(tokens, ui_theme::FontRole::Body));
    DUCT_TRY_ASSIGN(style.typography.annotation,
                    FontForRole(tokens, ui_theme::FontRole::Annotation));
    DUCT_TRY_ASSIGN(style.typography.mono, FontForRole(tokens, ui_theme::FontRole::Mono));
    return Result<ProductResolvedStyle>::Ok(std::move(style));
}

} // namespace

auto ProductResolvedStyle::Color(ui_theme::ColorRole role) const -> Result<dgui::Color> {
    const auto index = static_cast<std::size_t>(role);
    if (index >= colors.size()) {
        return Result<dgui::Color>::Err(
            ErrorCode::InvalidData, "Editor product color role is invalid", ErrorSubsystem::Editor);
    }
    return Result<dgui::Color>::Ok(colors[index]);
}

auto ProductResolvedStyle::Metric(ui_theme::MetricRole role) const -> Result<float> {
    const auto index = static_cast<std::size_t>(role);
    if (index >= metrics.size()) {
        return Result<float>::Err(ErrorCode::InvalidData, "Editor product metric role is invalid",
                                  ErrorSubsystem::Editor);
    }
    return Result<float>::Ok(metrics[index]);
}

auto ProductStyleSheet::Resolve(const ProductStyleSheetDesc& desc)
    -> Result<std::reference_wrapper<const ProductResolvedStyle>> {
    if (desc.theme == nullptr || desc.theme->Current() == nullptr || desc.theme->Revision() == 0 ||
        desc.dpiGeneration == 0) {
        return Result<std::reference_wrapper<const ProductResolvedStyle>>::Err(
            ErrorCode::InvalidData,
            "Editor product style sheet requires live theme and UI generation services",
            ErrorSubsystem::Editor);
    }
    auto scaleValid = ui_runtime::ValidateScaleEnvironment(desc.scale);
    if (scaleValid.IsErr()) {
        return Result<std::reference_wrapper<const ProductResolvedStyle>>::Err(
            std::move(scaleValid).TakeError());
    }
    const CacheKey requested{
        .theme = desc.theme,
        .scale = desc.scale,
        .themeRevision = desc.theme->Revision(),
        .dpiGeneration = desc.dpiGeneration,
    };
    if (hasValue_ && requested == key_) {
        return Result<std::reference_wrapper<const ProductResolvedStyle>>::Ok(std::cref(style_));
    }
    if (style_.styleGeneration == std::numeric_limits<std::uint64_t>::max()) {
        return Result<std::reference_wrapper<const ProductResolvedStyle>>::Err(
            ErrorCode::InvalidState, "Editor product style generation space is exhausted",
            ErrorSubsystem::Editor);
    }
    const std::uint64_t nextGeneration = style_.styleGeneration + 1;
    DUCT_TRY_ASSIGN(auto next, BuildStyle(desc, nextGeneration));
    style_ = std::move(next);
    key_ = requested;
    hasValue_ = true;
    return Result<std::reference_wrapper<const ProductResolvedStyle>>::Ok(std::cref(style_));
}

void ProductStyleSheet::Reset() noexcept {
    hasValue_ = false;
    key_ = {};
    style_ = {};
}

auto ProductStyleSheet::Generation() const noexcept -> std::uint64_t {
    return hasValue_ ? style_.styleGeneration : 0;
}

} // namespace duct::editor
