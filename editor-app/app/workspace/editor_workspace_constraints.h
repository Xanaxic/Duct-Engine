#pragma once

#include "editor_pane_runtime.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_dock_constraints.h"

#include <span>
#include <vector>

namespace duct::editor {

struct EditorSceneWorkspaceConstraintRequest {
    const EditorPaneCatalog* catalog = nullptr;
    const dgui::DguiDockTopologySnapshot* topology = nullptr;
    std::span<const EditorPaneInstanceState> panes;
    float uiScale = 1.0F;
    float dockSeparatorExtent = 0.0F;
    float collapsedWorkTrayExtent = 24.0F;
    float maximumWorkTrayExtent = 300.0F;
    bool workTrayOpen = true;
};

// Projects pane-catalog extent policy through the current semantic dock tree. Every split receives
// the limits of its actual child subtrees, so constraints remain valid after native split collapse,
// pane detachment, and user-authored dock rearrangement.
[[nodiscard]] auto
BuildEditorSceneWorkspaceConstraints(const EditorSceneWorkspaceConstraintRequest& request)
    -> Result<std::vector<dgui::DguiDockSplitConstraint>>;

} // namespace duct::editor
