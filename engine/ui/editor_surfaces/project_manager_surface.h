#pragma once

// Project Manager shared surface draw API.
//
// DrawProjectManagerSurface() renders the Project Manager UI (header, banners,
// search, project list, action column, modal dialogs) from a pure-data view
// model and returns the actions triggered during this frame. The surface holds
// zero persistent business state and never calls native dialogs, file I/O, or
// RequestQuit — those concerns stay in the product adapter that builds the
// view model and handles the returned actions.
//
// Both the product path (ProjectManagerRenderPath) and the lab path
// (labs/ui_lab fixture harness) call this same function.
//
// Lives in engine/ui/editor_surfaces/ so labs/ can depend on it without
// crossing the labs->editor-app boundary.

#include "engine/ui/editor_surfaces/project_manager_surface_model.h"
#include "engine/core/error/result.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

namespace duct::editor::ui {

[[nodiscard]] auto DrawProjectManagerSurface(
    const ui_runtime::UiDrawContext& ui,
    ProjectManagerSurfaceViewModel& model) -> Result<ProjectManagerSurfaceResult>;

} // namespace duct::editor::ui
