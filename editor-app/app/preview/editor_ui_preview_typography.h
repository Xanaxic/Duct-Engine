#pragma once

#include "engine/core/error/result.h"

struct ImFont;

namespace duct::dgui {
class DguiContext;
}

namespace duct::editor {

struct EditorUiPreviewTypography {
    ImFont* chromeTitle = nullptr;
    ImFont* panelTitle = nullptr;
    ImFont* deckSectionTitle = nullptr;
    ImFont* body = nullptr;
    ImFont* annotation = nullptr;

    [[nodiscard]] auto FontForLogicalSize(float logicalSize) const noexcept -> ImFont*;
};

[[nodiscard]] auto ResolveEditorUiPreviewTypography(const dgui::DguiContext& context)
    -> Result<EditorUiPreviewTypography>;

} // namespace duct::editor
