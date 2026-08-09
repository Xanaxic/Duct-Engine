#pragma once

#include "editor_pane_runtime.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_dock_constraints.h"

#include <span>
namespace duct::editor {

struct EditorWorkspaceDockModelRequest {
    const EditorPaneCatalog* catalog = nullptr;
    const dgui::DguiDockTopologySnapshot* topology = nullptr;
    std::span<const EditorPaneInstanceState> panes;
    EditorWorkspaceKind workspaceKind = EditorWorkspaceKind::Scene;
    float uiScale = 1.0F;
    float collapsedWorkTrayExtent = 24.0F;
    float maximumWorkTrayExtent = 300.0F;
    bool workTrayOpen = true;
};

// Materializes the pane catalog's nominal limits and semantic-node overrides into a complete DGUI
// topology model. DGUI derives every split constraint from this model; callers never assemble
// parallel split/pane constraint collections.
[[nodiscard]] auto BuildEditorWorkspaceDockModel(const EditorWorkspaceDockModelRequest& request)
    -> Result<dgui::DguiDockTopologySnapshot>;

} // namespace duct::editor
