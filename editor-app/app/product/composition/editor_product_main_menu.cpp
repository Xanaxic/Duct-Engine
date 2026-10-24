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

void EmitPaneToggle(const MainMenuPaneItem& pane, ProductCommandMenuResult& result) {
    if (pane.open) {
        result.intents.emplace_back(HideWorkspacePaneIntent{.pane = pane.pane});
    } else {
        result.intents.emplace_back(ShowWorkspacePaneIntent{.pane = pane.pane});
    }
}

} // namespace

auto BuildProductMenuModel(const FrozenPaneRegistry& paneRegistry,
                           const workspace::AcceptedState& acceptedState,
                           std::span<const core::SceneEntityId> selectedEntities)
    -> Result<ProductMenuModel> {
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

    ProductMenuModel model;
    if (selectedEntities.size() == 1) {
        model.renameEntity = {.executable = true};
    }
    model.workspace.emplace();
    for (const auto& descriptor : paneRegistry.Descriptors()) {
        const bool visible = visiblePanes.contains(descriptor.stableKey.value);
        if (!visible && !hiddenPanes.contains(descriptor.stableKey.value)) {
            return Result<ProductMenuModel>::Err(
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
    return Result<ProductMenuModel>::Ok(std::move(model));
}

auto BuildProductMenuCommands(const CommandMenuDescription& menu, const ProductMenuModel& model,
                              const editor_framework::CommandRegistry& commands,
                              const editor_framework::BindingRegistry& bindings,
                              const editor_framework::CommandInvokeContext& invokeContext,
                              bool interactionEnabled) -> Result<CommandMenuTree> {
    const auto entries = menu.children;
    const bool windowMenu = std::ranges::any_of(entries, [](const auto& entry) {
        return entry.slot == CommandMenuSlot::Panels || entry.slot == CommandMenuSlot::Utilities ||
               entry.slot == CommandMenuSlot::ResetWorkspace;
    });
    DUCT_TRY_ASSIGN(auto tree, BuildCommandMenu(entries, commands, bindings, invokeContext));
    for (auto& level : tree.childLevels) {
        for (auto& item : level) {
            if (item.id == "duct.command.view.show.grid")
                item.checked = model.viewportGrid;
            if (item.id == "duct.command.view.show.bounds")
                item.checked = model.viewportBounds;
            if (item.id == "duct.command.view.show.volume_bounds")
                item.checked = model.volumeBounds;
            if (item.id == "duct.command.view.show.icons")
                item.checked = model.viewportIcons;
            if (item.id == "duct.command.view.show.reflection_probes")
                item.checked = model.reflectionProbes;
            if (item.id == "duct.command.view.show.irradiance_volumes")
                item.checked = model.irradianceVolumes;
            if (item.id == "duct.command.scene.lighting.auto")
                item.checked = model.autoBake;
        }
    }
    tree.childLevels.emplace_back();
    auto& panelItems = tree.childLevels.back();
    tree.childLevels.emplace_back();
    auto& utilityItems = tree.childLevels.back();
    if (windowMenu && model.workspace.has_value()) {
        AppendPaneCommands(model.workspace->panels, interactionEnabled, panelItems);
        AppendPaneCommands(model.workspace->utilities, interactionEnabled, utilityItems);
    }
    for (const auto& entry : entries) {
        if (entry.slot == CommandMenuSlot::None) {
            continue;
        }
        auto item = std::ranges::find(tree.items, CommandMenuSlotId(entry.slot),
                                      &editor_widgets::CommandMenuItem::id);
        if (entry.slot == CommandMenuSlot::Profiler ||
            entry.slot == CommandMenuSlot::StatsOverlay) {
            item->disabled = !interactionEnabled;
            item->disabledReason = {};
            if (entry.slot == CommandMenuSlot::StatsOverlay)
                item->checked = model.statsOverlay;
            continue;
        }
        if (entry.slot == CommandMenuSlot::ImportAsset) {
            item->disabled = !interactionEnabled || !model.importAsset.executable;
            item->disabledReason = interactionEnabled ? model.importAsset.reason
                                                      : "Finish the current interaction first";
            continue;
        }
        if (entry.slot == CommandMenuSlot::RenameEntity) {
            item->disabled = !interactionEnabled || !model.renameEntity.executable;
            item->disabledReason = interactionEnabled ? model.renameEntity.reason
                                                      : "Finish the current interaction first";
            continue;
        }
        if (entry.slot == CommandMenuSlot::Paste) {
            item->disabled = !interactionEnabled || !model.paste.executable;
            item->disabledReason =
                interactionEnabled ? model.paste.reason : "Finish the current interaction first";
            continue;
        }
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
        case CommandMenuSlot::ImportAsset:
        case CommandMenuSlot::RenameEntity:
        case CommandMenuSlot::Paste:
        case CommandMenuSlot::Profiler:
        case CommandMenuSlot::StatsOverlay:
        case CommandMenuSlot::None:
            break;
        }
        item->disabled =
            !interactionEnabled ||
            (item->kind == editor_widgets::CommandMenuItemKind::Group && item->children.empty());
    }

    return Result<CommandMenuTree>::Ok(std::move(tree));
}

auto DrawProductCommandMenu(const dgui::Context& context, dgui::Canvas& canvas,
                            const ProductMenuModel& model, const ProductCommandMenuDesc& desc)
    -> Result<ProductCommandMenuResult> {
    ProductCommandMenuResult result;
    if (desc.menu == nullptr || desc.commands == nullptr || desc.bindings == nullptr) {
        return Result<ProductCommandMenuResult>::Err(
            ErrorCode::InvalidData, "Main menu requires a description and live registries",
            ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.uiScale.Value()) || desc.uiScale.Value() <= 0.0F) {
        return Result<ProductCommandMenuResult>::Err(
            ErrorCode::InvalidState, "Product main menu requires a positive finite UI scale",
            ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(const bool open, dgui::IsPopupOpen(context, desc.popupId));
    if (!open && !desc.openRequested) {
        return Result<ProductCommandMenuResult>::Ok(std::move(result));
    }
    DUCT_TRY_ASSIGN(auto tree,
                    BuildProductMenuCommands(*desc.menu, model, *desc.commands, *desc.bindings,
                                             desc.invokeContext, desc.interactionEnabled));

    const auto origin = std::isfinite(desc.popupOrigin.x) && std::isfinite(desc.popupOrigin.y)
                            ? desc.popupOrigin
                            : dgui::Vec2{.x = desc.triggerRect.min.x, .y = desc.triggerRect.max.y};
    DUCT_TRY_ASSIGN(auto menu,
                    editor_widgets::CommandMenu(context, canvas,
                                                {.popupId = desc.popupId,
                                                 .origin = origin,
                                                 .items = tree.items,
                                                 .title = desc.title,
                                                 .openRequested = desc.openRequested,
                                                 .interactionEnabled = desc.interactionEnabled}));
    if (!menu.activatedId.has_value()) {
        return Result<ProductCommandMenuResult>::Ok(std::move(result));
    }
    if (*menu.activatedId == CommandMenuSlotId(CommandMenuSlot::ImportAsset)) {
        result.intents.emplace_back(ImportAssetIntent{});
        return Result<ProductCommandMenuResult>::Ok(std::move(result));
    }
    if (*menu.activatedId == CommandMenuSlotId(CommandMenuSlot::RenameEntity)) {
        result.intents.emplace_back(RenameEntityIntent{});
        return Result<ProductCommandMenuResult>::Ok(std::move(result));
    }
    if (*menu.activatedId == CommandMenuSlotId(CommandMenuSlot::Paste)) {
        result.intents.emplace_back(PasteIntent{model.pastePosition});
        return Result<ProductCommandMenuResult>::Ok(std::move(result));
    }
    if (model.workspace.has_value()) {
        if (*menu.activatedId == CommandMenuSlotId(CommandMenuSlot::ResetWorkspace)) {
            result.intents.emplace_back(ResetWorkspaceIntent{});
            return Result<ProductCommandMenuResult>::Ok(std::move(result));
        }
        if (const auto* pane = FindPane(model.workspace->panels, *menu.activatedId);
            pane != nullptr) {
            EmitPaneToggle(*pane, result);
            return Result<ProductCommandMenuResult>::Ok(std::move(result));
        }
        if (const auto* pane = FindPane(model.workspace->utilities, *menu.activatedId);
            pane != nullptr) {
            EmitPaneToggle(*pane, result);
            return Result<ProductCommandMenuResult>::Ok(std::move(result));
        }
    }
    result.intents.emplace_back(
        ExecuteMenuCommandIntent{.stableName = std::string(*menu.activatedId)});
    return Result<ProductCommandMenuResult>::Ok(std::move(result));
}

} // namespace duct::editor
