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
    Quad,
};

enum class TransportState : std::uint8_t {
    Stopped,
    Playing,
    Paused,
};

enum class TransportAction : std::uint8_t {
    Play,
    Pause,
    Stop,
};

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
    TransportState transport = TransportState::Stopped;
    bool layoutControlEnabled = true;
    bool transportControlsEnabled = true;
};

struct Layout {
    dgui::Rect viewport{};
    std::array<dgui::Rect, 4> cells{};
    float occludedBottom = 0.0F;
};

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
    dgui::Color success = 0;
    dgui::Color warning = 0;
    dgui::Color error = 0;
};

struct SetLayoutIntent {
    LayoutMode mode = LayoutMode::Single;
};

struct SelectCellIntent {
    std::string stableId;
};

struct RequestTransportIntent {
    TransportAction action = TransportAction::Play;
};

struct DropAssetIntoSceneIntent {
    AssetDragPayload payload;
    dgui::Vec2 pointerPosition;
    dgui::Rect imageRect;
    float dpiScale = 1.0F;
};

using Intent = std::variant<SetLayoutIntent, SelectCellIntent, RequestTransportIntent,
                            DropAssetIntoSceneIntent>;

struct Desc {
    Layout layout{};
    Model model{};
    Fonts fonts{};
    Style style{};
    ui_runtime::LayoutScale uiScale;
    bool interactionEnabled = true;
};

struct DrawResult {
    std::vector<Intent> intents;
};

[[nodiscard]] auto IsValidLayoutMode(LayoutMode mode) noexcept -> bool;
[[nodiscard]] auto IsValidTransportState(TransportState state) noexcept -> bool;
[[nodiscard]] auto ValidateModel(const Model& model) -> Result<void>;
[[nodiscard]] auto ValidateLayout(const Layout& layout) -> Result<void>;
[[nodiscard]] auto Draw(dgui::Canvas& canvas, const Desc& desc) -> Result<DrawResult>;
[[nodiscard]] auto ChromeContainsPointer(const Layout& layout, const Model& model,
                                         ui_runtime::LayoutScale uiScale,
                                         dgui::Vec2 pointer) noexcept -> bool;

} // namespace duct::editor::scene_viewport
