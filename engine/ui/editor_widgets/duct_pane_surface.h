#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"

namespace duct::editor_widgets {

struct DuctPaneSurfaceEdges {
    bool leftOuter = true;
    bool topOuter = true;
    bool rightOuter = true;
    bool bottomOuter = true;
};

struct DuctPaneSurfaceMetrics {
    float visualGap = 4.0F;
    float splitterHitArea = 8.0F;
    float outerPadding = 4.0F;
    float innerShadowThickness = 1.0F;
    float rounding = 3.0F;
};

struct DuctPaneSurfaceStyle {
    dgui::DguiColor surface = 0;
    dgui::DguiColor innerShadow = 0;
};

struct DuctPaneSurfaceDesc {
    dgui::DguiRect allocationRect{};
    DuctPaneSurfaceEdges edges{};
    DuctPaneSurfaceMetrics metrics{};
    DuctPaneSurfaceStyle style{};
};

struct DuctPaneSurfaceLayout {
    dgui::DguiRect allocationRect{};
    dgui::DguiRect surfaceRect{};
    dgui::DguiRect contentRect{};
    dgui::DguiRect shadowBounds{};
};

enum class DuctSplitterOrientation {
    Vertical,
    Horizontal,
};

struct DuctSplitterDesc {
    DuctSplitterOrientation orientation = DuctSplitterOrientation::Vertical;
    float center = 0.0F;
    float spanMin = 0.0F;
    float spanMax = 0.0F;
    DuctPaneSurfaceMetrics metrics{};
};

struct DuctSplitterLayout {
    dgui::DguiRect visualGapRect{};
    dgui::DguiRect hitRect{};
};

[[nodiscard]] auto BuildDuctPaneSurfaceLayout(const DuctPaneSurfaceDesc& desc)
    -> Result<DuctPaneSurfaceLayout>;
[[nodiscard]] auto BuildDuctSplitterLayout(const DuctSplitterDesc& desc)
    -> Result<DuctSplitterLayout>;
[[nodiscard]] auto DrawDuctPaneSurface(dgui::DguiCanvas& canvas, const DuctPaneSurfaceDesc& desc)
    -> Result<DuctPaneSurfaceLayout>;

} // namespace duct::editor_widgets
