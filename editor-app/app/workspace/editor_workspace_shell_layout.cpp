#include "editor_workspace_shell_layout.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <ranges>
#include <string>

namespace duct::editor {

namespace {

[[nodiscard]] auto IsFiniteRect(const dgui::DguiRect& rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y) && rect.max.x >= rect.min.x && rect.max.y >= rect.min.y;
}

[[nodiscard]] auto InvalidLayout(std::string message) -> Result<EditorWorkspaceShellLayout> {
    return Result<EditorWorkspaceShellLayout>::Err(ErrorCode::InvalidData, std::move(message),
                                                   ErrorSubsystem::Editor);
}

[[nodiscard]] auto ValidPolicy(const EditorWorkspaceShellPolicy& policy) noexcept -> bool {
    const std::array positive{
        policy.compactRailWidthLogical,     policy.expandedRailWidthLogical,
        policy.panelDefaultWidthLogical,    policy.panelDragMinimumWidthLogical,
        policy.panelMaximumWidthLogical,    policy.utilityDefaultHeightLogical,
        policy.utilityMaximumHeightLogical, policy.splitterThicknessLogical};
    const std::array shares{policy.panelMaximumHostShare, policy.utilityMaximumHostShare};
    return std::ranges::all_of(positive,
                               [](float value) { return std::isfinite(value) && value > 0.0F; }) &&
           std::ranges::all_of(shares, [](float value) {
               return std::isfinite(value) && value >= 0.0F && value <= 1.0F;
           });
}

[[nodiscard]] auto EmptyAt(dgui::DguiVec2 point) noexcept -> dgui::DguiRect {
    return {.min = point, .max = point};
}

[[nodiscard]] auto HasArea(const dgui::DguiRect& rect) noexcept -> bool {
    return rect.Width() > 0.0F && rect.Height() > 0.0F;
}

[[nodiscard]] auto Contains(const dgui::DguiRect& rect, dgui::DguiVec2 point) noexcept -> bool {
    return point.x >= rect.min.x && point.x <= rect.max.x && point.y >= rect.min.y &&
           point.y <= rect.max.y;
}

} // namespace

auto ResolveEditorWorkspaceShellLayout(const EditorWorkspaceShellLayoutRequest& request)
    -> Result<EditorWorkspaceShellLayout> {
    if (!IsFiniteRect(request.rect) || !ValidPolicy(request.policy) ||
        !std::isfinite(request.uiScale) || request.uiScale <= 0.0F || request.uiScale > 8.0F ||
        !std::isfinite(request.state.panelWidthLogical) ||
        request.state.panelWidthLogical <= 0.0F ||
        !std::isfinite(request.state.utilityHeightLogical) ||
        request.state.utilityHeightLogical <= 0.0F ||
        !std::isfinite(request.collapsedUtilityHeight) || request.collapsedUtilityHeight < 0.0F) {
        return InvalidLayout(
            "Editor Workspace Shell requires finite non-reversed geometry and valid policy state");
    }

    const float width = request.rect.Width();
    const float height = request.rect.Height();

    const float panelMaximum = std::min(request.policy.panelMaximumWidthLogical * request.uiScale,
                                        width * request.policy.panelMaximumHostShare);
    const float panelRequested = request.state.panelWidthLogical * request.uiScale;
    const float panelWidth =
        request.hasPanelPanes ? std::clamp(panelRequested, 0.0F, panelMaximum) : 0.0F;
    const float leftWorkAreaAndSplitterWidth = std::max(0.0F, width - panelWidth);
    float panelSplitterWidth = 0.0F;
    if (panelWidth > 0.0F && leftWorkAreaAndSplitterWidth > 0.0F) {
        panelSplitterWidth = std::min(request.policy.splitterThicknessLogical * request.uiScale,
                                      leftWorkAreaAndSplitterWidth * 0.5F);
    }
    const float leftWorkAreaWidth =
        std::max(0.0F, leftWorkAreaAndSplitterWidth - panelSplitterWidth);
    const float leftWorkAreaMaxX = request.rect.min.x + leftWorkAreaWidth;
    const float panelMinX = request.rect.max.x - panelWidth;

    const float utilityMaximum =
        std::min(request.policy.utilityMaximumHeightLogical * request.uiScale,
                 height * request.policy.utilityMaximumHostShare);
    const float collapsedUtilityHeight = std::min(request.collapsedUtilityHeight, utilityMaximum);
    const float utilityRequested = request.state.utilitiesOpen
                                       ? request.state.utilityHeightLogical * request.uiScale
                                       : collapsedUtilityHeight;
    const float utilityHeight =
        request.hasUtilityPanes
            ? std::clamp(utilityRequested, collapsedUtilityHeight, utilityMaximum)
            : 0.0F;
    const float mainAndSplitterHeight = std::max(0.0F, height - utilityHeight);
    float utilitySplitterHeight = 0.0F;
    if (utilityHeight > 0.0F && mainAndSplitterHeight > 0.0F) {
        utilitySplitterHeight = std::min(request.policy.splitterThicknessLogical * request.uiScale,
                                         mainAndSplitterHeight * 0.5F);
    }
    const float mainHeight = std::max(0.0F, mainAndSplitterHeight - utilitySplitterHeight);
    const float utilityMinY = request.rect.max.y - utilityHeight;
    const float mainMaxY = request.rect.min.y + mainHeight;

    const float railRequested =
        (request.state.contextDeckOpen ? request.policy.expandedRailWidthLogical
                                       : request.policy.compactRailWidthLogical) *
        request.uiScale;
    const float railWidth = std::min(railRequested, leftWorkAreaWidth);
    const float documentsMinX = request.rect.min.x + railWidth;

    EditorWorkspaceShellLayout layout{};
    layout.toolRail = {.min = request.rect.min, .max = {.x = documentsMinX, .y = mainMaxY}};
    layout.documents = {.min = {.x = documentsMinX, .y = request.rect.min.y},
                        .max = {.x = leftWorkAreaMaxX, .y = mainMaxY}};
    layout.panels = {.min = {.x = panelMinX, .y = request.rect.min.y}, .max = request.rect.max};
    layout.utilities = {.min = {.x = request.rect.min.x, .y = utilityMinY},
                        .max = {.x = leftWorkAreaMaxX, .y = request.rect.max.y}};
    layout.panelSplitter =
        panelSplitterWidth > 0.0F
            ? dgui::DguiRect{.min = {.x = leftWorkAreaMaxX, .y = request.rect.min.y},
                             .max = {.x = panelMinX, .y = request.rect.max.y}}
            : EmptyAt({.x = leftWorkAreaMaxX, .y = request.rect.min.y});
    layout.utilitySplitter = utilitySplitterHeight > 0.0F
                                 ? dgui::DguiRect{.min = {.x = request.rect.min.x, .y = mainMaxY},
                                                  .max = {.x = leftWorkAreaMaxX, .y = utilityMinY}}
                                 : EmptyAt({.x = request.rect.min.x, .y = mainMaxY});
    return Result<EditorWorkspaceShellLayout>::Ok(layout);
}

auto ResolveEditorWorkspaceShellPanelDragWidth(const dgui::DguiRect& workspaceRect, float pointerX,
                                               float uiScale,
                                               const EditorWorkspaceShellPolicy& policy)
    -> Result<float> {
    if (!IsFiniteRect(workspaceRect) || !std::isfinite(pointerX) || !std::isfinite(uiScale) ||
        uiScale <= 0.0F || uiScale > 8.0F || !ValidPolicy(policy)) {
        return Result<float>::Err(
            ErrorCode::InvalidData,
            "Editor Workspace panel drag requires finite geometry, scale, and policy",
            ErrorSubsystem::Editor);
    }
    const float requestedLogical = (workspaceRect.max.x - pointerX) / uiScale;
    return Result<float>::Ok(std::max(policy.panelDragMinimumWidthLogical, requestedLogical));
}

auto ResolveEditorWorkspaceShellSplitterPresentation(
    const EditorWorkspaceShellLayout& layout, EditorWorkspaceShellInteractionState interaction,
    dgui::DguiVec2 pointerPosition, bool interactionEnabled) noexcept
    -> EditorWorkspaceShellSplitterPresentation {
    if (!interactionEnabled) {
        return EditorWorkspaceShellSplitterPresentation::None;
    }
    if (interaction.activeSplitter == EditorWorkspaceShellSplitter::Panels) {
        return HasArea(layout.panelSplitter)
                   ? EditorWorkspaceShellSplitterPresentation::PanelsActive
                   : EditorWorkspaceShellSplitterPresentation::None;
    }
    if (interaction.activeSplitter == EditorWorkspaceShellSplitter::Utilities) {
        return HasArea(layout.utilitySplitter)
                   ? EditorWorkspaceShellSplitterPresentation::UtilitiesActive
                   : EditorWorkspaceShellSplitterPresentation::None;
    }
    if (HasArea(layout.panelSplitter) && Contains(layout.panelSplitter, pointerPosition)) {
        return EditorWorkspaceShellSplitterPresentation::PanelsHovered;
    }
    if (HasArea(layout.utilitySplitter) && Contains(layout.utilitySplitter, pointerPosition)) {
        return EditorWorkspaceShellSplitterPresentation::UtilitiesHovered;
    }
    return EditorWorkspaceShellSplitterPresentation::None;
}

} // namespace duct::editor
