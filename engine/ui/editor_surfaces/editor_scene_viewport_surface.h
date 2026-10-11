#pragma once
#include "editor_asset_drag_payload.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::editor::scene_viewport {

enum class LayoutMode : std::uint8_t {
    Single,
    TwoColumns,
    TwoRows,
    Three,
    Four,
};

[[nodiscard]] constexpr auto VisibleCellCount(LayoutMode mode) noexcept -> std::size_t {
    switch (mode) {
    case LayoutMode::Single:
        return 1;
    case LayoutMode::TwoColumns:
    case LayoutMode::TwoRows:
        return 2;
    case LayoutMode::Three:
        return 3;
    case LayoutMode::Four:
        return 4;
    }
    return 0;
}

struct CellModel {
    std::string_view stableId;
    std::string_view viewLabel;
};

struct Model {
    std::span<const CellModel> cells;
    std::string_view activeCellId;
    std::span<const std::string_view> stats;
    std::string_view toolLabel;
    std::string_view coordinateSummary;
    LayoutMode layoutMode = LayoutMode::Single;
    bool layoutControlEnabled = true;
};

struct Layout {
    dgui::Rect viewport{};
    std::array<dgui::Rect, 4> cells{};
    float occludedBottom = 0.0F;
};

using ChromeRects = std::array<dgui::Rect, 5>; // Layout control and four view rows.

struct Fonts {
    ui_theme::FontBinding body{};
};

struct Style {
    dgui::Color canvas = 0;
    dgui::Color borderStrong = 0;
    dgui::Color text = 0;
    dgui::Color textSecondary = 0;
    dgui::Color textMuted = 0;
    dgui::Color accent = 0;
    dgui::Color accentHigh = 0;
    dgui::Color shadow = 0;
};

struct SetLayoutIntent {
    LayoutMode mode = LayoutMode::Single;
};

enum class Projection : std::uint8_t {
    Perspective,
    Top,
    Front,
    Left,
    Right,
};

struct SetProjectionIntent {
    std::size_t slot = 0;
    Projection projection = Projection::Perspective;
};

struct DropAssetIntoSceneIntent {
    AssetDragPayload payload;
    dgui::Vec2 pointerPosition;
    dgui::Rect imageRect;
    float dpiScale = 1.0F;
    std::size_t slot = 0;
};

using Intent = std::variant<SetLayoutIntent, SetProjectionIntent, DropAssetIntoSceneIntent>;

struct Desc {
    Layout layout{};
    Model model{};
    Fonts fonts{};
    Style style{};
    ui_runtime::LayoutScale uiScale;
    bool interactionEnabled = true;
    const dgui::Context* context = nullptr;
};

struct DrawResult {
    std::vector<Intent> intents;
};

[[nodiscard]] auto IsValidLayoutMode(LayoutMode mode) noexcept -> bool;
[[nodiscard]] auto ValidateModel(const Model& model) -> Result<void>;
[[nodiscard]] auto ValidateLayout(const Layout& layout) -> Result<void>;
[[nodiscard]] auto Draw(dgui::Canvas& canvas, const Desc& desc) -> Result<DrawResult>;
[[nodiscard]] auto ChromeContainsPointer(const ChromeRects& rects, dgui::Vec2 pointer) noexcept
    -> bool;
[[nodiscard]] auto BuildChromeRects(const Layout& layout, const Model& model, const Fonts& fonts,
                                    ui_runtime::LayoutScale uiScale) -> Result<ChromeRects>;

} // namespace duct::editor::scene_viewport
