#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/editor_surfaces/editor_scene_context_deck_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_tool.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::editor {

struct ToolboxMetrics {
    float toolRailWidth = 40.0F;
    float paneGap = 0.0F;
    float minimumContextDeckWidth = 100.0F;
    float contextDeckHeaderHeight = 28.0F;
};

struct ToolboxModel {
    SceneTool selectedTool = SceneTool::Select;
    bool contextDeckOpen = true;
    std::array<bool, kSceneToolCount> toolEnabled{true, true, true, true, true, true, true};
    std::array<std::string, kSceneToolCount> toolShortcuts{};
    bool contextDeckControlsEnabled = true;
    std::array<SceneContextDeckModel, kSceneToolCount> contextDecks{};
};

struct ToolboxFonts {
    ui_theme::FontBinding panelTitle{};
    ui_theme::FontBinding deckSectionTitle{};
    ui_theme::FontBinding body{};
    ui_theme::FontBinding annotation{};
};

struct ToolboxToolRailStyle {
    dgui::Color surface = 0;
    dgui::Color selectedSurface = 0;
    dgui::Color accent = 0;
    dgui::Color primaryText = 0;
    dgui::Color secondaryText = 0;
    dgui::Color mutedText = 0;
    dgui::Color tooltipSurface = 0;
    dgui::Color tooltipBorder = 0;
    dgui::Color tooltipShortcut = 0;
};

struct ToolboxStyle {
    ToolboxToolRailStyle toolRail{};
    SceneContextDeckStyle contextDeck{};
};

struct ToolboxSurfaceDesc {
    dgui::Rect contentRect{};
    ToolboxMetrics metrics{};
    ToolboxModel model{};
    ToolboxFonts fonts{};
    ToolboxStyle style{};
    dgui::InputState input{};
    ui_runtime::LayoutScale uiScale;
    float toolRailScrollOffset = 0.0F;
    bool interactionEnabled = true;
};

struct SelectToolboxToolIntent {
    SceneTool tool = SceneTool::Select;
};

struct SetToolboxContextDeckOpenIntent {
    bool open = true;
};

using ToolboxIntent =
    std::variant<SelectToolboxToolIntent, SetToolboxContextDeckOpenIntent, SceneContextDeckIntent>;

struct ToolboxSurfaceResult {
    std::vector<ToolboxIntent> intents;
    float nextToolRailScrollOffset = 0.0F;
    // Tool that owns the Deck intents emitted this frame (the actually drawn deck). Nullopt
    // when the deck was closed or not materialized, so any Deck intent alongside it is invalid.
    std::optional<SceneTool> contextDeckTool{std::nullopt};
};

[[nodiscard]] auto ToolboxToolLabel(SceneTool tool) -> Result<std::string_view>;
[[nodiscard]] auto ToolboxToolRailRect(const ToolboxSurfaceDesc& desc) noexcept -> dgui::Rect;
[[nodiscard]] auto ToolboxContextDeckRect(const ToolboxSurfaceDesc& desc) noexcept -> dgui::Rect;
[[nodiscard]] auto ValidateToolbox(const ToolboxSurfaceDesc& desc) -> Result<void>;
[[nodiscard]] auto DrawToolbox(dgui::Canvas& canvas, dgui::Canvas& foregroundCanvas,
                               const dgui::Context& dguiContext, const ToolboxSurfaceDesc& desc)
    -> Result<ToolboxSurfaceResult>;

} // namespace duct::editor
