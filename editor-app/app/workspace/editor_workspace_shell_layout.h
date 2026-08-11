#pragma once

#include "editor_workspace_model.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"

namespace duct::editor {

struct EditorWorkspaceShellPolicy {
    float compactRailWidthLogical = 40.0F;
    float expandedRailWidthLogical = 263.0F;
    float panelDefaultWidthLogical = 334.0F;
    float panelDragMinimumWidthLogical = 120.0F;
    float panelMaximumWidthLogical = 520.0F;
    float panelMaximumHostShare = 0.45F;
    float utilityDefaultHeightLogical = 420.0F;
    float utilityMaximumHeightLogical = 560.0F;
    float utilityMaximumHostShare = 0.45F;
    float splitterThicknessLogical = 4.0F;
};

struct EditorWorkspaceShellLayoutRequest {
    dgui::DguiRect rect{};
    EditorWorkspaceShellPolicy policy{};
    EditorWorkspaceShellState state{};
    float uiScale = 1.0F;
    bool hasPanelPanes = true;
    bool hasUtilityPanes = true;
    float collapsedUtilityHeight = 0.0F;
};

struct EditorWorkspaceShellLayout {
    dgui::DguiRect toolRail{};
    dgui::DguiRect documents{};
    dgui::DguiRect panels{};
    dgui::DguiRect utilities{};
    dgui::DguiRect panelSplitter{};
    dgui::DguiRect utilitySplitter{};
};

enum class EditorWorkspaceShellSplitterPresentation : std::uint8_t {
    None,
    PanelsHovered,
    PanelsActive,
    UtilitiesHovered,
    UtilitiesActive,
};

[[nodiscard]] auto
ResolveEditorWorkspaceShellLayout(const EditorWorkspaceShellLayoutRequest& request)
    -> Result<EditorWorkspaceShellLayout>;
[[nodiscard]] auto ResolveEditorWorkspaceShellPanelDragWidth(
    const dgui::DguiRect& workspaceRect, float pointerX, float uiScale,
    const EditorWorkspaceShellPolicy& policy = {}) -> Result<float>;
[[nodiscard]] auto ResolveEditorWorkspaceShellSplitterPresentation(
    const EditorWorkspaceShellLayout& layout, EditorWorkspaceShellInteractionState interaction,
    dgui::DguiVec2 pointerPosition, bool interactionEnabled) noexcept
    -> EditorWorkspaceShellSplitterPresentation;

} // namespace duct::editor
