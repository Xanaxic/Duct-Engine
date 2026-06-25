#pragma once

#include "labs/rendering_lab/rendering_lab_render_path.h"

namespace duct::rendering_lab {

[[nodiscard]] constexpr auto MakeClearScreenDesc() noexcept -> RenderingLabScreenDesc {
    return RenderingLabScreenDesc{
        .screen = RenderingLabScreen::ClearScreen,
        .name = "Clear Screen",
        .scope = "Swapchain clear and present baseline",
        .clearColor = {0.04F, 0.055F, 0.07F, 1.0F},
    };
}

} // namespace duct::rendering_lab
