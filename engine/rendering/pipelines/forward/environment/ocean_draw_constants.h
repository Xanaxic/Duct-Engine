#pragma once
#include "engine/core/math/mat4.h"
#include <array>
namespace duct::render_pipeline_forward {
struct MacroConstants {
    math::float4 anchor, observer, settings;
};
struct DrawConstants {
    math::float4 optics, water, bubbles, whitecap, lighting, projection, absorption, shading,
        foamOptics;
    std::array<math::float4, 4> foamGrid;
    math::float4 skyIrradianceHeight, skySunAndMediumRange, background, capillary;
    MacroConstants macro;
    math::float4 foamTransport, interaction, ssr, ssrExtent, depthProjection;
    math::float4x4 view, inverseVp, vp;
    math::float4 transmittedDisk, viewMedium;
};
static_assert(sizeof(DrawConstants) == 624);

} // namespace duct::render_pipeline_forward
