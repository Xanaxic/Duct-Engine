#include "editor_product_main_menu.h"

#include "editor-app/app/workspace/editor_pane_registry.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_widgets/duct_command_menu.h"

#include <cmath>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

constexpr std::string_view kResetWorkspaceLayoutId = "reset_workspace_layout";
constexpr std::string_view kResetWorkspaceLayoutLabel = "Reset Workspace Layout";
constexpr std::string_view kWorkspaceUnavailableId = "workspace_unavailable";
constexpr std::string_view kWorkspaceUnavailableLabel = "Workspace Unavailable";
constexpr std::string_view kPanelsGroupId = "panels";
constexpr std::string_view kUtilitiesGroupId = "utilities";

template <typename T> [[nodiscard]] auto InvalidState(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

auto AppendPaneCommands(const std::vector<MainMenuPaneItem>& source,
                        bool interactionEnabled,
                        std::vector<editor_widgets::CommandMenuItem>& items) -> void {
    items.reserve(items.size() + source.size());
    for (const auto& item : source) {
        items.push_back({
            .kind = editor_widgets::CommandMenuItemKind::Command,
            .id = item.pane.value,
            .label = item.title,
            .disabled = !interactionEnabled,
            .checked = item.open,
        });
    }
}

[[nodiscard]] auto FindPane(const std::vector<MainMenuPaneItem>& items,
                            std::string_view id) -> const MainMenuPaneItem* {
    for (const auto& item : items) {
        if (item.pane.value == id) {
            return &item;
        }
    }
    return nullptr;
}

auto EmitPaneToggle(const MainMenuPaneItem& pane, MainMenuResult& result)
    -> void {
    if (pane.open) {
        result.intents.emplace_back(HideWorkspacePaneIntent{.pane = pane.pane});
    } else {
        result.intents.emplace_back(ShowWorkspacePaneIntent{.pane = pane.pane});
    }
}

} // namespace

auto BuildMainMenuModel(const FrozenPaneRegistry& paneRegistry,
                                  const WorkspaceAcceptedState& acceptedState)
    -> Result<MainMenuModel> {
    DUCT_TRY(ValidateWorkspaceAcceptedState(acceptedState, paneRegistry));
    std::unordered_set<std::string> visiblePanes;
    for (const auto& node : acceptedState.layout.nodes.Nodes()) {
        const auto* group = std::get_if<WorkspacePaneGroup>(&node.content);
        if (group == nullptr) {
            continue;
        }
        for (const auto& pane : group->tabs) {
            visiblePanes.insert(pane.value);
        }
    }
    std::unordered_set<std::string> hiddenPanes;
    for (const auto& pane : acceptedState.hidden.panes) {
        hiddenPanes.insert(pane.pane.value);
    }

    MainMenuModel model;
    model.workspace.emplace();
    for (const auto& descriptor : paneRegistry.Descriptors()) {
        const bool visible = visiblePanes.contains(descriptor.stableKey.value);
        if (!visible && !hiddenPanes.contains(descriptor.stableKey.value)) {
            return InvalidState<MainMenuModel>(
                "Workspace menu requires every registered Pane to be visible or hidden");
        }
        auto& group = descriptor.category == PaneCategory::Panel ? model.workspace->panels
                                                                       : model.workspace->utilities;
        group.push_back({
            .pane = descriptor.stableKey,
            .title = descriptor.title,
            .open = visible,
        });
    }
    return Result<MainMenuModel>::Ok(std::move(model));
}

auto DrawMainMenu(const dgui::Context& context, dgui::Canvas& canvas,
                               const MainMenuModel& model,
                               const MainMenuDrawDesc& desc)
    -> Result<MainMenuResult> {
    MainMenuResult result;
    if (!std::isfinite(desc.uiScale.Value()) || desc.uiScale.Value() <= 0.0F) {
        return InvalidState<MainMenuResult>(
            "Product main menu requires a positive finite UI scale");
    }

    std::vector<editor_widgets::CommandMenuItem> panelItems;
    std::vector<editor_widgets::CommandMenuItem> utilityItems;
    std::vector<editor_widgets::CommandMenuItem> rootItems;
    if (model.workspace.has_value()) {
        AppendPaneCommands(model.workspace->panels, desc.interactionEnabled, panelItems);
        AppendPaneCommands(model.workspace->utilities, desc.interactionEnabled, utilityItems);
        rootItems.push_back({
            .kind = editor_widgets::CommandMenuItemKind::Group,
            .id = kPanelsGroupId,
            .label = "Panels",
            .disabled = !desc.interactionEnabled,
            .children = panelItems,
        });
        rootItems.push_back({
            .kind = editor_widgets::CommandMenuItemKind::Group,
            .id = kUtilitiesGroupId,
            .label = "Utilities",
            .disabled = !desc.interactionEnabled,
            .children = utilityItems,
        });
        rootItems.push_back({.kind = editor_widgets::CommandMenuItemKind::Separator});
        rootItems.push_back({
            .kind = editor_widgets::CommandMenuItemKind::Command,
            .id = kResetWorkspaceLayoutId,
            .label = kResetWorkspaceLayoutLabel,
            .disabled = !desc.interactionEnabled,
        });
    } else {
        rootItems.push_back({
            .kind = editor_widgets::CommandMenuItemKind::Command,
            .id = kWorkspaceUnavailableId,
            .label = kWorkspaceUnavailableLabel,
            .disabled = true,
        });
    }

    const auto origin =
        std::isfinite(desc.popupOrigin.x) && std::isfinite(desc.popupOrigin.y)
            ? desc.popupOrigin
            : dgui::Vec2{.x = desc.triggerRect.min.x, .y = desc.triggerRect.max.y};
    DUCT_TRY_ASSIGN(auto menu, editor_widgets::CommandMenu(
                                   context, canvas,
                                   {.popupId = kProductWindowMenuPopupId,
                                    .origin = origin,
                                    .items = rootItems,
                                    .openRequested = desc.openRequested,
                                    .interactionEnabled = desc.interactionEnabled}));
    if (!menu.activatedId.has_value() || !model.workspace.has_value()) {
        return Result<MainMenuResult>::Ok(std::move(result));
    }
    if (*menu.activatedId == kResetWorkspaceLayoutId) {
        result.intents.emplace_back(ResetWorkspaceIntent{});
        return Result<MainMenuResult>::Ok(std::move(result));
    }
    if (const auto* pane = FindPane(model.workspace->panels, *menu.activatedId); pane != nullptr) {
        EmitPaneToggle(*pane, result);
        return Result<MainMenuResult>::Ok(std::move(result));
    }
    if (const auto* pane = FindPane(model.workspace->utilities, *menu.activatedId);
        pane != nullptr) {
        EmitPaneToggle(*pane, result);
    }
    return Result<MainMenuResult>::Ok(std::move(result));
}

} // namespace duct::editor
