#pragma once

#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"

namespace duct::editor_widgets {

struct NumberFieldDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    float value = 0;
    int precision = 3;
    std::string_view suffix{};
    float dragStep = 0;
    dgui::TextInputFontSource font = ui_theme::FontRole::Ui;
    dgui::Color axisMarker = 0;
    bool disabled = false;
};

[[nodiscard]] auto NumberField(const dgui::Context& context, dgui::Canvas& canvas,
                               const NumberFieldDesc& desc) -> Result<dgui::EditResult<float>>;

} // namespace duct::editor_widgets
