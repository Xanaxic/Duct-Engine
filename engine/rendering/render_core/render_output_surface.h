#pragma once

#include "engine/rendering/render_core/render_capabilities.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <array>
#include <cstdint>
#include <vector>

namespace duct::render {

enum class OutputKind : std::uint8_t {
    Swapchain,
    ViewportTexture,
    Offscreen,
    Capture,
    XRViewArray,
};

enum class ViewportExtentPolicy : std::uint8_t {
    SameFrameLayoutResolved,
    OneFrameLatencyViewport,
    Fixed,
};

enum class MaterialTextureViewRole : std::uint8_t {
    None,
    MaterialPreview,
    MainView,
    FrozenCapture
};

struct Extent2D {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct ViewDesc {
    ViewportId viewportId;
    std::array<float, 16> view{};
    std::array<float, 16> projection{};
};

struct ViewArrayDesc {
    std::vector<ViewDesc> views;
    bool requiresMultiview = false;
};

struct OutputDesc {
    OutputId outputId;
    SurfaceId surfaceId{};
    OutputKind kind = OutputKind::Swapchain;
    rhi::Format format = rhi::Format::Undefined;
    Extent2D extent{};
    ViewportExtentPolicy extentPolicy = ViewportExtentPolicy::SameFrameLayoutResolved;
    ViewArrayDesc viewArray{};
};

struct OutputSetDesc {
    std::vector<OutputDesc> outputs;
};

[[nodiscard]] auto ValidateOutput(const OutputDesc& desc, const CapabilityReport* capabilities)
    -> Result<void>;

[[nodiscard]] auto ValidateOutputSet(const OutputSetDesc& desc,
                                     const CapabilityReport* capabilities) -> Result<void>;

} // namespace duct::render
