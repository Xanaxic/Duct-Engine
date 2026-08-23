#pragma once

#include "editor_workspace_state.h"

#include <cstddef>

namespace duct::editor {

[[nodiscard]] auto ActivateEditorWorkspacePaneTab(EditorWorkspaceLayout& layout,
                                                  EditorWorkspaceNodeId paneGroup,
                                                  const EditorPaneStableKey& pane) -> Result<void>;

[[nodiscard]] auto MoveEditorWorkspacePaneTab(EditorWorkspaceLayout& layout,
                                              EditorWorkspaceNodeId paneGroup,
                                              const EditorPaneStableKey& pane,
                                              std::size_t destinationIndex) -> Result<void>;

[[nodiscard]] auto TransferEditorWorkspacePaneTab(EditorWorkspaceLayout& layout,
                                                  EditorWorkspaceNodeId sourceGroup,
                                                  EditorWorkspaceNodeId destinationGroup,
                                                  const EditorPaneStableKey& pane,
                                                  std::size_t destinationIndex) -> Result<void>;

} // namespace duct::editor
