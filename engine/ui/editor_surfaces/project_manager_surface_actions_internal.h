#pragma once

// Internal typed-intent assembly seam for the Project Manager surface and unit tests.
// Product adapters must consume DrawProjectManagerSurface instead of including this header.

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_surface_controls.h"
#include "engine/ui/editor_surfaces/project_manager_surface_intent.h"

#include <string_view>

namespace duct::editor::project_manager {

struct ContentView;
struct SurfaceState;

void AppendToolbarIntents(const ProjectToolbarResult& controls, bool scanInProgress,
                          SurfaceResult& result);

void AppendProjectDetailIntents(const ProjectDetailResult& controls, std::string_view projectId,
                                SurfaceResult& result);

void AppendTemplateDetailIntents(const TemplateDetailResult& controls, std::string_view templateId,
                                 SurfaceResult& result);

void AppendStatusBarIntents(const StatusBarResult& controls, SurfaceResult& result);

void AppendBrowseIntent(const PathFieldResult& controls, BrowseTarget target,
                        SurfaceResult& result);

[[nodiscard]] auto AppendCreateProjectIntent(bool committed, const ContentView& content,
                                             const SurfaceState& state, SurfaceResult& result)
    -> Result<void>;

[[nodiscard]] auto AppendSaveTemplateIntent(bool committed, const ContentView& content,
                                            const SurfaceState& state, SurfaceResult& result)
    -> Result<void>;

[[nodiscard]] auto AppendConfirmationIntent(bool committed, const ContentView& content,
                                            const SurfaceState& state, SurfaceResult& result)
    -> Result<void>;

} // namespace duct::editor::project_manager
