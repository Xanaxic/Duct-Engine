#pragma once

#include "editor-app/app/workspace/editor_scene_workspace_docking.h"
#include "engine/ui/dgui/dgui_controls.h"

#include <string>
#include <variant>
#include <vector>

namespace duct::editor {

struct EditorProductMainMenuPaneItem {
    EditorPaneInstanceId pane;
    std::string title;
    bool open = false;
};

struct EditorProductMainMenuModel {
    std::vector<EditorProductMainMenuPaneItem> panels;
    std::vector<EditorProductMainMenuPaneItem> utilities;
};

struct EditorShowPaneIntent {
    EditorPaneInstanceId pane;
};

struct EditorResetWorkspaceLayoutIntent {};

using EditorProductMainMenuIntent =
    std::variant<EditorShowPaneIntent, EditorResetWorkspaceLayoutIntent>;

struct EditorProductMainMenuResult {
    std::vector<EditorProductMainMenuIntent> intents;
};

[[nodiscard]] auto ProjectEditorProductMainMenu(const EditorSceneWorkspaceDocking& docking)
    -> Result<EditorProductMainMenuModel>;

[[nodiscard]] auto DrawEditorProductMainMenu(const dgui::DguiContext& context,
                                             const EditorProductMainMenuModel& model,
                                             bool interactionEnabled)
    -> Result<EditorProductMainMenuResult>;

} // namespace duct::editor
