#pragma once

#include "editor_workspace_state.h"

#include <cstddef>

namespace duct::editor {

enum class EditorWorkspaceSplitPlacement : std::uint8_t {
    Before,
    After,
};

[[nodiscard]] auto NormalizeEditorWorkspaceLayout(EditorWorkspaceLayout& layout) -> Result<void>;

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

[[nodiscard]] auto MergeEditorWorkspacePaneGroups(EditorWorkspaceLayout& layout,
                                                  EditorWorkspaceNodeId sourceGroup,
                                                  EditorWorkspaceNodeId destinationGroup,
                                                  std::size_t destinationIndex) -> Result<void>;

[[nodiscard]] auto
SplitEditorWorkspacePaneTab(EditorWorkspaceLayout& layout, EditorWorkspaceNodeId sourceGroup,
                            const EditorPaneStableKey& pane, EditorWorkspaceSplitAxis axis,
                            EditorWorkspaceSplitPlacement placement, float firstChildRatio)
    -> Result<void>;

} // namespace duct::editor
