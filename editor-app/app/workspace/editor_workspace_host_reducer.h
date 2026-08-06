#pragma once

#include "editor_workspace_model.h"
#include "engine/core/error/result.h"

namespace duct::editor {

[[nodiscard]] auto ValidateEditorWorkspaceRuntimeState(const EditorWorkspaceRuntimeState& state)
    -> Result<void>;

[[nodiscard]] auto ReduceEditorWorkspaceHostAction(const EditorWorkspaceRuntimeState& state,
                                                   const EditorWorkspaceMoveRequest& request)
    -> Result<EditorWorkspaceHostReduction>;

[[nodiscard]] auto ReduceEditorWorkspaceHostAction(const EditorWorkspaceRuntimeState& state,
                                                   const EditorCloseWorkspaceHostRequest& request)
    -> Result<EditorWorkspaceHostReduction>;

} // namespace duct::editor
