#pragma once

#include "engine/ui/editor_surfaces/project_manager_surface_model.h"

namespace duct::editor {

// Returns a borrowed view over process-lifetime immutable preview fixture storage.
[[nodiscard]] auto ProjectManagerMockContentView() noexcept
    -> ProjectManagerContentView;

} // namespace duct::editor
