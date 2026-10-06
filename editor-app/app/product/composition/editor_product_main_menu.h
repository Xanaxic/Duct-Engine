#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "editor-app/app/workspace/editor_workspace_accepted_state.h"
#include "editor_command_menus.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"

#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::editor {

class FrozenPaneRegistry;

struct MainMenuPaneItem {
    PaneStableKey pane;
    std::string title;
    bool open = false;
};

struct WorkspaceMenuModel {
    std::vector<MainMenuPaneItem> panels;
    std::vector<MainMenuPaneItem> utilities;
};

struct MainMenuModel {
    std::optional<WorkspaceMenuModel> workspace{};
    editor_framework::CommandAvailability importAsset{
        .executable = false, .reason = "Open a Content folder in the Asset Browser"};
};

struct ShowWorkspacePaneIntent {
    PaneStableKey pane;
};

struct HideWorkspacePaneIntent {
    PaneStableKey pane;
};

struct ExecuteMenuCommandIntent {
    std::string stableName;
};

struct ResetWorkspaceIntent {};
struct ImportAssetIntent {};

using MainMenuIntent =
    std::variant<ShowWorkspacePaneIntent, HideWorkspacePaneIntent, ExecuteMenuCommandIntent,
                 ResetWorkspaceIntent, ImportAssetIntent>;

struct MainMenuDrawDesc {
    const CommandMenuDescription* menu = nullptr;
    const editor_framework::CommandRegistry* commands = nullptr;
    const editor_framework::BindingRegistry* bindings = nullptr;
    editor_framework::CommandInvokeContext invokeContext;
    std::string_view popupId;
    dgui::Rect triggerRect{};
    dgui::Vec2 popupOrigin{};
    ui_runtime::LayoutScale uiScale;
    bool openRequested = false;
    bool interactionEnabled = true;
};

struct MainMenuResult {
    std::vector<MainMenuIntent> intents;
};

[[nodiscard]] auto BuildMainMenuModel(const FrozenPaneRegistry& paneRegistry,
                                      const workspace::AcceptedState& acceptedState)
    -> Result<MainMenuModel>;

[[nodiscard]] auto
BuildMainMenuCommands(const CommandMenuDescription& menu, const MainMenuModel& model,
                      const editor_framework::CommandRegistry& commands,
                      const editor_framework::BindingRegistry& bindings,
                      const editor_framework::CommandInvokeContext& invokeContext,
                      bool interactionEnabled) -> Result<CommandMenuTree>;

[[nodiscard]] auto DrawMainMenu(const dgui::Context& context, dgui::Canvas& canvas,
                                const MainMenuModel& model, const MainMenuDrawDesc& desc)
    -> Result<MainMenuResult>;

} // namespace duct::editor
