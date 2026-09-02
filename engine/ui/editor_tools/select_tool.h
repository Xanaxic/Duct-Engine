#pragma once

// SelectTool is the default non-gizmo viewport tool. Viewport picking is owned by
// EditorViewportPicker after overlay tick; this tool only participates in activation.

#include "engine/ui/editor_tools/editor_tool.h"

namespace duct::editor {

class SelectTool final : public IEditorTool {
  public:
    SelectTool() = default;
    ~SelectTool() override = default;

    [[nodiscard]] auto Tick(const EditorToolFrameDesc& /*desc*/) -> Result<void> override {
        return Result<void>::Ok();
    }

    [[nodiscard]] auto Name() const noexcept -> std::string_view override { return "select"; }
};

} // namespace duct::editor
