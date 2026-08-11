#include "editor_product_main_menu.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_draw.h"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <string>

namespace duct::editor {

namespace {

constexpr std::string_view kWindowPopupId = "editor.product.main_menu.window.popup";
constexpr std::string_view kResetWorkspaceLayoutLabel = "Reset Workspace Layout";
constexpr float kRootMenuHorizontalBudget = 32.0F;

template <typename T> [[nodiscard]] auto InvalidState(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto DrawPaneGroup(const dgui::DguiContext& context, std::string_view label,
                                 const std::vector<EditorProductMainMenuPaneItem>& items,
                                 bool interactionEnabled, EditorProductMainMenuResult& result)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto menu,
                    dgui::DguiMenuScope::Begin(context, label, ui_theme::UiFontRole::PanelTitle));
    if (!menu.IsVisible()) {
        return Result<void>::Ok();
    }
    for (const auto& item : items) {
        DUCT_TRY_ASSIGN(auto activated,
                        dgui::MenuItem(context, {.label = item.title,
                                                 .fontRole = ui_theme::UiFontRole::PanelTitle,
                                                 .selected = item.open,
                                                 .disabled = !interactionEnabled}));
        if (activated.activated) {
            if (item.open) {
                result.intents.emplace_back(EditorHidePaneIntent{.pane = item.pane});
            } else {
                result.intents.emplace_back(EditorShowPaneIntent{.pane = item.pane});
            }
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
                               const EditorProductMainMenuModel& model,
                               const EditorProductMainMenuDrawDesc& desc)
    -> Result<EditorProductMainMenuResult> {
    EditorProductMainMenuResult result;
    if (!std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F) {
        return InvalidState<EditorProductMainMenuResult>(
            "Product main menu requires a positive finite UI scale");
    }
    if (desc.openRequested && desc.interactionEnabled) {
        DUCT_TRY(dgui::OpenPopup(context, kWindowPopupId));
    }
    DUCT_TRY_ASSIGN(auto resetLabelSize,
                    dgui::MeasureText(context, kResetWorkspaceLayoutLabel.data(),
                                      ui_theme::UiFontRole::PanelTitle));
    const float rootMenuWidth =
        std::ceil(resetLabelSize.x + kRootMenuHorizontalBudget * desc.uiScale);
    DUCT_TRY(dgui::SetNextWindowPosition(
        context, {.x = desc.triggerRect.min.x, .y = desc.triggerRect.max.y}));
    DUCT_TRY(dgui::SetNextWindowSize(context, {.x = rootMenuWidth, .y = 0.0F}));
    DUCT_TRY_ASSIGN(
        auto popupStyle,
        dgui::DguiStyleScope::Begin(context, {.preset = dgui::DguiStylePreset::CommandMenuPopup}));
    DUCT_TRY_ASSIGN(auto popup,
                    dgui::DguiPopupScope::Begin(
                        context, {.stableId = kWindowPopupId, .noMove = true, .autoResize = true}));
    if (popup.IsVisible()) {
        DUCT_TRY(DrawPaneGroup(context, "Panels", model.panels, desc.interactionEnabled, result));
        DUCT_TRY(
            DrawPaneGroup(context, "Utilities", model.utilities, desc.interactionEnabled, result));
        DUCT_TRY(dgui::Separator(context));
        DUCT_TRY_ASSIGN(auto reset,
                        dgui::MenuItem(context, {.label = kResetWorkspaceLayoutLabel,
                                                 .fontRole = ui_theme::UiFontRole::PanelTitle,
                                                 .disabled = !desc.interactionEnabled}));
        if (reset.activated) {
            result.intents.emplace_back(EditorResetWorkspaceLayoutIntent{});
        }
        DUCT_TRY(popup.End());
    }
    DUCT_TRY(popupStyle.End());
    return Result<EditorProductMainMenuResult>::Ok(std::move(result));
}

} // namespace duct::editor
