#pragma once

#include "labs/ui_lab/workspace/ui_lab_workspace_surfaces.h"

namespace duct::ui_lab {

[[nodiscard]] auto DrawChromeVisualMatrix(UiLabWorkspaceSurfaceContext& context) -> Result<void>;

} // namespace duct::ui_lab
