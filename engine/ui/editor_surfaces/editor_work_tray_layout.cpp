#include "engine/ui/editor_surfaces/editor_work_tray_layout.h"

#include "engine/core/error/error_code.h"
#include <algorithm>
#include <cmath>

namespace duct::editor {

auto ComputeWorkTrayScrollMetrics(float viewportHeight, float contentHeight,
                                        ui_runtime::UiLayoutScale uiScale)
    -> Result<WorkTrayScrollMetrics> {
    if (!std::isfinite(viewportHeight) || viewportHeight <= 0.0F || !std::isfinite(contentHeight) ||
        contentHeight < 0.0F || !std::isfinite(uiScale.Value()) || uiScale.Value() <= 0.0F) {
        return Result<WorkTrayScrollMetrics>::Err(
            ErrorCode::InvalidData, "Work Tray scroll metrics require a finite positive domain",
            ErrorSubsystem::Editor);
    }
    const float maximumOffset = std::max(0.0F, contentHeight - viewportHeight);
    return Result<WorkTrayScrollMetrics>::Ok({
        .gutterWidth = maximumOffset > 0.0F ? 11.0F * uiScale.Value() : 0.0F,
        .maximumOffset = maximumOffset,
        .visible = maximumOffset > 0.0F,
    });
}

} // namespace duct::editor
