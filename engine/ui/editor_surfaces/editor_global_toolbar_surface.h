#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/editor_surfaces/editor_workspace_page.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <variant>
#include <vector>

namespace duct::dgui {
class DguiFrame;
}

namespace duct::editor {

enum class EditorBuildConfiguration : std::uint8_t {
    Debug,
    Development,
    Release,
};

enum class EditorUiScaleChoice : std::uint8_t {
    Auto,
    Percent100,
    Percent125,
    Percent150,
};

enum class EditorGlobalCommand : std::uint8_t {
    NewDocument,
    OpenDocument,
    SaveDocument,
    Undo,
    Redo,
};

struct EditorGlobalToolbarModel {
    EditorWorkspacePage activePage = EditorWorkspacePage::Scene;
    EditorBuildConfiguration buildConfiguration = EditorBuildConfiguration::Debug;
    EditorUiScaleChoice uiScaleChoice = EditorUiScaleChoice::Auto;
    bool debugSessionActive = false;
    // Defaults preserve existing consumers. Product hosts must project live command availability.
    bool saveDocumentAvailable = true;
    bool undoAvailable = true;
    bool redoAvailable = true;
};

struct EditorGlobalToolbarFonts {
    ui_theme::UiFontBinding label{};
    ui_theme::UiFontBinding annotation{};
};

struct EditorGlobalToolbarStyle {
    dgui::DguiColor background = 0;
    dgui::DguiColor raisedHover = 0;
    dgui::DguiColor inset = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor secondary = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor surfaceSelected = 0;
    dgui::DguiColor success = 0;
    dgui::DguiColor error = 0;
};

struct EditorGlobalToolbarDesc {
    dgui::DguiRect rect{};
    EditorGlobalToolbarModel model{};
    EditorGlobalToolbarFonts fonts{};
    EditorGlobalToolbarStyle style{};
    float uiScale = 1.0F;
    bool interactionEnabled = true;
};

struct EditorGlobalCommandIntent {
    EditorGlobalCommand command = EditorGlobalCommand::NewDocument;
};

struct EditorSelectWorkspacePageIntent {
    EditorWorkspacePage page = EditorWorkspacePage::Scene;
};

struct EditorToggleDebugSessionIntent {};

struct EditorSelectBuildConfigurationIntent {
    EditorBuildConfiguration configuration = EditorBuildConfiguration::Debug;
};

struct EditorSelectUiScaleIntent {
    EditorUiScaleChoice choice = EditorUiScaleChoice::Auto;
};

using EditorGlobalToolbarIntent =
    std::variant<EditorGlobalCommandIntent, EditorSelectWorkspacePageIntent,
                 EditorToggleDebugSessionIntent, EditorSelectBuildConfigurationIntent,
                 EditorSelectUiScaleIntent>;

struct EditorGlobalToolbarResult {
    std::vector<EditorGlobalToolbarIntent> intents;
};

[[nodiscard]] auto DrawEditorGlobalToolbar(dgui::DguiFrame& frame, dgui::DguiCanvas& canvas,
                                           const EditorGlobalToolbarDesc& desc)
    -> Result<EditorGlobalToolbarResult>;

} // namespace duct::editor
