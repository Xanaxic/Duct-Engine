#pragma once

#include "engine/ui/editor_tools/gizmo_tool_base.h"
#include "engine/ui/editor_widgets/editor_gizmo.h"

namespace duct::editor {

class ScaleTool final : public GizmoToolBase {
public:
    ScaleTool() : GizmoToolBase(editor_widgets::EditorGizmoOperation::Scale) {}
    [[nodiscard]] auto Name() const noexcept -> std::string_view override { return "scale"; }
};

} // namespace duct::editor
