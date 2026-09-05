#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "editor-app/app/workspace/editor_workspace_accepted_state.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"

#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::editor {

class FrozenEditorPaneRegistry;

inline constexpr std::string_view kEditorProductWindowMenuPopupId =
    "editor.product.main_menu.window.popup";

struct EditorProductMainMenuPaneItem {
    EditorPaneStableKey pane;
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

struct EditorShowWorkspacePaneMenuIntent {
    EditorPaneStableKey pane;
};

struct EditorHideWorkspacePaneMenuIntent {
    EditorPaneStableKey pane;
};

struct EditorResetWorkspaceMenuIntent {};

using EditorProductMainMenuIntent =
    std::variant<EditorShowWorkspacePaneMenuIntent, EditorHideWorkspacePaneMenuIntent,
                 EditorResetWorkspaceMenuIntent>;

struct EditorProductMainMenuDrawDesc {
    dgui::DguiRect triggerRect{};
    dgui::DguiVec2 popupOrigin{};
    ui_runtime::UiLayoutScale uiScale;
    bool openRequested = false;
    bool interactionEnabled = true;
};

struct EditorProductMainMenuResult {
    std::vector<EditorProductMainMenuIntent> intents;
};

[[nodiscard]] auto ProjectEditorProductMainMenu(const FrozenEditorPaneRegistry& paneRegistry,
                                                const EditorWorkspaceAcceptedState& acceptedState)
    -> Result<EditorProductMainMenuModel>;

[[nodiscard]] auto DrawEditorProductMainMenu(const dgui::DguiContext& context,
                                             dgui::DguiCanvas& canvas,
                                             const EditorProductMainMenuModel& model,
                                             const EditorProductMainMenuDrawDesc& desc)
    -> Result<EditorProductMainMenuResult>;

} // namespace duct::editor
