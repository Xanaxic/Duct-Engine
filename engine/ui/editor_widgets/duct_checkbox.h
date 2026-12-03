#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include <cstdint>

namespace duct::editor_widgets {

enum class CheckboxState : std::uint8_t {
    Unchecked,
    Checked,
    Indeterminate,
};

struct CheckboxDesc {
    dgui::Rect rect{};
    CheckboxState state = CheckboxState::Unchecked;
    ui_runtime::LayoutScale scale;
    bool compact = false;
};

/// Draws the catalog Checkbox state without owning product value or row interaction.
[[nodiscard]] auto DrawCheckbox(const dgui::Context& context, dgui::Canvas& canvas,
                                const CheckboxDesc& desc) -> Result<void>;

} // namespace duct::editor_widgets
