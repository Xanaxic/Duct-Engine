#pragma once

#include "editor-app/app/workspace/editor_scene_workspace_layout_defaults.h"
#include "editor-app/app/workspace/editor_workspace_size.h"
#include "engine/core/error/result.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"

namespace duct::editor {

struct ProductLayout {
    WorkspaceLogicalRect titleBar;
    WorkspaceLogicalRect globalToolbar;
    WorkspaceLogicalRect workspaceBackground;
    WorkspaceLogicalRect contextToolbar;
    WorkspaceLogicalRect workspace;
    WorkspaceLogicalRect statusBar;
    WorkspaceSizeContract viewportSizeContract;
    SceneWorkspaceLayoutMetrics workspaceMetrics;
};

struct ResetConfirmationLayout {
    WorkspaceLogicalRect modal;
    WorkspaceLogicalRect header;
    WorkspaceLogicalRect body;
    WorkspaceLogicalRect footer;
};

[[nodiscard]] auto ResolveProductLayout(float width, float height,
                                              ui_runtime::UiLayoutScale uiScale)
    -> Result<ProductLayout>;
[[nodiscard]] auto PlaceProductLayout(ProductLayout layout,
                                            WorkspaceLogicalPoint origin)
    -> Result<ProductLayout>;
[[nodiscard]] auto ResolveResetConfirmationLayout(float originX, float originY,
                                                        ui_runtime::UiLayoutScale uiScale)
    -> Result<ResetConfirmationLayout>;

} // namespace duct::editor
