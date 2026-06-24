#pragma once

#include "engine/ui/editor_tools/gizmo_tool_base.h"
#include "engine/ui/editor_widgets/editor_gizmo.h"

namespace duct::editor {

class TranslateTool final : public GizmoToolBase {
public:
    TranslateTool() : GizmoToolBase(editor_widgets::EditorGizmoOperation::Translate) {}
    [[nodiscard]] auto Name() const noexcept -> std::string_view override { return "translate"; }
};

} // namespace duct::editor
