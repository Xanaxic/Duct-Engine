#pragma once

#include "editor-app/app/product/projection/editor_output_log_projector.h"

#include <span>

namespace duct::editor {

[[nodiscard]] auto DispatchOutputLogIntents(OutputLogUiState& state,
                                            const OutputLogProjection& projection,
                                            std::span<const OutputLogIntent> intents)
    -> Result<std::optional<std::string>>;

} // namespace duct::editor
