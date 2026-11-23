#include "irradiance_probe_relocation.h"

#include "engine/core/math/packing.h"

#include <algorithm>
#include <limits>

namespace duct::render_assets {
auto RelocateIrradianceProbe(const IrradianceProbeStatistics& statistics, math::float3 spacing,
                             math::float3 offset, bool insideSolid) noexcept -> math::float3 {
    const float minFront = .25F * std::min({spacing.x, spacing.y, spacing.z});
    auto candidate = offset;
    const bool suspect = insideSolid || statistics.backfaceFraction >= kIrradianceBackfaceThreshold;
    if (suspect) {
        if (statistics.nearestBack > 0.0F &&
            statistics.nearestBack < std::numeric_limits<float>::max())
            candidate += statistics.backDirection * (statistics.nearestBack + .5F * minFront);
    } else if (statistics.nearestFront < minFront &&
               math::Dot(statistics.farthestFrontDirection, statistics.frontDirection) <= 0) {
        // Travel along a measured free ray, stopping before its first hit.
        const float step =
            std::min(minFront - statistics.nearestFront, .5F * statistics.farthestFront);
        candidate += statistics.farthestFrontDirection * step;
    }
    const auto quantize = [](float value) {
        return math::HalfBitsToFloat(math::FloatToHalfBits(value));
    };
    const math::float3 stored{quantize(candidate.x), quantize(candidate.y), quantize(candidate.z)};
    // Acceptance uses the actual storage precision, not three independent axis clamps.
    const math::float3 normalized{stored.x / spacing.x, stored.y / spacing.y, stored.z / spacing.z};
    return math::Length(normalized) < .45F ? candidate : offset;
}

} // namespace duct::render_assets
