#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_ui/property_renderer.h"

namespace duct::editor_framework {
struct EditContext;
class EditorReflectionContext;
} // namespace duct::editor_framework

namespace duct::editor {

/// Inspector panel: for the selected entity, shows each reflected component and
/// submits property edits through EditContext's command stack.
///
/// Component access goes through EditorReflectionContext's type-erased
/// registries. The instance view returned per component is frame-local and used
/// only within Draw().
class InspectorPanel {
  public:
    /// Draw the "Inspector" window for the current `selection`. Must be called
    /// inside an active ImGui frame.
    auto Draw(editor_framework::EditContext& context,
              const editor_framework::EditorReflectionContext& reflection) -> Result<void>;

  private:
    editor_ui::PropertyRenderer renderer_{};
};

} // namespace duct::editor
