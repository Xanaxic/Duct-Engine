#pragma once

#include "editor_pane_runtime.h"
#include "engine/core/error/result.h"

#include <span>

namespace duct::editor {

struct EditorWorkspaceRegionPresetRequest {
    EditorWorkspaceKind workspaceKind = EditorWorkspaceKind::Scene;
    EditorDockRegion region = EditorDockRegion::Documents;
    dgui::DguiDockHostId dockHost;
    std::span<const EditorPaneInstanceState> panes;
};

[[nodiscard]] auto
BuildEditorWorkspaceRegionPreset(const FrozenEditorPaneRegistry& registry,
                                 const EditorWorkspaceRegionPresetRequest& request)
    -> Result<dgui::DguiDockTopologySnapshot>;

} // namespace duct::editor
