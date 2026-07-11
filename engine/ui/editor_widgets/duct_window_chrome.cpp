#include "engine/ui/editor_widgets/duct_window_chrome.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <string>

namespace duct::editor_widgets {

auto DuctWindowChromeButtonStrip(const DuctWindowChromeButtonStripDesc& desc)
    -> Result<DuctWindowChromeButtonStripResult> {
    if (desc.logicalWidth == 0) {
        return Result<DuctWindowChromeButtonStripResult>::Err(
            ErrorCode::InvalidData, "DuctWindowChromeButtonStrip requires non-zero width");
    }
    if (desc.titleBarHeight <= 0 || desc.buttonWidth <= 0) {
        return Result<DuctWindowChromeButtonStripResult>::Err(
            ErrorCode::InvalidData, "DuctWindowChromeButtonStrip requires positive button metrics");
    }
    const float width = static_cast<float>(desc.logicalWidth);
    const float height = static_cast<float>(desc.titleBarHeight);
    const float requestedButtonWidth = static_cast<float>(desc.buttonWidth);
    const float stripWidth = std::min(width, requestedButtonWidth * 3.0F);
    const float buttonWidth = stripWidth / 3.0F;
    const float stripX = width - stripWidth;

    const DuctWindowChromeRect titleBar{.x = 0.0F, .y = 0.0F, .width = width, .height = height};
    const DuctWindowChromeRect strip{.x = stripX, .y = 0.0F, .width = stripWidth, .height = height};
    const DuctWindowChromeRect minimize{
        .x = stripX, .y = 0.0F, .width = buttonWidth, .height = height};
    const DuctWindowChromeRect maximize{
        .x = stripX + buttonWidth, .y = 0.0F, .width = buttonWidth, .height = height};
    const DuctWindowChromeRect close{
        .x = stripX + (buttonWidth * 2.0F), .y = 0.0F, .width = buttonWidth, .height = height};

    // Painting is owned by DGUI.  This widget retains only the stable geometry
    // contract consumed by the window/chrome controller.
    return Result<DuctWindowChromeButtonStripResult>::Ok(DuctWindowChromeButtonStripResult{
        .titleBarRect = titleBar,
        .buttonStripRect = strip,
        .minimizeButtonRect = minimize,
        .maximizeButtonRect = maximize,
        .closeButtonRect = close,
    });
}

} // namespace duct::editor_widgets
