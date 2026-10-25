#include "irradiance_probe_relocation.h"

#include <algorithm>

namespace duct::render_assets {
auto RelocateIrradianceProbe(const IrradianceProbeStatistics& statistics, math::float3 spacing,
                             math::float3 offset) noexcept -> math::float3 {
    const float minFront = .25F * std::min({spacing.x, spacing.y, spacing.z});
    if (statistics.backfaceFraction > .25F)
        offset += statistics.backDirection * (statistics.nearestBack + .5F * minFront);
    else if (statistics.nearestFront < minFront)
        offset -= statistics.frontDirection * (minFront - statistics.nearestFront);
    offset.x = std::clamp(offset.x, -.45F * spacing.x, .45F * spacing.x);
    offset.y = std::clamp(offset.y, -.45F * spacing.y, .45F * spacing.y);
    offset.z = std::clamp(offset.z, -.45F * spacing.z, .45F * spacing.z);
    return offset;
}

} // namespace duct::render_assets
