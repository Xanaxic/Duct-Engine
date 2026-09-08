#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"

namespace duct::editor {

struct WorkTrayScrollMetrics {
    float gutterWidth = 0.0F;
    float maximumOffset = 0.0F;
    bool visible = false;
};

[[nodiscard]] auto ComputeWorkTrayScrollMetrics(float viewportHeight, float contentHeight,
                                                      ui_runtime::UiLayoutScale uiScale)
    -> Result<WorkTrayScrollMetrics>;

} // namespace duct::editor
