#pragma once

#include "editor-app/app/workspace/editor_scene_workspace_layout_defaults.h"
#include "editor-app/app/workspace/editor_workspace_size.h"
#include "engine/core/error/result.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"

namespace duct::editor {

struct ProductLayout {
    workspace::LogicalRect titleBar;
    workspace::LogicalRect globalToolbar;
    workspace::LogicalRect workspaceBackground;
    workspace::LogicalRect contextToolbar;
    workspace::LogicalRect workspace;
    workspace::LogicalRect statusBar;
    workspace::SizeContract viewportSizeContract;
    SceneWorkspaceLayoutMetrics workspaceMetrics;
};

struct ResetConfirmationLayout {
    workspace::LogicalRect modal;
    workspace::LogicalRect header;
    workspace::LogicalRect body;
    workspace::LogicalRect footer;
};

[[nodiscard]] auto ResolveProductLayout(float width, float height,
                                              ui_runtime::LayoutScale uiScale)
    -> Result<ProductLayout>;
[[nodiscard]] auto PlaceProductLayout(ProductLayout layout, workspace::LogicalPoint origin)
    -> Result<ProductLayout>;
[[nodiscard]] auto ResolveResetConfirmationLayout(float originX, float originY,
                                                        ui_runtime::LayoutScale uiScale)
    -> Result<ResetConfirmationLayout>;

} // namespace duct::editor
