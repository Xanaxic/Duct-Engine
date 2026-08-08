#pragma once

#include "editor-app/app/product/projection/editor_output_log_projector.h"

#include <span>

namespace duct::editor {

[[nodiscard]] auto DispatchEditorOutputLogIntents(EditorOutputLogUiState& state,
                                                  const EditorOutputLogProjection& projection,
                                                  std::span<const EditorOutputLogIntent> intents)
    -> Result<void>;

} // namespace duct::editor
