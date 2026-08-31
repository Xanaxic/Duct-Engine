#include "editor_product_main_menu.h"

#include "editor-app/app/workspace/editor_pane_registry.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_draw.h"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <string>
#include <unordered_set>

namespace duct::editor {

namespace {

constexpr std::string_view kWindowPopupId = "editor.product.main_menu.window.popup";
constexpr std::string_view kResetWorkspaceLayoutLabel = "Reset Workspace Layout";
constexpr std::string_view kWorkspaceUnavailableLabel = "Workspace Unavailable";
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
                result.intents.emplace_back(EditorHideWorkspacePaneMenuIntent{.pane = item.pane});
            } else {
                result.intents.emplace_back(EditorShowWorkspacePaneMenuIntent{.pane = item.pane});
            }
        }
    }
    return menu.End();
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

auto DrawEditorProductMainMenu(const dgui::DguiContext& context,
                               const EditorProductMainMenuModel& model,
                               const EditorProductMainMenuDrawDesc& desc)
    -> Result<EditorProductMainMenuResult> {
    EditorProductMainMenuResult result;
    if (!std::isfinite(desc.uiScale.Value()) || desc.uiScale.Value() <= 0.0F) {
        return InvalidState<EditorProductMainMenuResult>(
            "Product main menu requires a positive finite UI scale");
    }
    if (desc.openRequested && desc.interactionEnabled) {
        DUCT_TRY(dgui::OpenPopup(context, kWindowPopupId));
    }
    const auto rootLabel =
        model.workspace.has_value() ? kResetWorkspaceLayoutLabel : kWorkspaceUnavailableLabel;
    DUCT_TRY_ASSIGN(auto rootLabelSize,
                    dgui::MeasureText(context, rootLabel.data(), ui_theme::UiFontRole::PanelTitle));
    const float rootMenuWidth =
        std::ceil(rootLabelSize.x + kRootMenuHorizontalBudget * desc.uiScale.Value());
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
        if (model.workspace.has_value()) {
            DUCT_TRY(DrawPaneGroup(context, "Panels", model.workspace->panels,
                                   desc.interactionEnabled, result));
            DUCT_TRY(DrawPaneGroup(context, "Utilities", model.workspace->utilities,
                                   desc.interactionEnabled, result));
            DUCT_TRY(dgui::Separator(context));
            DUCT_TRY_ASSIGN(auto reset,
                            dgui::MenuItem(context, {.label = kResetWorkspaceLayoutLabel,
                                                     .fontRole = ui_theme::UiFontRole::PanelTitle,
                                                     .disabled = !desc.interactionEnabled}));
            if (reset.activated) {
                result.intents.emplace_back(EditorResetWorkspaceMenuIntent{});
            }
        } else {
            DUCT_TRY_ASSIGN(auto unavailable,
                            dgui::MenuItem(context, {.label = kWorkspaceUnavailableLabel,
                                                     .fontRole = ui_theme::UiFontRole::PanelTitle,
                                                     .disabled = true}));
            static_cast<void>(unavailable);
        }
        DUCT_TRY(popup.End());
    }
    DUCT_TRY(popupStyle.End());
    return Result<EditorProductMainMenuResult>::Ok(std::move(result));
}

} // namespace duct::editor
