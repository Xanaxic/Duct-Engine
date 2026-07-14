#pragma once

// Internal typed-intent assembly seam for the Project Manager visual surface and unit tests.
// Product adapters must consume DrawProjectManagerVisualPreview instead of including this header.

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_controls.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_intent.h"

#include <string_view>

namespace duct::editor {

struct ProjectManagerVisualContentView;
struct ProjectManagerVisualPreviewState;

} // namespace duct::editor

namespace duct::editor::detail {

void AppendProjectManagerVisualToolbarIntents(
    const ProjectManagerVisualProjectToolbarResult& controls,
    ProjectManagerVisualSurfaceResult& result);

void AppendProjectManagerVisualProjectDetailIntents(
    const ProjectManagerVisualProjectDetailResult& controls, std::string_view projectId,
    ProjectManagerVisualSurfaceResult& result);

void AppendProjectManagerVisualTemplateDetailIntents(
    const ProjectManagerVisualTemplateDetailResult& controls, std::string_view templateId,
    ProjectManagerVisualSurfaceResult& result);

void AppendProjectManagerVisualStatusBarIntents(const ProjectManagerVisualStatusBarResult& controls,
                                                ProjectManagerVisualSurfaceResult& result);

void AppendProjectManagerVisualBrowseIntent(const ProjectManagerVisualPathFieldResult& controls,
                                            ProjectManagerVisualBrowseTarget target,
                                            ProjectManagerVisualSurfaceResult& result);

[[nodiscard]] auto AppendProjectManagerVisualCreateProjectIntent(
    bool committed, const ProjectManagerVisualContentView& content,
    const ProjectManagerVisualPreviewState& state, ProjectManagerVisualSurfaceResult& result)
    -> Result<void>;

[[nodiscard]] auto AppendProjectManagerVisualSaveTemplateIntent(
    bool committed, const ProjectManagerVisualContentView& content,
    const ProjectManagerVisualPreviewState& state, ProjectManagerVisualSurfaceResult& result)
    -> Result<void>;

[[nodiscard]] auto AppendProjectManagerVisualConfirmationIntent(
    bool committed, const ProjectManagerVisualContentView& content,
    const ProjectManagerVisualPreviewState& state, ProjectManagerVisualSurfaceResult& result)
    -> Result<void>;

} // namespace duct::editor::detail
