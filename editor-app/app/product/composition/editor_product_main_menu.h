#pragma once

#include "editor-app/app/workspace/editor_scene_workspace_docking.h"
#include "engine/ui/dgui/dgui_controls.h"

#include <functional>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace duct::editor {

struct EditorProductMainMenuPaneItem {
    EditorPaneInstanceId pane;
    std::string title;
    bool open = false;
};

struct EditorProductWorkspaceMenuModel {
    std::vector<EditorProductMainMenuPaneItem> panels;
    std::vector<EditorProductMainMenuPaneItem> utilities;
};

struct EditorProductMainMenuModel {
    std::optional<EditorProductWorkspaceMenuModel> workspace{};
};

struct EditorShowPaneIntent {
    EditorPaneInstanceId pane;
};

struct EditorHidePaneIntent {
    EditorPaneInstanceId pane;
};

struct EditorResetWorkspaceLayoutIntent {};

using EditorProductMainMenuIntent =
    std::variant<EditorShowPaneIntent, EditorHidePaneIntent, EditorResetWorkspaceLayoutIntent>;

struct EditorProductMainMenuDrawDesc {
    dgui::DguiRect triggerRect{};
    float uiScale = 1.0F;
    bool openRequested = false;
    bool interactionEnabled = true;
};

struct EditorProductMainMenuResult {
    std::vector<EditorProductMainMenuIntent> intents;
};

[[nodiscard]] auto ProjectEditorProductMainMenu(
    std::optional<std::reference_wrapper<const EditorSceneWorkspaceDocking>> activeWorkspace)
    -> Result<EditorProductMainMenuModel>;

[[nodiscard]] auto DrawEditorProductMainMenu(const dgui::DguiContext& context,
                                             const EditorProductMainMenuModel& model,
                                             const EditorProductMainMenuDrawDesc& desc)
    -> Result<EditorProductMainMenuResult>;

} // namespace duct::editor
