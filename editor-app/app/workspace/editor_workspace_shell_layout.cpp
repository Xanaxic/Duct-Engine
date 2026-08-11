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
        policy.panelDefaultWidthLogical,    policy.panelMaximumWidthLogical,
        policy.utilityDefaultHeightLogical, policy.utilityMaximumHeightLogical,
        policy.splitterThicknessLogical};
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
    const float railRequested =
        (request.state.contextDeckOpen ? request.policy.expandedRailWidthLogical
                                       : request.policy.compactRailWidthLogical) *
        request.uiScale;
    const float railWidth = std::min(railRequested, width);
    const float bodyMinX = request.rect.min.x + railWidth;
    const float bodyWidth = std::max(0.0F, request.rect.max.x - bodyMinX);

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

    const float panelMaximum = std::min(request.policy.panelMaximumWidthLogical * request.uiScale,
                                        bodyWidth * request.policy.panelMaximumHostShare);
    const float panelRequested = request.state.panelWidthLogical * request.uiScale;
    const float panelWidth =
        request.hasPanelPanes ? std::clamp(panelRequested, 0.0F, panelMaximum) : 0.0F;
    const float documentsAndSplitterWidth = std::max(0.0F, bodyWidth - panelWidth);
    float panelSplitterWidth = 0.0F;
    if (panelWidth > 0.0F && documentsAndSplitterWidth > 0.0F && mainHeight > 0.0F) {
        panelSplitterWidth = std::min(request.policy.splitterThicknessLogical * request.uiScale,
                                      documentsAndSplitterWidth * 0.5F);
    }
    const float documentsWidth = std::max(0.0F, documentsAndSplitterWidth - panelSplitterWidth);
    const float documentsMaxX = bodyMinX + documentsWidth;
    const float panelMinX = request.rect.max.x - panelWidth;

    EditorWorkspaceShellLayout layout{};
    layout.toolRail = {.min = request.rect.min, .max = {.x = bodyMinX, .y = request.rect.max.y}};
    layout.documents = {.min = {.x = bodyMinX, .y = request.rect.min.y},
                        .max = {.x = documentsMaxX, .y = mainMaxY}};
    layout.panels = {.min = {.x = panelMinX, .y = request.rect.min.y},
                     .max = {.x = request.rect.max.x, .y = mainMaxY}};
    layout.utilities = {.min = {.x = bodyMinX, .y = utilityMinY}, .max = request.rect.max};
    layout.panelSplitter =
        panelSplitterWidth > 0.0F
            ? dgui::DguiRect{.min = {.x = documentsMaxX, .y = request.rect.min.y},
                             .max = {.x = panelMinX, .y = mainMaxY}}
            : EmptyAt({.x = documentsMaxX, .y = request.rect.min.y});
    layout.utilitySplitter =
        utilitySplitterHeight > 0.0F
            ? dgui::DguiRect{.min = {.x = bodyMinX, .y = mainMaxY},
                             .max = {.x = request.rect.max.x, .y = utilityMinY}}
            : EmptyAt({.x = bodyMinX, .y = mainMaxY});
    return Result<EditorWorkspaceShellLayout>::Ok(layout);
}

} // namespace duct::editor
