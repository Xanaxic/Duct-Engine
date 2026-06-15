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

/// Inspector panel: for the selected entity, shows each reflected component it
/// has and routes property edits through the shared writeback helper.
///
/// Component access goes through EditorReflectionContext's type-erased
/// registries. The instance view returned per component is frame-local and used
/// only within Draw().
class InspectorPanel {
  public:
    /// Draw the "Inspector" window for the current `selection`. Must be called
    /// inside an active ImGui frame. If `sceneModifiedOut` is non-null, it is
    /// OR-ed with true when a property was successfully written this frame.
    auto Draw(scene::SceneWorld& sceneWorld,
              const editor_framework::EditorReflectionContext& reflection,
              const EditorSelection& selection, bool* sceneModifiedOut = nullptr) -> Result<void>;

  private:
    editor_ui::PropertyRenderer renderer_{};
};

} // namespace duct::editor
