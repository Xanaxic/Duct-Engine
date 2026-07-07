#pragma once

// Stateless Project Manager UI surface. Callers own business state, native
// dialogs, file I/O, and application lifetime decisions.

#include "engine/ui/editor_surfaces/project_manager_surface_model.h"
#include "engine/core/error/result.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

namespace duct::editor::ui {

[[nodiscard]] auto DrawProjectManagerSurface(
    const ui_runtime::UiDrawContext& ui,
    ProjectManagerSurfaceViewModel& model) -> Result<ProjectManagerSurfaceResult>;

} // namespace duct::editor::ui
