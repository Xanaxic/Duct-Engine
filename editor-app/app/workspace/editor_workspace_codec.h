#pragma once

#include "editor_workspace_accepted_state.h"
#include "editor_workspace_geometry.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace duct::editor {

struct EditorWorkspaceCodecContext {
    const FrozenEditorPaneRegistry& paneRegistry;
    EditorWorkspaceLogicalRect workspaceRect;
    EditorWorkspaceSizeContract viewportSizeContract;
    float splitterThickness = 0.0F;
    float paneTabHeight = 0.0F;
    ui_runtime::UiLayoutScale uiScale;
    EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
};

[[nodiscard]] auto EncodeEditorWorkspace(const EditorWorkspaceAcceptedState& state,
                                         const FrozenEditorPaneRegistry& paneRegistry)
    -> Result<std::string>;

[[nodiscard]] auto DecodeEditorWorkspace(std::string_view json,
                                         const EditorWorkspaceCodecContext& context)
    -> Result<EditorWorkspaceAcceptedState>;

[[nodiscard]] auto SaveEditorWorkspaceAtomic(const EditorWorkspaceAcceptedState& state,
                                             const std::filesystem::path& path,
                                             const FrozenEditorPaneRegistry& paneRegistry)
    -> Result<void>;

[[nodiscard]] auto LoadEditorWorkspace(const std::filesystem::path& path,
                                       const EditorWorkspaceCodecContext& context)
    -> Result<EditorWorkspaceAcceptedState>;

} // namespace duct::editor
