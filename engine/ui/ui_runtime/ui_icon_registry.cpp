#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include "engine/core/error/error_code.h"

#include <string>

namespace duct::ui_runtime {

namespace {

constexpr char32_t kUnboundIconCodepoint = static_cast<char32_t>(-1);

} // namespace

auto UiIconRegistry::Apply(
    const std::array<char32_t, imgui_theme::kEditorIconRoleCount>& codepoints) -> Result<void> {
    codepoints_ = codepoints;
    hasValue_ = true;
    return Result<void>::Ok();
}

auto UiIconRegistry::Codepoint(imgui_theme::EditorIconRole role) const -> Result<char32_t> {
    if (!hasValue_) {
        return Result<char32_t>::Err(ErrorCode::InvalidData, "UiIconRegistry is empty");
    }

    const auto index = static_cast<std::size_t>(role);
    if (index >= codepoints_.size()) {
        return Result<char32_t>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry: icon role out of range");
    }

    const char32_t codepoint = codepoints_[index];
    if (codepoint == kUnboundIconCodepoint) {
        return Result<char32_t>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry: icon role is unbound");
    }

    return Result<char32_t>::Ok(codepoint);
}

} // namespace duct::ui_runtime
