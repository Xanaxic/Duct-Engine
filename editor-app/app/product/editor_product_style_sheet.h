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
};

struct ProductResolvedStyle {
    std::array<dgui::Color, ui_theme::kColorRoleCount> colors{};
    std::array<float, ui_theme::kMetricRoleCount> metrics{};
    ProductTypography typography{};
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
