#pragma once

#include "engine/core/math/geometry.h"
#include "engine/core/math/vec2.h"

#include <cstdint>
#include <vector>

namespace duct::render_pipeline_forward {

inline constexpr unsigned kOceanPatchCells = 16;

struct OceanPatchInstance {
    math::float2 originXZ{};
    float patchSize{};
    std::uint32_t lodLevel{};
    std::uint32_t coarseEdges{}; // X-, X+, Z-, Z+
};
static_assert(sizeof(OceanPatchInstance) == 20);

[[nodiscard]] auto BuildOceanPatches(math::float3 camera, const math::Frustum& frustum,
                                     float extent, float seaLevel, float waveHeight,
                                     float lodFactor = 8.0F, float altitudeBlend = 1.0F)
    -> std::vector<OceanPatchInstance>;

} // namespace duct::render_pipeline_forward
