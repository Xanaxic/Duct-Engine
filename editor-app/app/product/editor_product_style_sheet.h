#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace duct::editor {

struct ProductTypography {
    ui_theme::FontBinding chromeTitle{};
    ui_theme::FontBinding panelTitle{};
    ui_theme::FontBinding deckSectionTitle{};
    ui_theme::FontBinding body{};
    ui_theme::FontBinding annotation{};
    ui_theme::FontBinding mono{};
};

struct ProductPalette {
    dgui::Color chrome = 0;
    dgui::Color canvas = 0;
    dgui::Color browser = 0;
    dgui::Color panel = 0;
    dgui::Color contextToolbar = 0;
    dgui::Color toolbar = 0;
    dgui::Color raised = 0;
    dgui::Color raisedHover = 0;
    dgui::Color control = 0;
    dgui::Color controlHover = 0;
    dgui::Color inset = 0;
    dgui::Color thumbnail = 0;
    dgui::Color popup = 0;
    dgui::Color border = 0;
    dgui::Color borderStrong = 0;
    dgui::Color divider = 0;
    dgui::Color text = 0;
    dgui::Color textSecondary = 0;
    dgui::Color textMuted = 0;
    dgui::Color textOnAccent = 0;
    dgui::Color accent = 0;
    dgui::Color accentHigh = 0;
    dgui::Color accentBorder = 0;
    dgui::Color surfaceActive = 0;
    dgui::Color surfaceSelected = 0;
    dgui::Color shadow = 0;
    dgui::Color info = 0;
    dgui::Color success = 0;
    dgui::Color warning = 0;
    dgui::Color error = 0;
    dgui::Color dangerHover = 0;
    dgui::Color gizmoX = 0;
    dgui::Color gizmoY = 0;
    dgui::Color gizmoZ = 0;
};

struct ProductResolvedStyle {
    std::array<dgui::Color, ui_theme::kColorRoleCount> colors{};
    std::array<float, ui_theme::kMetricRoleCount> metrics{};
    ProductTypography typography{};
    dgui::Color modalDim = 0;
    ui_runtime::ScaleEnvironment scale{};
    std::uint64_t styleGeneration = 0;

    [[nodiscard]] auto Color(ui_theme::ColorRole role) const -> Result<dgui::Color>;
    [[nodiscard]] auto Metric(ui_theme::MetricRole role) const -> Result<float>;
};

struct ProductStyleSheetDesc {
    const ui_theme::RuntimeStore* theme = nullptr;
    ui_runtime::ScaleEnvironment scale{};
    // DGUI runtime generation. A DPI rebuild creates a new generation even if
    // the numerical scale happens to remain the same.
    std::uint64_t dpiGeneration = 0;
};

// Cached projection of runtime theme tokens into the exact colors, metrics and
// font bindings consumed by the approved Editor surfaces. The cache is rebuilt
// only when the theme revision or DGUI/DPI generation changes.
class ProductStyleSheet final {
  public:
    [[nodiscard]] auto Resolve(const ProductStyleSheetDesc& desc)
        -> Result<std::reference_wrapper<const ProductResolvedStyle>>;
    void Reset() noexcept;
    [[nodiscard]] auto Generation() const noexcept -> std::uint64_t;

  private:
    struct CacheKey {
        const ui_theme::RuntimeStore* theme = nullptr;
        ui_runtime::ScaleEnvironment scale{};
        std::uint64_t themeRevision = 0;
        std::uint64_t dpiGeneration = 0;

        friend auto operator==(const CacheKey&, const CacheKey&) noexcept -> bool = default;
    };

    bool hasValue_ = false;
    CacheKey key_{};
    ProductResolvedStyle style_{};
};

} // namespace duct::editor
