#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"

#include <array>

namespace duct::ui_runtime {

class UiIconRegistry {
  public:
    UiIconRegistry() = default;

    [[nodiscard]] auto Apply(
        const std::array<char32_t, imgui_theme::kEditorIconRoleCount>& codepoints)
        -> Result<void>;
    [[nodiscard]] auto Codepoint(imgui_theme::EditorIconRole role) const -> Result<char32_t>;

  private:
    bool hasValue_ = false;
    std::array<char32_t, imgui_theme::kEditorIconRoleCount> codepoints_{};
};

} // namespace duct::ui_runtime
