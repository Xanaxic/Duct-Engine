#pragma once

#include "cube_radiance.h"
#include "engine/core/error/result.h"
#include "engine/core/math/vec2.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"

#include <array>
#include <atomic>

namespace duct::render_assets {
struct IrradianceProbeTile {
    std::array<std::uint16_t, resource::kIrradianceTileSize * resource::kIrradianceTileSize * 4>
        irradiance{};
    std::array<std::uint16_t,
               resource::kIrradianceDistanceTileSize * resource::kIrradianceDistanceTileSize * 2>
        distance{};
    float backfaceFraction = 0;
    [[nodiscard]] auto IsValid() const noexcept -> bool { return backfaceFraction <= .25F; }
};

// Input alpha is signed radial meters, not opacity. Caller establishes finite positive Dmax.
[[nodiscard]] auto IrradianceDistanceMoments(float signedDistance, float maxDistance) noexcept
    -> math::float2;
// One cube in, one bounded tile result out; callable directly inside a shared jobs probe task.
// Irradiance integrates L*cos(theta) dOmega, matching environment_convolution (uniform L -> pi*L).
// Distance is projected with solid-angle-weighted bilinear splats, squaring BEFORE filtering.
// Later rounds set includeDistance=false and retain the first round's distance atlas.
[[nodiscard]] auto ConvolveIrradianceProbe(const CubeRadiance& cube, float maxDistance,
                                           bool includeDistance, const std::atomic_bool& cancelled)
    -> Result<IrradianceProbeTile>;
} // namespace duct::render_assets
