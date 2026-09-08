#pragma once

#include "engine/application/render_path.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"

#include <cstdint>

namespace duct::app {

struct FrameResourceBindingDesc {
    const char* ownerName = "Render path";
    const render::FrameToken* activeToken = nullptr;
    std::uint32_t expectedFramesInFlight = 0;
    RenderFrameResourceContext context{};
};

[[nodiscard]] auto ValidateRenderFrameResourceBinding(const FrameResourceBindingDesc& desc)
    -> Result<void>;

} // namespace duct::app
