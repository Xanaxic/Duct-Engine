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

enum class RenderMode : std::uint8_t { Lit, Wireframe, IndirectOff, IndirectOnly, AOOnly };

struct CellModel {
    std::string_view stableId;
    std::string_view viewLabel;
    RenderMode renderMode = RenderMode::Lit;
};

struct Model {
    std::span<const CellModel> cells;
    std::string_view activeCellId;
    std::span<const std::string_view> stats;
    std::string_view toolLabel;
    std::string_view coordinateSummary;
    LayoutMode layoutMode = LayoutMode::Single;
    bool layoutControlEnabled = true;
    bool splitLayoutControlEnabled = true;
    bool wireframeAvailable = false;
    bool gridControlEnabled = false;
    bool boundsControlEnabled = false;
    bool volumeBoundsControlEnabled = false;
    bool iconsControlEnabled = false;
    bool reflectionProbesControlEnabled = false;
    bool irradianceVolumesControlEnabled = false;
    std::string_view iconsDisabledReason{};
    std::string_view boundsDisabledReason{};
    std::string_view volumeBoundsDisabledReason{};
    std::array<bool, 4> gridVisible{true, true, true, true};
    std::array<bool, 4> boundsVisible{false, false, false, false};
    std::array<bool, 4> volumeBoundsVisible{true, true, true, true};
    std::array<bool, 4> iconsVisible{true, true, true, true};
    std::array<bool, 4> reflectionProbesVisible{true, true, true, true};
    std::array<bool, 4> irradianceVolumesVisible{true, true, true, true};
};

struct Layout {
    dgui::Rect viewport{};
    std::array<dgui::Rect, 4> cells{};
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

struct SplitRatios {
    float x = 0.5F;
    float y = 0.5F;
    auto operator==(const SplitRatios&) const -> bool = default;
};

enum class SplitterAxes : std::uint8_t { None, X, Y, Both };
enum class SplitterPhase : std::uint8_t { Begin, Preview, Commit, Cancel };

struct SplitterGesture {
    LayoutMode layoutMode = LayoutMode::Single;
    SplitterAxes axes = SplitterAxes::None;
    SplitRatios ratios{};
    // Controller captures the ratio anchor at Begin; previews only change ratios.
    SplitRatios anchorRatios{};
    dgui::Vec2 anchorPointer{};
};

struct ResizeSplitterIntent {
    SplitterPhase phase = SplitterPhase::Preview;
    SplitterGesture gesture{};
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

struct SetRenderModeIntent {
    std::size_t slot = 0;
    RenderMode renderMode = RenderMode::Lit;
};

struct SetGridVisibleIntent {
    std::size_t slot = 0;
    bool visible = true;
};
struct SetBoundsVisibleIntent {
    std::size_t slot = 0;
    bool visible = false;
};

struct SetVolumeBoundsVisibleIntent {
    std::size_t slot = 0;
    bool visible = true;
};

struct SetIconsVisibleIntent {
    std::size_t slot = 0;
    bool visible = true;
};

struct SetReflectionProbesVisibleIntent {
    std::size_t slot = 0;
    bool visible = true;
};

struct SetIrradianceVolumesVisibleIntent {
    std::size_t slot = 0;
    bool visible = true;
};

struct DropAssetIntoSceneIntent {
    AssetDragPayload payload;
    dgui::Vec2 pointerPosition;
    dgui::Rect imageRect;
    float dpiScale = 1.0F;
    std::size_t slot = 0;
};

using Intent =
    std::variant<SetLayoutIntent, SetProjectionIntent, SetRenderModeIntent,
                 DropAssetIntoSceneIntent, ResizeSplitterIntent, SetIconsVisibleIntent,
                 SetReflectionProbesVisibleIntent, SetIrradianceVolumesVisibleIntent,
                 SetGridVisibleIntent, SetBoundsVisibleIntent, SetVolumeBoundsVisibleIntent>;

struct Desc {
    Layout layout{};
    Model model{};
    Fonts fonts{};
    Style style{};
    ui_runtime::LayoutScale uiScale;
    bool interactionEnabled = true;
    const dgui::Context& context;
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
