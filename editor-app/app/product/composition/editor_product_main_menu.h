#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "editor-app/app/workspace/editor_workspace_accepted_state.h"
#include "editor_command_menus.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/vec3.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_documents/create_entity_command.h"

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

struct ProductMenuModel {
    bool statsOverlay = false;
    bool viewportGrid = true;
    bool viewportIcons = true;
    bool viewportBounds = false;
    bool volumeBounds = true;
    bool reflectionProbes = true;
    bool irradianceVolumes = true;
    bool autoPreview = false;
    bool lightmapsNeedRebake = false;
    std::optional<WorkspaceMenuModel> workspace{};
    editor_framework::CommandAvailability importAsset{
        .executable = false, .reason = "Open a Content folder in the Asset Browser"};
    editor_framework::CommandAvailability renameEntity{.executable = false,
                                                       .reason = "Select one object"};
    editor_framework::CommandAvailability paste{.executable = false};
    std::optional<math::float3> pastePosition{};
    std::optional<editor_framework::CommandAvailability> placeLocalLight{};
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
struct RenameEntityIntent {};
struct PasteIntent {
    std::optional<math::float3> worldPosition;
};
struct PlaceLocalLightIntent {
    editor_documents::LocalLightKind kind;
};

using ProductMenuIntent =
    std::variant<ShowWorkspacePaneIntent, HideWorkspacePaneIntent, ExecuteMenuCommandIntent,
                 ResetWorkspaceIntent, ImportAssetIntent, RenameEntityIntent, PasteIntent,
                 PlaceLocalLightIntent>;

struct ProductCommandMenuDesc {
    const CommandMenuDescription* menu = nullptr;
    const editor_framework::CommandRegistry* commands = nullptr;
    const editor_framework::BindingRegistry* bindings = nullptr;
    editor_framework::CommandInvokeContext invokeContext;
    std::string_view popupId;
    std::string_view title{};
    dgui::Rect triggerRect{};
    dgui::Vec2 popupOrigin{};
    ui_runtime::LayoutScale uiScale;
    bool openRequested = false;
    bool interactionEnabled = true;
};

struct ProductCommandMenuResult {
    std::vector<ProductMenuIntent> intents;
};

[[nodiscard]] auto BuildProductMenuModel(const FrozenPaneRegistry& paneRegistry,
                                         const workspace::AcceptedState& acceptedState,
                                         std::span<const core::SceneEntityId> selectedEntities)
    -> Result<ProductMenuModel>;

[[nodiscard]] auto
BuildProductMenuCommands(const CommandMenuDescription& menu, const ProductMenuModel& model,
                         const editor_framework::CommandRegistry& commands,
                         const editor_framework::BindingRegistry& bindings,
                         const editor_framework::CommandInvokeContext& invokeContext,
                         bool interactionEnabled) -> Result<CommandMenuTree>;

[[nodiscard]] auto DrawProductCommandMenu(const dgui::Context& context, dgui::Canvas& canvas,
                                          const ProductMenuModel& model,
                                          const ProductCommandMenuDesc& desc)
    -> Result<ProductCommandMenuResult>;

} // namespace duct::editor
