#pragma once

#include "engine/ui/ui_theme/ui_theme_tokens.h"

namespace duct::editor {

// App-local theme experiment for --editor-preview. The Project Manager and
// product editor continue to consume the unmodified PreviewGraphite source.
[[nodiscard]] auto MakeEditorUiPreviewThemeSource() -> ui_theme::UiThemeSourceTokens;

} // namespace duct::editor
