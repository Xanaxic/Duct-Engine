#pragma once

// GizmoToolBase draws Gizmo in the Viewport pane canvas and reports an
// observation. Scene mutation is owned by the product coordinator.

#include "engine/core/error/result.h"
#include "engine/ui/editor_tools/editor_tool.h"
#include "engine/ui/editor_widgets/editor_gizmo.h"

namespace duct::editor {

class GizmoToolBase : public ITool {
  public:
    explicit GizmoToolBase(editor_widgets::GizmoOperation operation);
    ~GizmoToolBase() override = default;

    GizmoToolBase(const GizmoToolBase&) = delete;
    auto operator=(const GizmoToolBase&) -> GizmoToolBase& = delete;
    GizmoToolBase(GizmoToolBase&&) = default;
    auto operator=(GizmoToolBase&&) -> GizmoToolBase& = default;

    [[nodiscard]] auto Tick(const ToolFrameDesc& desc) -> Result<void> override;
    void OnDeactivate() noexcept override;

  private:
    editor_widgets::GizmoOperation operation_;
    editor_widgets::Gizmo gizmo_;
};

} // namespace duct::editor
