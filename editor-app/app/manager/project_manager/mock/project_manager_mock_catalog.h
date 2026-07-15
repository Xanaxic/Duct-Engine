#pragma once

#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"
#include "engine/ui/editor_surfaces/project_manager_surface_model.h"

namespace duct::editor {

// Returns a borrowed view over process-lifetime immutable preview fixture storage.
[[nodiscard]] auto ProjectManagerMockContentView() noexcept -> ProjectManagerContentView;
[[nodiscard]] auto ProjectManagerPreviewContentView(ProjectManagerPreviewScenario scenario)
    -> Result<ProjectManagerContentView>;

} // namespace duct::editor
