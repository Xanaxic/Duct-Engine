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

namespace duct::editor {

enum class SceneViewportLayoutMode : std::uint8_t {
    Single,
    Quad,
};

enum class SceneViewportTransportState : std::uint8_t {
    Stopped,
    Playing,
    Paused,
};

enum class SceneViewportTransportAction : std::uint8_t {
    Play,
    Pause,
    Stop,
};

struct SceneViewportCellModel {
    std::string_view stableId;
    std::string_view viewLabel;
};

struct SceneViewportModel {
    std::span<const SceneViewportCellModel> cells;
    std::string_view activeCellId;
    std::span<const std::string_view> stats;
    std::string_view toolLabel;
    std::string_view coordinateSummary;
    SceneViewportLayoutMode layoutMode = SceneViewportLayoutMode::Single;
    SceneViewportTransportState transport = SceneViewportTransportState::Stopped;
    bool layoutControlEnabled = true;
    bool transportControlsEnabled = true;
};

struct SceneViewportLayout {
    dgui::Rect viewport{};
    std::array<dgui::Rect, 4> cells{};
    float occludedBottom = 0.0F;
};

struct SceneViewportFonts {
    ui_theme::UiFontBinding body{};
};

struct SceneViewportStyle {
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

struct SetSceneViewportLayoutIntent {
    SceneViewportLayoutMode mode = SceneViewportLayoutMode::Single;
};

struct SelectSceneViewportCellIntent {
    std::string stableId;
};

struct RequestSceneViewportTransportIntent {
    SceneViewportTransportAction action = SceneViewportTransportAction::Play;
};

struct DropAssetIntoSceneIntent {
    AssetDragPayload payload;
    dgui::Vec2 pointerPosition;
    dgui::Rect imageRect;
    float dpiScale = 1.0F;
};

using SceneViewportIntent =
    std::variant<SetSceneViewportLayoutIntent, SelectSceneViewportCellIntent,
                 RequestSceneViewportTransportIntent, DropAssetIntoSceneIntent>;

struct SceneViewportDesc {
    SceneViewportLayout layout{};
    SceneViewportModel model{};
    SceneViewportFonts fonts{};
    SceneViewportStyle style{};
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

struct SceneViewportResult {
    std::vector<SceneViewportIntent> intents;
};

[[nodiscard]] auto IsValidSceneViewportLayoutMode(SceneViewportLayoutMode mode) noexcept
    -> bool;
[[nodiscard]] auto
IsValidSceneViewportTransportState(SceneViewportTransportState state) noexcept -> bool;
[[nodiscard]] auto ValidateSceneViewportModel(const SceneViewportModel& model)
    -> Result<void>;
[[nodiscard]] auto ValidateSceneViewportLayout(const SceneViewportLayout& layout)
    -> Result<void>;
[[nodiscard]] auto DrawSceneViewport(dgui::Canvas& canvas,
                                           const SceneViewportDesc& desc)
    -> Result<SceneViewportResult>;
[[nodiscard]] auto SceneViewportChromeContainsPointer(const SceneViewportLayout& layout,
                                                            const SceneViewportModel& model,
                                                            ui_runtime::UiLayoutScale uiScale,
                                                            dgui::Vec2 pointer) noexcept
    -> bool;

} // namespace duct::editor
