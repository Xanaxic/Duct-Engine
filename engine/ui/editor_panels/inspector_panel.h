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

/// Inspector panel: for the selected entity, shows each reflected component and
/// submits property edits through EditContext's command stack.
///
/// Component access goes through EditorReflectionContext's type-erased
/// registries. The instance view returned per component is frame-local and used
/// only within Draw().
class InspectorPanel final : public editor_framework::IEditorPanel {
  public:
    /// Draw the "Inspector" window for the current `selection`. Must be called
    /// inside an active ImGui frame.
    auto Draw(editor_framework::EditContext& context,
              const editor_framework::EditorReflectionContext& reflection) -> Result<void>;

    [[nodiscard]] auto Desc() const noexcept -> const editor_framework::EditorPanelDesc& override;
    auto Draw(editor_framework::EditorPanelContext& ctx) -> Result<void> override;

};

} // namespace duct::editor
