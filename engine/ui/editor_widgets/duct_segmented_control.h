#pragma once

#include "engine/ui/dgui/dgui_canvas.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

namespace duct::editor_widgets {

struct SegmentOption {
    dgui::Id id{};
    std::string_view label{};
    bool selected = false;
};

struct SegmentedControlResult {
    std::optional<std::size_t> pressed{};
    std::optional<std::size_t> hovered{};
    dgui::Rect hoveredRect{};
    bool focused = false;
};

[[nodiscard]] auto
SegmentedControl(const dgui::Context& context, dgui::Canvas& canvas, dgui::Id id, dgui::Rect rect,
                 ui_theme::FontBinding font, std::span<const SegmentOption> options, bool disabled,
                 ui_theme::ColorRole surface = ui_theme::ColorRole::SurfaceControl)
    -> Result<SegmentedControlResult>;

} // namespace duct::editor_widgets
