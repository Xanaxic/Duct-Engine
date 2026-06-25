#pragma once

#include "labs/rendering_lab/rendering_lab_render_path.h"

namespace duct::rendering_lab {

[[nodiscard]] constexpr auto MakePbrMaterialSpheresDesc() noexcept -> RenderingLabScreenDesc {
    return RenderingLabScreenDesc{
        .screen = RenderingLabScreen::PbrMaterialSpheres,
        .name = "PBR Material Spheres",
        .scope = "Isolated screen foundation; no graduated PBR GPU pipeline yet",
        .clearColor = {0.075F, 0.055F, 0.05F, 1.0F},
    };
}

} // namespace duct::rendering_lab
