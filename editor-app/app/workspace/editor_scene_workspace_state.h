#pragma once

#include "editor_workspace_state.h"

#include <optional>

namespace duct::editor {

struct SceneWorkspaceAnchors {
    EditorWorkspaceNodeId viewportLeaf;
    EditorWorkspaceNodeId mainWorkAreaRoot;
    std::optional<EditorWorkspaceNodeId> bottomStripRoot;
};

} // namespace duct::editor
