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

struct EditorWorkspacePresetRequest {
    EditorWorkspaceKind workspaceKind = EditorWorkspaceKind::Scene;
    dgui::DguiDockHostId dockHost;
    dgui::DguiVec2 hostExtent;
    std::span<const EditorPaneInstanceState> panes;
};

struct EditorDockGroupResizeRequest {
    dgui::DguiDockTopologySnapshot topology;
    dgui::DguiDockSemanticNodeId groupNode;
    float expandedExtent = 300.0F;
    float collapsedExtent = 24.0F;
    float siblingMinimumExtent = 1.0F;
    float uiScale = 1.0F;
    bool expanded = true;
};

struct EditorDockGroupResizeResult {
    dgui::DguiDockTopologySnapshot topology;
    float rememberedExpandedExtent = 300.0F;
};

[[nodiscard]] auto BuildEditorSceneWorkspacePreset(const EditorPaneCatalog& catalog,
                                                   const EditorSceneWorkspacePresetRequest& request)
    -> Result<dgui::DguiDockTopologySnapshot>;
[[nodiscard]] auto BuildEditorWorkspacePreset(const EditorPaneCatalog& catalog,
                                              const EditorWorkspacePresetRequest& request)
    -> Result<dgui::DguiDockTopologySnapshot>;
[[nodiscard]] auto ResizeEditorDockGroup(EditorDockGroupResizeRequest request)
    -> Result<EditorDockGroupResizeResult>;

} // namespace duct::editor
