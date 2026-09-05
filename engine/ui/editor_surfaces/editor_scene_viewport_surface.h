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

enum class EditorSceneViewportLayoutMode : std::uint8_t {
    Single,
    Quad,
};

enum class EditorSceneViewportTransportState : std::uint8_t {
    Stopped,
    Playing,
    Paused,
};

enum class EditorSceneViewportTransportAction : std::uint8_t {
    Play,
    Pause,
    Stop,
};

struct EditorSceneViewportCellModel {
    std::string_view stableId;
    std::string_view viewLabel;
};

struct EditorSceneViewportModel {
    std::span<const EditorSceneViewportCellModel> cells;
    std::string_view activeCellId;
    std::span<const std::string_view> stats;
    std::string_view toolLabel;
    std::string_view coordinateSummary;
    EditorSceneViewportLayoutMode layoutMode = EditorSceneViewportLayoutMode::Single;
    EditorSceneViewportTransportState transport = EditorSceneViewportTransportState::Stopped;
    bool layoutControlEnabled = true;
    bool transportControlsEnabled = true;
};

struct EditorSceneViewportLayout {
    dgui::DguiRect viewport{};
    std::array<dgui::DguiRect, 4> cells{};
    float occludedBottom = 0.0F;
};

struct EditorSceneViewportFonts {
    ui_theme::UiFontBinding body{};
};

struct EditorSceneViewportStyle {
    dgui::DguiColor canvas = 0;
    dgui::DguiColor borderStrong = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor textSecondary = 0;
    dgui::DguiColor textMuted = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor accentHigh = 0;
    dgui::DguiColor shadow = 0;
    dgui::DguiColor success = 0;
    dgui::DguiColor warning = 0;
    dgui::DguiColor error = 0;
};

struct EditorSetSceneViewportLayoutIntent {
    EditorSceneViewportLayoutMode mode = EditorSceneViewportLayoutMode::Single;
};

struct EditorSelectSceneViewportCellIntent {
    std::string stableId;
};

struct EditorRequestSceneViewportTransportIntent {
    EditorSceneViewportTransportAction action = EditorSceneViewportTransportAction::Play;
};

struct EditorDropAssetIntoSceneIntent {
    EditorAssetDragPayload payload;
    dgui::DguiVec2 pointerPosition;
    dgui::DguiRect imageRect;
    float dpiScale = 1.0F;
};

using EditorSceneViewportIntent =
    std::variant<EditorSetSceneViewportLayoutIntent, EditorSelectSceneViewportCellIntent,
                 EditorRequestSceneViewportTransportIntent, EditorDropAssetIntoSceneIntent>;

struct EditorSceneViewportDesc {
    EditorSceneViewportLayout layout{};
    EditorSceneViewportModel model{};
    EditorSceneViewportFonts fonts{};
    EditorSceneViewportStyle style{};
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

struct EditorSceneViewportResult {
    std::vector<EditorSceneViewportIntent> intents;
};

[[nodiscard]] auto IsValidEditorSceneViewportLayoutMode(EditorSceneViewportLayoutMode mode) noexcept
    -> bool;
[[nodiscard]] auto
IsValidEditorSceneViewportTransportState(EditorSceneViewportTransportState state) noexcept -> bool;
[[nodiscard]] auto ValidateEditorSceneViewportModel(const EditorSceneViewportModel& model)
    -> Result<void>;
[[nodiscard]] auto ValidateEditorSceneViewportLayout(const EditorSceneViewportLayout& layout)
    -> Result<void>;
[[nodiscard]] auto DrawEditorSceneViewport(dgui::DguiCanvas& canvas,
                                           const EditorSceneViewportDesc& desc)
    -> Result<EditorSceneViewportResult>;
[[nodiscard]] auto EditorSceneViewportChromeContainsPointer(const EditorSceneViewportLayout& layout,
                                                            const EditorSceneViewportModel& model,
                                                            ui_runtime::UiLayoutScale uiScale,
                                                            dgui::DguiVec2 pointer) noexcept
    -> bool;

} // namespace duct::editor
