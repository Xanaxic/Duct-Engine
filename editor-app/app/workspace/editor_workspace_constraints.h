#pragma once

#include "editor_pane_runtime.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_dock_constraints.h"

#include <span>
#include <unordered_map>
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

struct EditorSceneWorkspaceConstraints {
    std::vector<dgui::DguiDockSplitConstraint> splitConstraints;
    std::unordered_map<dgui::DguiDockPaneId, dgui::DguiDockPaneSizeConstraints> paneConstraints;
};

// Projects pane-catalog extent policy through the current semantic dock tree. Every split receives
// the limits of its actual child subtrees and every pane receives the limits of its current leaf
// (or its catalog limits while raw-floating), so constraints remain valid after native split
// collapse, pane detachment, and user-authored dock rearrangement.
[[nodiscard]] auto
BuildEditorSceneWorkspaceConstraints(const EditorSceneWorkspaceConstraintRequest& request)
    -> Result<EditorSceneWorkspaceConstraints>;

} // namespace duct::editor
