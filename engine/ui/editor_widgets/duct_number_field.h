#pragma once

#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"

namespace duct::editor_widgets {

// Source units. Both angular variants are displayed and edited in degrees.
enum class NumberUnit : std::uint8_t {
    None,
    Metres,
    Degrees,
    Radians,
    CandelaPerSquareMetre,
    Seconds
};

struct NumberFieldDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    double value = 0;
    int precision = 3;
    NumberUnit unit = NumberUnit::None;
    double step = 0.01;
    std::optional<double> minimum{};
    std::optional<double> maximum{};
    dgui::TextInputFontSource font = ui_theme::FontRole::Body;
    std::string_view axis{};
    dgui::Color axisColor = 0;
    bool integer = false;
    bool disabled = false;
    std::uint64_t inputGeneration = 0;
    // A presentation suffix when the source unit has no inline suffix of its own.
    std::string_view displaySuffix{};
    bool rejectOutOfRangeText = false;
    bool formChrome = false;
    bool showMeter = false;
    bool inspectorChrome = false;
};

[[nodiscard]] auto NumberField(const dgui::Context& context, dgui::Canvas& canvas,
                               const NumberFieldDesc& desc) -> Result<dgui::NumberEditResult>;

} // namespace duct::editor_widgets
