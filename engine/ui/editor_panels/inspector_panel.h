#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_panels/hierarchy_panel.h" // EditorSelection
#include "engine/ui/editor_ui/property_renderer.h"

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor_framework {
class EditorReflectionContext;
} // namespace duct::editor_framework

namespace duct::editor {

/// Read-only Inspector panel: for the selected entity, shows each reflected
/// component it has, drawn through the editor_ui PropertyRenderer.
///
/// Component access goes through the EditorReflectionContext's
/// ComponentInspectorRegistry (type-erased, read-only) — the panel never reads
/// ECS storage directly and never hardcodes component types. The instance view
/// returned per component is frame-local and used only within Draw().
class InspectorPanel {
  public:
    /// Draw the "Inspector" window for the current `selection`. Must be called
    /// inside an active ImGui frame. With no selection, shows a hint. Components
    /// the entity lacks are skipped; a selected entity with no reflected
    /// components shows an explicit "no inspectable components" note.
    auto Draw(const scene::SceneWorld& sceneWorld,
              const editor_framework::EditorReflectionContext& reflection,
              const EditorSelection& selection) -> Result<void>;

  private:
    editor_ui::PropertyRenderer renderer_{};
};

} // namespace duct::editor
