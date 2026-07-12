#pragma once

#include "engine/rendering/render_core/render_capabilities.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <array>
#include <cstdint>
#include <vector>

namespace duct::render {

enum class RenderOutputKind : std::uint8_t {
    Swapchain,
    ViewportTexture,
    Offscreen,
    Capture,
    XRViewArray,
};

enum class RenderViewportExtentPolicy : std::uint8_t {
    SameFrameLayoutResolved,
    OneFrameLatencyViewport,
    Fixed,
};

struct RenderExtent2D {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct RenderViewDesc {
    RenderViewportId viewportId;
    std::array<float, 16> view{};
    std::array<float, 16> projection{};
};

struct RenderViewArrayDesc {
    std::vector<RenderViewDesc> views;
    bool requiresMultiview = false;
};

struct RenderOutputDesc {
    RenderOutputId outputId;
    RenderSurfaceId surfaceId{};
    RenderOutputKind kind = RenderOutputKind::Swapchain;
    rhi::Format format = rhi::Format::Undefined;
    RenderExtent2D extent{};
    RenderViewportExtentPolicy extentPolicy = RenderViewportExtentPolicy::SameFrameLayoutResolved;
    RenderViewArrayDesc viewArray{};
};

struct RenderOutputSetDesc {
    std::vector<RenderOutputDesc> outputs;
};

[[nodiscard]] auto ValidateRenderOutput(const RenderOutputDesc& desc,
                                        const RenderCapabilityReport* capabilities) -> Result<void>;

[[nodiscard]] auto ValidateRenderOutputSet(const RenderOutputSetDesc& desc,
                                           const RenderCapabilityReport* capabilities)
    -> Result<void>;

} // namespace duct::render
