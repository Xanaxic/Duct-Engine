#pragma once

#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"
#include "engine/ui/editor_surfaces/project_manager_surface_model.h"

namespace duct::editor::project_manager {

// Returns a borrowed view over process-lifetime immutable preview fixture storage.
[[nodiscard]] auto MockContentView() noexcept -> ContentView;
[[nodiscard]] auto PreviewContentView(PreviewScenario scenario) -> Result<ContentView>;

} // namespace duct::editor::project_manager
