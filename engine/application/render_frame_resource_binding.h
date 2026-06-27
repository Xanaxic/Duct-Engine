#pragma once

#include "engine/application/render_path.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"

#include <cstdint>

namespace duct::app {

struct RenderFrameResourceBindingDesc {
    const char* ownerName = "Render path";
    const render::FrameToken* activeToken = nullptr;
    render::RenderFrameSerial activeSerial{};
    std::uint32_t expectedFramesInFlight = 0;
    RenderFrameResourceContext context{};
};

[[nodiscard]] auto ValidateRenderFrameResourceBinding(const RenderFrameResourceBindingDesc& desc)
    -> Result<void>;

} // namespace duct::app
