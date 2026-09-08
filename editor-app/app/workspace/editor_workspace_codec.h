#pragma once

#include "editor_workspace_accepted_state.h"
#include "editor_workspace_geometry.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace duct::editor {

struct WorkspaceCodecContext {
    const FrozenPaneRegistry& paneRegistry;
    WorkspaceLogicalRect workspaceRect;
    WorkspaceSizeContract viewportSizeContract;
    float splitterThickness = 0.0F;
    float paneTabHeight = 0.0F;
    ui_runtime::UiLayoutScale uiScale;
    WorkspaceSizeTier sizeTier = WorkspaceSizeTier::UsableMinimum;
};

[[nodiscard]] auto EncodeWorkspace(const WorkspaceAcceptedState& state,
                                         const FrozenPaneRegistry& paneRegistry)
    -> Result<std::string>;

[[nodiscard]] auto DecodeWorkspace(std::string_view json,
                                         const WorkspaceCodecContext& context)
    -> Result<WorkspaceAcceptedState>;

[[nodiscard]] auto SaveWorkspaceAtomic(const WorkspaceAcceptedState& state,
                                             const std::filesystem::path& path,
                                             const FrozenPaneRegistry& paneRegistry)
    -> Result<void>;

[[nodiscard]] auto LoadWorkspace(const std::filesystem::path& path,
                                       const WorkspaceCodecContext& context)
    -> Result<WorkspaceAcceptedState>;

} // namespace duct::editor
