#pragma once

// GizmoToolBase — shared implementation for TranslateTool / RotateTool / ScaleTool.
//
// Each gizmo tool:
//   1. Reads the primary selected entity from EditContext::selection.
//   2. Gets the entity's local Transform and parent's LocalToWorld.
//   3. Calls ComposeWorldMatrix(local, parentWorld) → objectMatrix.
//   4. Calls EditorGizmo::Draw(desc) each frame.
//   5. On gizmo.started:  snapshots before_, calls EditorTransaction::Begin.
//   6. On gizmo.changed:  calls EditorTransaction::Preview (per-frame mutation).
//   7. On gizmo.ended:    calls DecomposeWorldMatrixToLocal, EditorTransaction::Commit.
//   8. On Cancel pressed: calls EditorTransaction::Cancel.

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
    editor_widgets::EditorGizmo          gizmo_;

    // Snapshot taken at drag-start.
    scene::Transform before_{};
};

} // namespace duct::editor
