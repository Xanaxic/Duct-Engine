#pragma once

#include "editor_workspace_state.h"

#include <vector>

namespace duct::editor {

struct EditorWorkspaceLogicalRect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

struct EditorWorkspaceNodeGeometry {
    EditorWorkspaceNodeId nodeId;
    EditorWorkspaceLogicalRect rect;
};

struct EditorWorkspaceSplitterGeometry {
    EditorWorkspaceNodeId splitNodeId;
    EditorWorkspaceLogicalRect rect;
};

struct EditorWorkspaceTreeGeometry {
    std::vector<EditorWorkspaceNodeGeometry> nodes;
    std::vector<EditorWorkspaceSplitterGeometry> splitters;
};

[[nodiscard]] auto
SolveWorkspaceTreeGeometry(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId root,
                           EditorWorkspaceLogicalRect rootRect, float splitterThickness)
    -> Result<EditorWorkspaceTreeGeometry>;

} // namespace duct::editor
