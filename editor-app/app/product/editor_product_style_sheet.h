#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace duct::editor {

struct EditorProductTypography {
    ui_theme::UiFontBinding chromeTitle{};
    ui_theme::UiFontBinding panelTitle{};
    ui_theme::UiFontBinding deckSectionTitle{};
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct EditorProductResolvedStyle {
    std::array<dgui::DguiColor, ui_theme::kUiColorRoleCount> colors{};
    std::array<float, ui_theme::kUiMetricRoleCount> metrics{};
    EditorProductTypography typography{};
    float disabledAlpha = 0.5F;
    float modalDimOpacity = 0.68F;
    float dpiScale = 1.0F;
    std::uint64_t themeRevision = 0;
    std::uint64_t dpiGeneration = 0;
    std::uint64_t styleGeneration = 0;

    [[nodiscard]] auto Color(ui_theme::UiColorRole role) const -> Result<dgui::DguiColor>;
    [[nodiscard]] auto Metric(ui_theme::UiMetricRole role) const -> Result<float>;
};

struct EditorProductStyleSheetDesc {
    const ui_theme::UiThemeRuntimeStore* theme = nullptr;
    ui_theme::IUiFontResolver* fontResolver = nullptr;
    float dpiScale = 1.0F;
    // DGUI runtime generation. A DPI rebuild creates a new generation even if
    // the numerical scale happens to remain the same.
    std::uint64_t dpiGeneration = 0;
};

// Cached projection of runtime theme tokens into the exact colors, metrics and
// font bindings consumed by the approved Editor surfaces. The cache is rebuilt
// only when the theme revision or DGUI/DPI generation changes.
class EditorProductStyleSheet final {
  public:
    [[nodiscard]] auto Resolve(const EditorProductStyleSheetDesc& desc)
        -> Result<std::reference_wrapper<const EditorProductResolvedStyle>>;
    void Reset() noexcept;
    [[nodiscard]] auto Generation() const noexcept -> std::uint64_t;

  private:
    struct CacheKey {
        const ui_theme::UiThemeRuntimeStore* theme = nullptr;
        ui_theme::IUiFontResolver* fontResolver = nullptr;
        float dpiScale = 1.0F;
        std::uint64_t themeRevision = 0;
        std::uint64_t dpiGeneration = 0;

        friend auto operator==(const CacheKey&, const CacheKey&) noexcept -> bool = default;
    };

    bool hasValue_ = false;
    CacheKey key_{};
    EditorProductResolvedStyle style_{};
};

} // namespace duct::editor
