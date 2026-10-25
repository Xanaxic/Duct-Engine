#pragma once

#include "engine/core/math/vec3.h"

namespace duct::render_assets {
struct IrradianceProbeStatistics {
    float backfaceFraction = 0, nearestFront = 0, nearestBack = 0;
    math::float3 frontDirection{}, backDirection{};
};
// GPU-reduced signed-distance statistics drive movement within the probe's own cell.
[[nodiscard]] auto RelocateIrradianceProbe(const IrradianceProbeStatistics& statistics,
                                           math::float3 spacing, math::float3 offset) noexcept
    -> math::float3;

} // namespace duct::render_assets
