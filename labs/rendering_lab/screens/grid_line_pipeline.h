#pragma once

#include "labs/rendering_lab/rendering_lab_render_path.h"

namespace duct::rendering_lab {

[[nodiscard]] constexpr auto MakeGridLinePipelineDesc() noexcept -> RenderingLabScreenDesc {
    return RenderingLabScreenDesc{
        .screen = RenderingLabScreen::GridLinePipeline,
        .name = "Grid Line Pipeline",
        .scope = "Isolated screen foundation; no graduated GPU line-list pipeline yet",
        .clearColor = {0.035F, 0.065F, 0.055F, 1.0F},
    };
}

} // namespace duct::rendering_lab
