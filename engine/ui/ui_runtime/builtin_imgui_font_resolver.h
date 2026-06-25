#pragma once

#include "engine/ui/imgui_theme/imgui_theme.h"

namespace duct::ui_runtime {

class BuiltInImGuiFontResolver final : public imgui_theme::IEditorFontResolver {
  public:
    [[nodiscard]] auto ResolveFont(const imgui_theme::EditorFontSpec& spec)
        -> Result<imgui_theme::EditorFontBinding> override;
};

} // namespace duct::ui_runtime
