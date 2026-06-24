#pragma once

// GizmoToolBase is the shared implementation for TranslateTool, RotateTool, and
// ScaleTool. It routes every drag through EditorTransaction; there is no direct
// transform write path outside preview mutations and command commits.

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/scene/components/transform.h"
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

    // Snapshot taken at drag-start.
    scene::Transform before_{};
};

} // namespace duct::editor
