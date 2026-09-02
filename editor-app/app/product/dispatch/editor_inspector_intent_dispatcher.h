#pragma once

#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "engine/core/error/result.h"

#include <span>

namespace duct::editor {

class EditorInspectorIntentDispatcher final {
  public:
    [[nodiscard]] auto Dispatch(EditorInspectorUiState& state,
                                const EditorInspectorProjection& projection,
                                std::span<const EditorInspectorIntent> intents) -> Result<void>;
};

} // namespace duct::editor
