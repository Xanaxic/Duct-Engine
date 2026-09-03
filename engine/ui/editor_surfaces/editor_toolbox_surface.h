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
#include <string_view>
#include <variant>
#include <vector>

namespace duct::editor {

struct EditorToolboxMetrics {
    float toolRailWidth = 40.0F;
    float paneGap = 0.0F;
    float minimumContextDeckWidth = 100.0F;
    float contextDeckHeaderHeight = 28.0F;
};

struct EditorToolboxModel {
    EditorSceneTool selectedTool = EditorSceneTool::Select;
    bool contextDeckOpen = true;
    std::array<bool, kEditorSceneToolCount> toolEnabled{true, true, true, true, true, true, true};
    bool contextDeckControlsEnabled = true;
    std::array<EditorSceneContextDeckModel, kEditorSceneToolCount> contextDecks{};
};

struct EditorToolboxFonts {
    ui_theme::UiFontBinding panelTitle{};
    ui_theme::UiFontBinding deckSectionTitle{};
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct EditorToolboxToolRailStyle {
    dgui::DguiColor surface = 0;
    dgui::DguiColor selectedSurface = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor primaryText = 0;
    dgui::DguiColor secondaryText = 0;
    dgui::DguiColor mutedText = 0;
    dgui::DguiColor tooltipSurface = 0;
    dgui::DguiColor tooltipBorder = 0;
    dgui::DguiColor tooltipShortcut = 0;
};

struct EditorToolboxStyle {
    EditorToolboxToolRailStyle toolRail{};
    EditorSceneContextDeckStyle contextDeck{};
};

struct EditorToolboxSurfaceDesc {
    dgui::DguiRect contentRect{};
    EditorToolboxMetrics metrics{};
    EditorToolboxModel model{};
    EditorToolboxFonts fonts{};
    EditorToolboxStyle style{};
    dgui::DguiInputState input{};
    ui_runtime::UiLayoutScale uiScale;
    float toolRailScrollOffset = 0.0F;
    bool interactionEnabled = true;
};

struct EditorSelectToolboxToolIntent {
    EditorSceneTool tool = EditorSceneTool::Select;
};

struct EditorSetToolboxContextDeckOpenIntent {
    bool open = true;
};

using EditorToolboxIntent =
    std::variant<EditorSelectToolboxToolIntent, EditorSetToolboxContextDeckOpenIntent,
                 EditorSceneContextDeckIntent>;

struct EditorToolboxSurfaceResult {
    std::vector<EditorToolboxIntent> intents;
    float nextToolRailScrollOffset = 0.0F;
    // Tool that owns the Deck intents emitted this frame (the actually drawn deck). Nullopt
    // when the deck was closed or not materialized, so any Deck intent alongside it is invalid.
    std::optional<EditorSceneTool> contextDeckTool{std::nullopt};
};

[[nodiscard]] auto EditorToolboxToolLabel(EditorSceneTool tool) -> Result<std::string_view>;
[[nodiscard]] auto EditorToolboxToolRailRect(const EditorToolboxSurfaceDesc& desc) noexcept
    -> dgui::DguiRect;
[[nodiscard]] auto EditorToolboxContextDeckRect(const EditorToolboxSurfaceDesc& desc) noexcept
    -> dgui::DguiRect;
[[nodiscard]] auto ValidateEditorToolbox(const EditorToolboxSurfaceDesc& desc) -> Result<void>;
[[nodiscard]] auto DrawEditorToolbox(dgui::DguiCanvas& canvas, dgui::DguiCanvas& foregroundCanvas,
                                     const dgui::DguiContext& dguiContext,
                                     const EditorToolboxSurfaceDesc& desc)
    -> Result<EditorToolboxSurfaceResult>;

} // namespace duct::editor
