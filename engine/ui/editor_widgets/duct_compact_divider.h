#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"

#include <array>
#include <cstdint>

namespace duct::editor_widgets {

enum class DuctCompactDividerOrientation : std::uint8_t {
    Horizontal,
    Vertical,
};

struct DuctCompactDividerDesc {
    DuctCompactDividerOrientation orientation = DuctCompactDividerOrientation::Horizontal;
    float position = 0.0F;
    float start = 0.0F;
    float end = 0.0F;
    dgui::DguiColor baseColor = 0;
};

struct DuctCompactDividerBand {
    dgui::DguiRect rect{};
    dgui::DguiColor color = 0;
};

using DuctCompactDividerBands = std::array<DuctCompactDividerBand, 4>;

[[nodiscard]] auto BuildDuctCompactDividerBands(const DuctCompactDividerDesc& desc)
    -> Result<DuctCompactDividerBands>;

[[nodiscard]] auto DrawDuctCompactDivider(dgui::DguiCanvas& canvas,
                                          const DuctCompactDividerDesc& desc) -> Result<void>;

} // namespace duct::editor_widgets
