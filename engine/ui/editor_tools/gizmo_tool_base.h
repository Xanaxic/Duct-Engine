#pragma once

// GizmoToolBase draws EditorGizmo in the Viewport pane canvas and reports an
// observation. Scene mutation is owned by the product coordinator.

#include "engine/core/error/result.h"
#include "engine/ui/editor_tools/editor_tool.h"
#include "engine/ui/editor_widgets/editor_gizmo.h"

namespace duct::editor {

class GizmoToolBase : public IEditorTool {
  public:
    explicit GizmoToolBase(editor_widgets::EditorGizmoOperation operation);
    ~GizmoToolBase() override = default;

    GizmoToolBase(const GizmoToolBase&) = delete;
    auto operator=(const GizmoToolBase&) -> GizmoToolBase& = delete;
    GizmoToolBase(GizmoToolBase&&) = default;
    auto operator=(GizmoToolBase&&) -> GizmoToolBase& = default;

    [[nodiscard]] auto Tick(const EditorToolFrameDesc& desc) -> Result<void> override;
    void OnDeactivate() noexcept override;

  private:
    editor_widgets::EditorGizmoOperation operation_;
    editor_widgets::EditorGizmo gizmo_;
};

} // namespace duct::editor
