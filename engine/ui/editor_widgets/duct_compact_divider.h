#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace duct::editor_widgets {

enum class CompactDividerOrientation : std::uint8_t {
    Horizontal,
    Vertical,
};

struct CompactDividerDesc {
    CompactDividerOrientation orientation = CompactDividerOrientation::Horizontal;
    float position = 0.0F;
    float start = 0.0F;
    float end = 0.0F;
    dgui::Color baseColor = 0;
};

struct CompactDividerBand {
    dgui::Rect rect{};
    dgui::Color color = 0;
};

using CompactDividerBands = std::array<CompactDividerBand, 4>;

[[nodiscard]] auto BuildCompactDividerBands(const CompactDividerDesc& desc)
    -> Result<CompactDividerBands>;

[[nodiscard]] auto DrawCompactDivider(dgui::Canvas& canvas, const CompactDividerDesc& desc)
    -> Result<void>;

// Flat form heading. Only subsequent groups have a top separator.
[[nodiscard]] auto DrawFormGroupHeading(const dgui::Context& context, dgui::Canvas& canvas,
                                        dgui::Rect rect, std::string_view label, bool separate)
    -> Result<void>;

} // namespace duct::editor_widgets
