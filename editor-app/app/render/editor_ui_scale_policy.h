#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_global_toolbar_surface.h"

namespace duct::editor {

// Resolves only the user/accessibility multiplier. Platform framebuffer scale
// belongs exclusively to EditorProductUiHost and must never be inferred from
// monitor resolution in product or surface code.
[[nodiscard]] auto ResolveEditorUserScale(EditorUiScaleChoice choice) -> Result<float>;

} // namespace duct::editor
