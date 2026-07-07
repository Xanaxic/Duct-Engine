#pragma once

// UI Lab fixture adapter for the shared Project Manager surface.

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_surface_model.h"

namespace duct::ui_lab {

struct UiLabWorkspaceState;
struct UiLabWorkspaceSurfaceContext;

// The returned model borrows buffers and row/banner storage from the caller's
// frame; keep them alive through DrawProjectManagerSurface().
[[nodiscard]] auto BuildProjectManagerLabViewModel(UiLabWorkspaceState& state)
    -> editor::ui::ProjectManagerSurfaceViewModel;

void ApplyProjectManagerLabAction(UiLabWorkspaceState& state,
                                  const editor::ui::ProjectManagerAction& action);

[[nodiscard]] auto DrawProjectManagerFixtureSurface(UiLabWorkspaceSurfaceContext& context)
    -> Result<void>;

} // namespace duct::ui_lab
