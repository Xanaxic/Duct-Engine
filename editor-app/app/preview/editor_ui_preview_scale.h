#pragma once

#include "engine/core/error/result.h"

#include <cstdint>

namespace duct::editor {

enum class EditorUiPreviewScaleMode : std::uint8_t {
    Auto,
    Percent100,
    Percent125,
    Percent150,
};

struct EditorUiPreviewScale {
    float effectiveScale = 1.0F;
    float logicalScale = 1.0F;
};

[[nodiscard]] auto ResolveEditorUiPreviewScale(EditorUiPreviewScaleMode mode, float systemScale,
                                               std::uint32_t displayPixelHeight)
    -> Result<EditorUiPreviewScale>;

} // namespace duct::editor
