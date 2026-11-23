#pragma once

#include "engine/core/math/vec3.h"

namespace duct::render_assets {
inline constexpr float kIrradianceBackfaceThreshold = 0.5625F;

struct IrradianceProbeStatistics {
    // Farthest-front fields are produced for relocation; formal captures only need classification.
    float backfaceFraction = 0, nearestFront = 0, nearestBack = 0, farthestFront = 0;
    math::float3 frontDirection{}, backDirection{}, farthestFrontDirection{};
};
// GPU-reduced signed-distance statistics propose movement from the previously accepted offset
// (initially zero). Acceptance checks FP16 storage; the owner quantizes before recapturing.
[[nodiscard]] auto RelocateIrradianceProbe(const IrradianceProbeStatistics& statistics,
                                           math::float3 spacing, math::float3 offset,
                                           bool insideSolid) noexcept -> math::float3;

} // namespace duct::render_assets
