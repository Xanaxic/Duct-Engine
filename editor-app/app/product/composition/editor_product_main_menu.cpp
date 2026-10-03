#include "editor_product_main_menu.h"

#include "editor-app/app/workspace/editor_pane_registry.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_widgets/duct_command_menu.h"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

void AppendPaneCommands(const std::vector<MainMenuPaneItem>& source, bool interactionEnabled,
                        std::vector<editor_widgets::CommandMenuItem>& items) {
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

[[nodiscard]] auto FindPane(const std::vector<MainMenuPaneItem>& items, std::string_view id)
    -> const MainMenuPaneItem* {
    for (const auto& item : items) {
        if (item.pane.value == id) {
            return &item;
        }
    }
    return nullptr;
}

void EmitPaneToggle(const MainMenuPaneItem& pane, MainMenuResult& result) {
    if (pane.open) {
        result.intents.emplace_back(HideWorkspacePaneIntent{.pane = pane.pane});
    } else {
        result.intents.emplace_back(ShowWorkspacePaneIntent{.pane = pane.pane});
    }
}

} // namespace

auto BuildMainMenuModel(const FrozenPaneRegistry& paneRegistry,
                        const workspace::AcceptedState& acceptedState) -> Result<MainMenuModel> {
    DUCT_TRY(workspace::ValidateAcceptedState(acceptedState, paneRegistry));
    std::unordered_set<std::string> visiblePanes;
    for (const auto& node : acceptedState.layout.nodes.Nodes()) {
        const auto* group = std::get_if<workspace::PaneGroup>(&node.content);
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
            return Result<MainMenuModel>::Err(
                ErrorCode::InvalidState,
                "Workspace menu requires every registered Pane to be visible or hidden",
                ErrorSubsystem::Editor);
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

auto DrawMainMenu(const dgui::Context& context, dgui::Canvas& canvas, const MainMenuModel& model,
                  const MainMenuDrawDesc& desc) -> Result<MainMenuResult> {
    MainMenuResult result;
    if (desc.menu == nullptr || desc.commands == nullptr || desc.bindings == nullptr) {
        return Result<MainMenuResult>::Err(ErrorCode::InvalidData,
                                           "Main menu requires a description and live registries",
                                           ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.uiScale.Value()) || desc.uiScale.Value() <= 0.0F) {
        return Result<MainMenuResult>::Err(ErrorCode::InvalidState,
                                           "Product main menu requires a positive finite UI scale",
                                           ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(const bool open, dgui::IsPopupOpen(context, desc.popupId));
    if (!open && !desc.openRequested) {
        return Result<MainMenuResult>::Ok(std::move(result));
    }
    const auto entries = desc.menu->children;
    const bool windowMenu = std::ranges::any_of(
        entries, [](const auto& entry) { return entry.slot != CommandMenuSlot::None; });
    DUCT_TRY_ASSIGN(auto tree,
                    BuildCommandMenu(entries, *desc.commands, *desc.bindings, desc.invokeContext));
    std::vector<editor_widgets::CommandMenuItem> panelItems;
    std::vector<editor_widgets::CommandMenuItem> utilityItems;
    if (windowMenu && model.workspace.has_value()) {
        AppendPaneCommands(model.workspace->panels, desc.interactionEnabled, panelItems);
        AppendPaneCommands(model.workspace->utilities, desc.interactionEnabled, utilityItems);
    }
    for (const auto& entry : entries) {
        if (entry.slot == CommandMenuSlot::None) {
            continue;
        }
        auto item = std::ranges::find(tree.items, CommandMenuSlotId(entry.slot),
                                      &editor_widgets::CommandMenuItem::id);
        if (!model.workspace.has_value()) {
            item->disabled = true;
            item->disabledReason = "No workspace is open";
            continue;
        }
        switch (entry.slot) {
        case CommandMenuSlot::Panels:
            item->children = panelItems;
            break;
        case CommandMenuSlot::Utilities:
            item->children = utilityItems;
            break;
        case CommandMenuSlot::ResetWorkspace:
        case CommandMenuSlot::None:
            break;
        }
        item->disabled =
            !desc.interactionEnabled ||
            (item->kind == editor_widgets::CommandMenuItemKind::Group && item->children.empty());
    }

    const auto origin = std::isfinite(desc.popupOrigin.x) && std::isfinite(desc.popupOrigin.y)
                            ? desc.popupOrigin
                            : dgui::Vec2{.x = desc.triggerRect.min.x, .y = desc.triggerRect.max.y};
    DUCT_TRY_ASSIGN(auto menu,
                    editor_widgets::CommandMenu(context, canvas,
                                                {.popupId = desc.popupId,
                                                 .origin = origin,
                                                 .items = tree.items,
                                                 .openRequested = desc.openRequested,
                                                 .interactionEnabled = desc.interactionEnabled}));
    if (!menu.activatedId.has_value()) {
        return Result<MainMenuResult>::Ok(std::move(result));
    }
    if (windowMenu && model.workspace.has_value()) {
        if (*menu.activatedId == CommandMenuSlotId(CommandMenuSlot::ResetWorkspace)) {
            result.intents.emplace_back(ResetWorkspaceIntent{});
            return Result<MainMenuResult>::Ok(std::move(result));
        }
        if (const auto* pane = FindPane(model.workspace->panels, *menu.activatedId);
            pane != nullptr) {
            EmitPaneToggle(*pane, result);
            return Result<MainMenuResult>::Ok(std::move(result));
        }
        if (const auto* pane = FindPane(model.workspace->utilities, *menu.activatedId);
            pane != nullptr) {
            EmitPaneToggle(*pane, result);
            return Result<MainMenuResult>::Ok(std::move(result));
        }
    }
    result.intents.emplace_back(
        ExecuteMenuCommandIntent{.stableName = std::string(*menu.activatedId)});
    return Result<MainMenuResult>::Ok(std::move(result));
}

} // namespace duct::editor
