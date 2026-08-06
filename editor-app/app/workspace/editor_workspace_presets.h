#pragma once

#include "editor_pane_runtime.h"
#include "engine/core/error/result.h"

#include <span>

namespace duct::editor {

struct EditorSceneWorkspacePresetRequest {
    dgui::DguiDockHostId dockHost;
    dgui::DguiVec2 hostExtent;
    std::span<const EditorPaneInstanceState> panes;
};

[[nodiscard]] auto BuildEditorSceneWorkspacePreset(const EditorPaneCatalog& catalog,
                                                   const EditorSceneWorkspacePresetRequest& request)
    -> Result<dgui::DguiDockTopologySnapshot>;

} // namespace duct::editor
