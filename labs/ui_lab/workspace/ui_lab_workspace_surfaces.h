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
    UiLabWorkspaceSurfaceFn launcherSurface = nullptr;
    UiLabWorkspaceSurfaceFn editorWorkspaceSurface = nullptr;
    UiLabWorkspaceSurfaceFn chromeSurface = nullptr;
    UiLabWorkspaceSurfaceFn viewportSlot = nullptr;
    UiLabWorkspaceSurfaceFn diagnosticsSlot = nullptr;
};

[[nodiscard]] auto DrawDefaultLauncherWorkspaceSurface(UiLabWorkspaceSurfaceContext& context)
    -> Result<void>;
[[nodiscard]] auto DrawDefaultEditorWorkspaceSurface(UiLabWorkspaceSurfaceContext& context)
    -> Result<void>;
[[nodiscard]] auto DrawDefaultChromeWorkspaceSurface(UiLabWorkspaceSurfaceContext& context)
    -> Result<void>;
[[nodiscard]] auto DrawDefaultWorkspaceViewportSlot(UiLabWorkspaceSurfaceContext& context)
    -> Result<void>;
[[nodiscard]] auto DrawDefaultWorkspaceDiagnosticsSlot(UiLabWorkspaceSurfaceContext& context)
    -> Result<void>;

} // namespace duct::ui_lab
