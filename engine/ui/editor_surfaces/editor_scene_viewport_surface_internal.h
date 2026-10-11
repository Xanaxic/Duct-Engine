#pragma once

#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"

namespace duct::editor::scene_viewport::detail {

struct ViewControlsLayout {
    std::array<dgui::Rect, 4> controls{};
    std::array<dgui::Vec2, 4> textSizes{};
    std::size_t count = 0;
};

struct SurfaceGeometry {
    ChromeRects chromeRects{};
    std::array<ViewControlsLayout, 4> viewControls{};
};

// One preparation owns validation and text measurement for both drawing and pointer routing.
[[nodiscard]] auto PrepareSurface(const Layout& layout, const Model& model, const Fonts& fonts,
                                  ui_runtime::LayoutScale uiScale) -> Result<SurfaceGeometry>;
[[nodiscard]] auto DrawPreparedSurface(dgui::Canvas& canvas, const Desc& desc,
                                       const SurfaceGeometry& geometry) -> Result<DrawResult>;

} // namespace duct::editor::scene_viewport::detail
