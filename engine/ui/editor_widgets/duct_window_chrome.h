#pragma once

#include "engine/core/error/result.h"

#include <cstdint>

namespace duct::editor_widgets {

struct DuctWindowChromeButtonStripDesc {
    std::uint32_t logicalWidth = 0;
    std::int32_t titleBarHeight = 32;
    std::int32_t buttonWidth = 46;
    bool isMaximized = false;
};

struct DuctWindowChromeRect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

struct DuctWindowChromeButtonStripResult {
    DuctWindowChromeRect titleBarRect{};
    DuctWindowChromeRect buttonStripRect{};
    DuctWindowChromeRect minimizeButtonRect{};
    DuctWindowChromeRect maximizeButtonRect{};
    DuctWindowChromeRect closeButtonRect{};
};

[[nodiscard]] auto DuctWindowChromeButtonStrip(const DuctWindowChromeButtonStripDesc& desc)
    -> Result<DuctWindowChromeButtonStripResult>;

} // namespace duct::editor_widgets
