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

auto AppendPaneCommands(const std::vector<EditorProductMainMenuPaneItem>& source,
                        bool interactionEnabled,
                        std::vector<editor_widgets::DuctCommandMenuItem>& items) -> void {
    items.reserve(items.size() + source.size());
    for (const auto& item : source) {
        items.push_back({
            .kind = editor_widgets::DuctCommandMenuItemKind::Command,
            .id = item.pane.value,
            .label = item.title,
            .disabled = !interactionEnabled,
            .checked = item.open,
        });
    }
}

[[nodiscard]] auto FindPane(const std::vector<EditorProductMainMenuPaneItem>& items,
                            std::string_view id) -> const EditorProductMainMenuPaneItem* {
    for (const auto& item : items) {
        if (item.pane.value == id) {
            return &item;
        }
    }
    return nullptr;
}

} // namespace

auto ProjectEditorProductMainMenu(const FrozenEditorPaneRegistry& paneRegistry,
                                  const EditorWorkspaceAcceptedState& acceptedState)
    -> Result<EditorProductMainMenuModel> {
    DUCT_TRY(ValidateEditorWorkspaceAcceptedState(acceptedState, paneRegistry));
    std::unordered_set<std::string> visiblePanes;
    for (const auto& node : acceptedState.layout.nodes.Nodes()) {
        const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node.content);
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

    EditorProductMainMenuModel model;
    model.workspace.emplace();
    for (const auto& descriptor : paneRegistry.Descriptors()) {
        const bool visible = visiblePanes.contains(descriptor.stableKey.value);
        if (!visible && !hiddenPanes.contains(descriptor.stableKey.value)) {
            return InvalidState<EditorProductMainMenuModel>(
                "Workspace menu requires every registered Pane to be visible or hidden");
        }
        auto& group = descriptor.category == EditorPaneCategory::Panel ? model.workspace->panels
                                                                       : model.workspace->utilities;
        group.push_back({
            .pane = descriptor.stableKey,
            .title = descriptor.title,
            .open = visible,
        });
    }
    return Result<EditorProductMainMenuModel>::Ok(std::move(model));
}

auto DrawEditorProductMainMenu(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                               const EditorProductMainMenuModel& model,
                               const EditorProductMainMenuDrawDesc& desc)
    -> Result<EditorProductMainMenuResult> {
    EditorProductMainMenuResult result;
    if (!std::isfinite(desc.uiScale.Value()) || desc.uiScale.Value() <= 0.0F) {
        return InvalidState<EditorProductMainMenuResult>(
            "Product main menu requires a positive finite UI scale");
    }

    std::vector<editor_widgets::DuctCommandMenuItem> panelItems;
    std::vector<editor_widgets::DuctCommandMenuItem> utilityItems;
    std::vector<editor_widgets::DuctCommandMenuItem> rootItems;
    if (model.workspace.has_value()) {
        AppendPaneCommands(model.workspace->panels, desc.interactionEnabled, panelItems);
        AppendPaneCommands(model.workspace->utilities, desc.interactionEnabled, utilityItems);
        rootItems.push_back({
            .kind = editor_widgets::DuctCommandMenuItemKind::Group,
            .id = kPanelsGroupId,
            .label = "Panels",
            .disabled = !desc.interactionEnabled,
            .children = panelItems,
        });
        rootItems.push_back({
            .kind = editor_widgets::DuctCommandMenuItemKind::Group,
            .id = kUtilitiesGroupId,
            .label = "Utilities",
            .disabled = !desc.interactionEnabled,
            .children = utilityItems,
        });
        rootItems.push_back({.kind = editor_widgets::DuctCommandMenuItemKind::Separator});
        rootItems.push_back({
            .kind = editor_widgets::DuctCommandMenuItemKind::Command,
            .id = kResetWorkspaceLayoutId,
            .label = kResetWorkspaceLayoutLabel,
            .disabled = !desc.interactionEnabled,
        });
    } else {
        rootItems.push_back({
            .kind = editor_widgets::DuctCommandMenuItemKind::Command,
            .id = kWorkspaceUnavailableId,
            .label = kWorkspaceUnavailableLabel,
            .disabled = true,
        });
    }

    const auto origin =
        std::isfinite(desc.popupOrigin.x) && std::isfinite(desc.popupOrigin.y)
            ? desc.popupOrigin
            : dgui::DguiVec2{.x = desc.triggerRect.min.x, .y = desc.triggerRect.max.y};
    DUCT_TRY_ASSIGN(auto menu, editor_widgets::DuctCommandMenu(
                                   context, canvas,
                                   {.popupId = kEditorProductWindowMenuPopupId,
                                    .origin = origin,
                                    .items = rootItems,
                                    .openRequested = desc.openRequested,
                                    .interactionEnabled = desc.interactionEnabled}));
    if (!menu.activatedId.has_value() || !model.workspace.has_value()) {
        return Result<EditorProductMainMenuResult>::Ok(std::move(result));
    }
    if (*menu.activatedId == kResetWorkspaceLayoutId) {
        result.intents.emplace_back(EditorResetWorkspaceMenuIntent{});
        return Result<EditorProductMainMenuResult>::Ok(std::move(result));
    }
    if (const auto* pane = FindPane(model.workspace->panels, *menu.activatedId); pane != nullptr) {
        if (pane->open) {
            result.intents.emplace_back(EditorHideWorkspacePaneMenuIntent{.pane = pane->pane});
        } else {
            result.intents.emplace_back(EditorShowWorkspacePaneMenuIntent{.pane = pane->pane});
        }
        return Result<EditorProductMainMenuResult>::Ok(std::move(result));
    }
    if (const auto* pane = FindPane(model.workspace->utilities, *menu.activatedId);
        pane != nullptr) {
        if (pane->open) {
            result.intents.emplace_back(EditorHideWorkspacePaneMenuIntent{.pane = pane->pane});
        } else {
            result.intents.emplace_back(EditorShowWorkspacePaneMenuIntent{.pane = pane->pane});
        }
    }
    return Result<EditorProductMainMenuResult>::Ok(std::move(result));
}

} // namespace duct::editor
