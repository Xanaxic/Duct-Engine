#pragma once

#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "engine/core/error/result.h"

#include <span>

namespace duct::editor {

class InspectorIntentDispatcher final {
  public:
    [[nodiscard]] auto Dispatch(InspectorUiState& state,
                                const InspectorProjection& projection,
                                std::span<const InspectorIntent> intents) -> Result<void>;
};

} // namespace duct::editor
