#pragma once

#include "cube_radiance.h"
#include "engine/core/error/result.h"
#include "engine/core/math/vec2.h"
#include "engine/core/math/vec3.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"

#include <array>
#include <atomic>

namespace duct::render_assets {
struct IrradianceProbeStatistics {
    float backfaceFraction = 0, nearestFront = 0, nearestBack = 0;
    math::float3 frontDirection{}, backDirection{};
};
// Same movement rule for CPU reference capture and GPU-reduced distance statistics.
[[nodiscard]] auto RelocateIrradianceProbe(const IrradianceProbeStatistics& statistics,
                                           math::float3 spacing, math::float3 offset) noexcept
    -> math::float3;

// Signed-distance-only cube. The caller recaptures at the returned offset before the next step.
[[nodiscard]] auto RelocateIrradianceProbe(const CubeRadiance& cube, math::float3 spacing,
                                           math::float3 offset, const std::atomic_bool& cancelled)
    -> Result<math::float3>;

struct IrradianceProbeTile {
    std::array<std::uint16_t, resource::kIrradianceTileSize * resource::kIrradianceTileSize * 4>
        irradiance{};
    std::array<std::uint16_t,
               resource::kIrradianceGeometryTileWidth * resource::kIrradianceGeometryTileHeight * 2>
        geometry{};
    float backfaceFraction = 0;
    [[nodiscard]] auto IsValid() const noexcept -> bool { return backfaceFraction <= .25F; }
};

// Input alpha is signed radial meters, not opacity. Caller establishes finite positive Dmax.
[[nodiscard]] auto IrradianceDistanceMoments(float signedDistance, float maxDistance) noexcept
    -> math::float2;
// One cube in, one bounded tile result out; callable directly inside a shared jobs probe task.
// Irradiance integrates L*cos(theta) dOmega, matching environment_convolution (uniform L -> pi*L).
// Distance is projected with solid-angle-weighted bilinear splats, squaring BEFORE filtering.
// Sky visibility uses the unclamped sky sentinel, independent of captured radiance.
// Later rounds set includeGeometry=false and retain the first round's geometric data.
[[nodiscard]] auto ConvolveIrradianceProbe(const CubeRadiance& cube, float maxDistance,
                                           bool includeGeometry, const std::atomic_bool& cancelled)
    -> Result<IrradianceProbeTile>;
// Boundary sky samples need geometry and validity only; irradiance remains uncomputed.
[[nodiscard]] auto ConvolveSkyVisibility(const CubeRadiance& cube, float maxDistance,
                                         const std::atomic_bool& cancelled)
    -> Result<IrradianceProbeTile>;
} // namespace duct::render_assets
