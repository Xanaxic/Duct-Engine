#include "editor_product_main_menu.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <ranges>
#include <string>

namespace duct::editor {

namespace {

template <typename T> [[nodiscard]] auto InvalidState(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto DrawPaneGroup(const dgui::DguiContext& context, std::string_view label,
                                 const std::vector<EditorProductMainMenuPaneItem>& items,
                                 bool interactionEnabled, EditorProductMainMenuResult& result)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto menu, dgui::DguiMenuScope::Begin(context, label));
    if (!menu.IsVisible()) {
        return Result<void>::Ok();
    }
    for (const auto& item : items) {
        DUCT_TRY_ASSIGN(auto activated, dgui::MenuItem(context, {.label = item.title,
                                                                 .selected = item.open,
                                                                 .disabled = !interactionEnabled}));
        if (activated.activated) {
            result.intents.emplace_back(EditorShowPaneIntent{.pane = item.pane});
        }
    }
    return menu.End();
}

} // namespace

auto ProjectEditorProductMainMenu(const EditorSceneWorkspaceDocking& docking)
    -> Result<EditorProductMainMenuModel> {
    const auto document = docking.Document();
    if (!document.activeWorkspace.has_value() || !document.activeWorkspace->IsValid()) {
        return InvalidState<EditorProductMainMenuModel>(
            "Product main menu requires an active workspace");
    }

    EditorProductMainMenuModel model;
    for (const auto& definition : docking.Catalog().Definitions()) {
        if (definition.multiplicity != EditorPaneMultiplicity::SinglePerWorkspace ||
            (definition.region != EditorDockRegion::Panels &&
             definition.region != EditorDockRegion::Utilities)) {
            continue;
        }
        const auto found = std::ranges::find_if(docking.PaneState().panes, [&](const auto& pane) {
            return pane.workspace == *document.activeWorkspace && pane.kind == definition.kind;
        });
        if (found == docking.PaneState().panes.end()) {
            continue;
        }
        auto& group =
            definition.region == EditorDockRegion::Panels ? model.panels : model.utilities;
        group.push_back({.pane = found->id, .title = definition.title, .open = found->open});
    }
    return Result<EditorProductMainMenuModel>::Ok(std::move(model));
}

auto DrawEditorProductMainMenu(const dgui::DguiContext& context,
                               const EditorProductMainMenuModel& model, bool interactionEnabled)
    -> Result<EditorProductMainMenuResult> {
    EditorProductMainMenuResult result;
    DUCT_TRY_ASSIGN(auto menuBar, dgui::DguiMenuBarScope::Begin(context));
    if (!menuBar.IsVisible()) {
        return Result<EditorProductMainMenuResult>::Ok(std::move(result));
    }
    DUCT_TRY_ASSIGN(auto windowMenu, dgui::DguiMenuScope::Begin(context, "Window"));
    if (windowMenu.IsVisible()) {
        DUCT_TRY(DrawPaneGroup(context, "Panels", model.panels, interactionEnabled, result));
        DUCT_TRY(DrawPaneGroup(context, "Utilities", model.utilities, interactionEnabled, result));
        DUCT_TRY(dgui::Separator(context));
        DUCT_TRY_ASSIGN(auto reset, dgui::MenuItem(context, {.label = "Reset Workspace Layout",
                                                             .disabled = !interactionEnabled}));
        if (reset.activated) {
            result.intents.emplace_back(EditorResetWorkspaceLayoutIntent{});
        }
        DUCT_TRY(windowMenu.End());
    }
    DUCT_TRY(menuBar.End());
    return Result<EditorProductMainMenuResult>::Ok(std::move(result));
}

} // namespace duct::editor
