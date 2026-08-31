#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"

namespace duct::editor {

struct EditorWorkTrayScrollMetrics {
    float gutterWidth = 0.0F;
    float maximumOffset = 0.0F;
    bool visible = false;
};

[[nodiscard]] auto ComputeEditorWorkTrayScrollMetrics(float viewportHeight, float contentHeight,
                                                      ui_runtime::UiLayoutScale uiScale)
    -> Result<EditorWorkTrayScrollMetrics>;

} // namespace duct::editor
