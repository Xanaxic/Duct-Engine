#include "editor_product_style_sheet.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"

#include <array>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

constexpr float kChromeTitleSize = 13.0F;
constexpr float kPanelTitleSize = 12.0F;
constexpr float kBodySize = 11.0F;
constexpr float kAnnotationSize = 10.0F;

[[nodiscard]] auto ResolveFont(ui_theme::IUiFontResolver& resolver, float logicalSize,
                               float dpiScale, std::string_view style, std::string_view role)
    -> Result<ui_theme::UiFontBinding> {
    auto binding = resolver.ResolveFont(ui_theme::UiFontSpec{
        .family = "Inter",
        .style = std::string(style),
        .sizePx = logicalSize * dpiScale,
    });
    if (binding.IsErr()) {
        return duct::PropagateError(std::move(binding).TakeError(),
                                    "Editor product " + std::string(role) + " font");
    }
    const auto value = binding.Unwrap();
    if (!value.handle.IsValid() || !std::isfinite(value.sizePx) || value.sizePx <= 0.0F) {
        return Result<ui_theme::UiFontBinding>::Err(
            ErrorCode::InvalidData,
            "Editor product style resolver returned an invalid font binding",
            ErrorSubsystem::Editor);
    }
    return Result<ui_theme::UiFontBinding>::Ok(value);
}

[[nodiscard]] auto BuildStyle(const EditorProductStyleSheetDesc& desc,
                              std::uint64_t styleGeneration) -> Result<EditorProductResolvedStyle> {
    if (desc.theme == nullptr || desc.fontResolver == nullptr || desc.theme->Current() == nullptr ||
        desc.theme->Revision() == 0 || !std::isfinite(desc.dpiScale) || desc.dpiScale <= 0.0F ||
        desc.dpiScale > 8.0F || desc.dpiGeneration == 0 || styleGeneration == 0) {
        return Result<EditorProductResolvedStyle>::Err(
            ErrorCode::InvalidData,
            "Editor product style sheet requires live theme, font, and DPI generations",
            ErrorSubsystem::Editor);
    }

    const auto& tokens = *desc.theme->Current();
    EditorProductResolvedStyle style{
        .disabledAlpha = tokens.disabledAlpha,
        .modalDimOpacity = tokens.modalDimOpacity,
        .dpiScale = desc.dpiScale,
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
                    ResolveFont(*desc.fontResolver, kChromeTitleSize, desc.dpiScale, "Regular",
                                "chrome title"));
    DUCT_TRY_ASSIGN(
        style.typography.panelTitle,
        ResolveFont(*desc.fontResolver, kPanelTitleSize, desc.dpiScale, "Regular", "panel title"));
    DUCT_TRY_ASSIGN(style.typography.deckSectionTitle,
                    ResolveFont(*desc.fontResolver, kPanelTitleSize, desc.dpiScale, "SemiBold",
                                "deck section title"));
    DUCT_TRY_ASSIGN(style.typography.body,
                    ResolveFont(*desc.fontResolver, kBodySize, desc.dpiScale, "Regular", "body"));
    DUCT_TRY_ASSIGN(
        style.typography.annotation,
        ResolveFont(*desc.fontResolver, kAnnotationSize, desc.dpiScale, "Regular", "annotation"));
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
    if (desc.theme == nullptr || desc.fontResolver == nullptr || desc.theme->Current() == nullptr ||
        desc.theme->Revision() == 0 || !std::isfinite(desc.dpiScale) || desc.dpiScale <= 0.0F ||
        desc.dpiScale > 8.0F || desc.dpiGeneration == 0) {
        return Result<std::reference_wrapper<const EditorProductResolvedStyle>>::Err(
            ErrorCode::InvalidData,
            "Editor product style sheet requires live theme, font, and DPI services",
            ErrorSubsystem::Editor);
    }
    const CacheKey requested{
        .theme = desc.theme,
        .fontResolver = desc.fontResolver,
        .dpiScale = desc.dpiScale,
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
