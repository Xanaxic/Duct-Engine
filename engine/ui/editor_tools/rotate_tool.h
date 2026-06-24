#pragma once

#include "engine/ui/editor_tools/gizmo_tool_base.h"
#include "engine/ui/editor_widgets/editor_gizmo.h"

namespace duct::editor {

class RotateTool final : public GizmoToolBase {
public:
    RotateTool() : GizmoToolBase(editor_widgets::EditorGizmoOperation::Rotate) {}
    [[nodiscard]] auto Name() const noexcept -> std::string_view override { return "rotate"; }
};

} // namespace duct::editor
