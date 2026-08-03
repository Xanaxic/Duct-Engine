#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

namespace duct::dgui {
class DguiContext;
}

namespace duct::editor {

struct EditorUiPreviewTypography {
    ui_theme::UiFontBinding chromeTitleBinding{};
    ui_theme::UiFontBinding panelTitleBinding{};
    ui_theme::UiFontBinding deckSectionTitleBinding{};
    ui_theme::UiFontBinding bodyBinding{};
    ui_theme::UiFontBinding annotationBinding{};

    [[nodiscard]] auto BindingForLogicalSize(float logicalSize) const noexcept
        -> const ui_theme::UiFontBinding*;
};

[[nodiscard]] auto ResolveEditorUiPreviewTypography(const dgui::DguiContext& context)
    -> Result<EditorUiPreviewTypography>;

} // namespace duct::editor
