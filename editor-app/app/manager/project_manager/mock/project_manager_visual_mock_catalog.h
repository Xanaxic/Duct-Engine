#pragma once

#include "engine/ui/editor_surfaces/project_manager_visual_preview_model.h"

namespace duct::editor {

// Returns a borrowed view over process-lifetime immutable preview fixture storage.
[[nodiscard]] auto ProjectManagerVisualMockContentView() noexcept
    -> ProjectManagerVisualContentView;

} // namespace duct::editor
