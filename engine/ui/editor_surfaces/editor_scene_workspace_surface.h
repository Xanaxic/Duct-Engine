#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"
#include "engine/ui/editor_surfaces/editor_inspector_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_context_deck_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"

#include <array>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::editor {

struct EditorSceneWorkspaceLayout {
    dgui::DguiRect contextToolbar{};
    dgui::DguiRect toolRail{};
    dgui::DguiRect contextDeck{};
    EditorSceneViewportLayout viewport{};
    dgui::DguiRect hierarchy{};
    dgui::DguiRect inspector{};
    float contextDeckHeaderHeight = 0.0F;
};

struct EditorSceneWorkspaceModel {
    EditorSceneTool selectedTool = EditorSceneTool::Select;
    bool contextDeckOpen = true;
    EditorSceneContextToolbarModel contextToolbar{};
    std::array<EditorSceneContextDeckModel, kEditorSceneToolCount> contextDecks{};
    EditorSceneViewportModel viewport{};
    EditorSceneHierarchyModel hierarchy{};
    EditorInspectorModel inspector{};
};

struct EditorSceneWorkspaceFonts {
    ui_theme::UiFontBinding panelTitle{};
    ui_theme::UiFontBinding deckSectionTitle{};
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct EditorSceneToolRailStyle {
    dgui::DguiColor surface = 0;
    dgui::DguiColor selectedSurface = 0;
    dgui::DguiColor hoverSurface = 0;
    dgui::DguiColor pressedSurface = 0;
    dgui::DguiColor pressedBorder = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor primaryText = 0;
    dgui::DguiColor secondaryText = 0;
    dgui::DguiColor mutedText = 0;
    dgui::DguiColor tooltipSurface = 0;
    dgui::DguiColor tooltipBorder = 0;
    dgui::DguiColor tooltipShortcut = 0;
};

struct EditorSceneWorkspaceStyle {
    EditorContextToolbarStyle contextToolbar{};
    EditorSceneToolRailStyle toolRail{};
    EditorSceneContextDeckStyle contextDeck{};
    EditorSceneViewportStyle viewport{};
    EditorSceneHierarchyStyle hierarchy{};
    EditorInspectorStyle inspector{};
};

struct EditorSceneWorkspaceDesc {
    EditorSceneWorkspaceLayout layout{};
    EditorSceneWorkspaceModel model{};
    EditorSceneWorkspaceFonts fonts{};
    EditorSceneWorkspaceStyle style{};
    dgui::DguiInputState input{};
    float uiScale = 1.0F;
    bool interactionEnabled = true;
};

struct EditorSelectSceneToolIntent {
    EditorSceneTool tool = EditorSceneTool::Select;
};

struct EditorSetSceneContextDeckOpenIntent {
    bool open = true;
};

using EditorSceneWorkspaceIntent =
    std::variant<EditorSelectSceneToolIntent, EditorSetSceneContextDeckOpenIntent,
                 EditorContextToolbarIntent, EditorSceneContextDeckIntent,
                 EditorSceneViewportIntent, EditorSceneHierarchyIntent, EditorInspectorIntent>;

struct EditorSceneWorkspaceResult {
    std::vector<EditorSceneWorkspaceIntent> intents;
};

[[nodiscard]] auto EditorSceneWorkspaceToolLabel(EditorSceneTool tool) -> Result<std::string_view>;
[[nodiscard]] auto ValidateEditorSceneWorkspace(const EditorSceneWorkspaceDesc& desc)
    -> Result<void>;
[[nodiscard]] auto
DrawEditorSceneWorkspace(dgui::DguiCanvas& canvas, dgui::DguiCanvas& foregroundCanvas,
                         const dgui::DguiContext& dguiContext, const EditorSceneWorkspaceDesc& desc)
    -> Result<EditorSceneWorkspaceResult>;

} // namespace duct::editor
