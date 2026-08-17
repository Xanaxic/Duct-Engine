#pragma once

#include "engine/core/error/result.h"
namespace duct::editor {

struct EditorWorkTrayScrollMetrics {
    float gutterWidth = 0.0F;
    float maximumOffset = 0.0F;
    bool visible = false;
};

[[nodiscard]] auto ComputeEditorWorkTrayScrollMetrics(float viewportHeight, float contentHeight,
                                                      float uiScale)
    -> Result<EditorWorkTrayScrollMetrics>;

} // namespace duct::editor
