#pragma once

#include "engine/core/error/result.h"

#include <cstdint>

namespace duct::editor_widgets {

struct DuctWindowChromeButtonStripDesc {
    std::uint32_t logicalWidth = 0;
    std::int32_t titleBarHeight = 32;
    std::int32_t buttonWidth = 46;
};

struct DuctWindowChromeButtonStripResult {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

[[nodiscard]] auto DuctWindowChromeButtonStrip(const DuctWindowChromeButtonStripDesc& desc)
    -> Result<DuctWindowChromeButtonStripResult>;

} // namespace duct::editor_widgets
