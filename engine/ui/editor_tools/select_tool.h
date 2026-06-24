#pragma once

// SelectTool (PR 9 — batch-e6-pr9)
//
// The "Q" tool — no gizmo. Used as the default tool when nothing is selected.
// E6: no mouse-picking (that's E9). This tool is a named placeholder that
// activates via Q and does nothing beyond being "active".

#include "engine/ui/editor_tools/editor_tool.h"

namespace duct::editor {

class SelectTool final : public IEditorTool {
public:
    SelectTool() = default;
    ~SelectTool() override = default;

    [[nodiscard]] auto Tick(const EditorToolFrameDesc& /*desc*/) -> Result<void> override {
        // E6: no mouse picking. Tool is a named placeholder.
        return Result<void>::Ok();
    }

    [[nodiscard]] auto Name() const noexcept -> std::string_view override { return "select"; }
};

} // namespace duct::editor
