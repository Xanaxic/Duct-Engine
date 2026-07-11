#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"

namespace duct::core {
struct PropertyInfo;
} // namespace duct::core

namespace duct::editor_framework {
struct EditContext;
class EditorReflectionContext;
} // namespace duct::editor_framework

namespace duct::editor {

/// Inspector panel: for the selected entity, shows each reflected component
/// through DGUI. Editable fields must route future writeback through
/// EditContext's command stack.
///
/// Component access goes through EditorReflectionContext's type-erased
/// registries. The instance view returned per component is frame-local and used
/// only within Draw().
class InspectorPanel final : public editor_framework::IEditorPanel {
  public:
    /// Validate the reflected inspector model for the current selection.
    auto Draw(editor_framework::EditContext& context,
              const editor_framework::EditorReflectionContext& reflection) -> Result<void>;

    [[nodiscard]] auto Desc() const noexcept -> const editor_framework::EditorPanelDesc& override;
    auto Draw(editor_framework::EditorPanelContext& ctx) -> Result<void> override;
};

} // namespace duct::editor
