#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/editor_surfaces/editor_workspace_page.h"
#include "engine/ui/ui_runtime/ui_user_scale.h"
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
    ui_runtime::UiUserScale uiScale = ui_runtime::UiUserScale::Percent100;
    bool debugSessionActive = false;
    // Defaults preserve existing consumers. Product hosts must project live command availability.
    bool saveDocumentAvailable = true;
    bool undoAvailable = true;
    bool redoAvailable = true;
};

struct EditorGlobalToolbarFonts {
    ui_theme::UiFontBinding label{};
    ui_theme::UiFontBinding body{};
};

struct EditorGlobalToolbarStyle {
    dgui::DguiColor background = 0;
    dgui::DguiColor raised = 0;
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

struct EditorGlobalToolbarShellAnchors {
    float primaryDividerX = 0.0F;
    float primaryContentX = 0.0F;
};

struct EditorGlobalToolbarDesc {
    dgui::DguiRect rect{};
    EditorGlobalToolbarShellAnchors shellAnchors{};
    EditorGlobalToolbarModel model{};
    EditorGlobalToolbarFonts fonts{};
    EditorGlobalToolbarStyle style{};
    ui_runtime::UiLayoutScale uiScale;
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
    ui_runtime::UiUserScale scale = ui_runtime::UiUserScale::Percent100;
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
