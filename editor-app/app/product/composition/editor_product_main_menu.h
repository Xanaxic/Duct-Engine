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

class FrozenPaneRegistry;

inline constexpr std::string_view kProductWindowMenuPopupId =
    "editor.product.main_menu.window.popup";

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
};

struct ShowWorkspacePaneIntent {
    PaneStableKey pane;
};

struct HideWorkspacePaneIntent {
    PaneStableKey pane;
};

struct ResetWorkspaceIntent {};

using MainMenuIntent =
    std::variant<ShowWorkspacePaneIntent, HideWorkspacePaneIntent,
                 ResetWorkspaceIntent>;

struct MainMenuDrawDesc {
    dgui::Rect triggerRect{};
    dgui::Vec2 popupOrigin{};
    ui_runtime::UiLayoutScale uiScale;
    bool openRequested = false;
    bool interactionEnabled = true;
};

struct MainMenuResult {
    std::vector<MainMenuIntent> intents;
};

[[nodiscard]] auto BuildMainMenuModel(const FrozenPaneRegistry& paneRegistry,
                                                const WorkspaceAcceptedState& acceptedState)
    -> Result<MainMenuModel>;

[[nodiscard]] auto DrawMainMenu(const dgui::Context& context,
                                             dgui::Canvas& canvas,
                                             const MainMenuModel& model,
                                             const MainMenuDrawDesc& desc)
    -> Result<MainMenuResult>;

} // namespace duct::editor
