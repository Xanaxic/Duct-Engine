#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include <cstdint>

namespace duct::editor_widgets {

enum class DuctCheckboxState : std::uint8_t {
    Unchecked,
    Checked,
    Indeterminate,
};

struct DuctCheckboxDesc {
    dgui::DguiRect rect{};
    DuctCheckboxState state = DuctCheckboxState::Unchecked;
    ui_runtime::UiLayoutScale scale;
};

/// Draws the catalog Checkbox state without owning product value or row interaction.
[[nodiscard]] auto DrawDuctCheckbox(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                    const DuctCheckboxDesc& desc) -> Result<void>;

} // namespace duct::editor_widgets
