#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"
#include "labs/ui_lab/workspace/ui_lab_workspace_state.h"

namespace duct::ui_lab {

struct UiLabWorkspaceSurfaceContext;
using UiLabWorkspaceSurfaceFn = Result<void> (*)(UiLabWorkspaceSurfaceContext& context);

struct UiLabWorkspaceSurfaceContext {
    UiLabWorkspaceState& workspace;
    const ui_runtime::UiDrawContext& ui;
    const dgui::DguiContext* dgui = nullptr;
    UiLabWorkspaceSurfaceFn viewportSlot = nullptr;
};

struct UiLabWorkspaceSurfaces {
    UiLabWorkspaceSurfaceFn managerSurface = nullptr;
    UiLabWorkspaceSurfaceFn editorWorkspaceSurface = nullptr;
    UiLabWorkspaceSurfaceFn chromeSurface = nullptr;
    UiLabWorkspaceSurfaceFn viewportSlot = nullptr;
};

// The Project Manager page now renders through the shared
// DrawProjectManagerSurface() via the fixture harness in
// labs/ui_lab/surfaces/project_manager_fixture.{h,cpp}. This default entry
// point delegates to DrawProjectManagerFixtureSurface().
[[nodiscard]] auto DrawDefaultManagerWorkspaceSurface(UiLabWorkspaceSurfaceContext& context)
    -> Result<void>;
// The Editor Workspace page now drives the real EditorShell via
// EditorShellLabHost (see labs/ui_lab/surfaces/editor_shell_lab_host.{h,cpp})
// and no longer has a fake default surface. DrawDefaultWorkspaceViewportSlot
// remains as an optional helper for mock viewport panels.
[[nodiscard]] auto DrawDefaultChromeWorkspaceSurface(UiLabWorkspaceSurfaceContext& context)
    -> Result<void>;
[[nodiscard]] auto DrawDefaultWorkspaceViewportSlot(UiLabWorkspaceSurfaceContext& context)
    -> Result<void>;

} // namespace duct::ui_lab
