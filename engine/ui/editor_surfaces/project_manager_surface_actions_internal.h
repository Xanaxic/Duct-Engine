#pragma once

// Internal typed-intent assembly seam for the Project Manager surface and unit tests.
// Product adapters must consume DrawProjectManagerSurface instead of including this header.

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_surface_controls.h"
#include "engine/ui/editor_surfaces/project_manager_surface_intent.h"

#include <string_view>

namespace duct::editor {

struct ProjectManagerContentView;
struct ProjectManagerSurfaceState;

} // namespace duct::editor

namespace duct::editor::detail {

void AppendProjectManagerToolbarIntents(const ProjectManagerProjectToolbarResult& controls,
                                        bool scanInProgress, ProjectManagerSurfaceResult& result);

void AppendProjectManagerProjectDetailIntents(const ProjectManagerProjectDetailResult& controls,
                                              std::string_view projectId,
                                              ProjectManagerSurfaceResult& result);

void AppendProjectManagerTemplateDetailIntents(const ProjectManagerTemplateDetailResult& controls,
                                               std::string_view templateId,
                                               ProjectManagerSurfaceResult& result);

void AppendProjectManagerStatusBarIntents(const ProjectManagerStatusBarResult& controls,
                                          ProjectManagerSurfaceResult& result);

void AppendProjectManagerBrowseIntent(const ProjectManagerPathFieldResult& controls,
                                      ProjectManagerBrowseTarget target,
                                      ProjectManagerSurfaceResult& result);

[[nodiscard]] auto AppendProjectManagerCreateProjectIntent(bool committed,
                                                           const ProjectManagerContentView& content,
                                                           const ProjectManagerSurfaceState& state,
                                                           ProjectManagerSurfaceResult& result)
    -> Result<void>;

[[nodiscard]] auto AppendProjectManagerSaveTemplateIntent(bool committed,
                                                          const ProjectManagerContentView& content,
                                                          const ProjectManagerSurfaceState& state,
                                                          ProjectManagerSurfaceResult& result)
    -> Result<void>;

[[nodiscard]] auto AppendProjectManagerConfirmationIntent(bool committed,
                                                          const ProjectManagerContentView& content,
                                                          const ProjectManagerSurfaceState& state,
                                                          ProjectManagerSurfaceResult& result)
    -> Result<void>;

} // namespace duct::editor::detail
