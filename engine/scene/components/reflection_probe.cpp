#include "reflection_probe.h"
#include "engine/core/math/epsilon.h"

#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "engine/scene/serialization/asset_reflection_bridge.h"

DUCT_ASSET_REF_REFLECT(duct::resource::ReflectionProbeResource)

DUCT_REFLECT_BEGIN_STABLE(duct::scene::ReflectionProbe, "duct::scene::ReflectionProbe")
DUCT_PROPERTY(captureOffset, "Capture Offset")
DUCT_PROPERTY(priority, "Priority")
DUCT_PROPERTY(blendDistance, "Blend Distance")
DUCT_PROPERTY(reflection, "Reflection")
DUCT_REFLECT_END()

namespace duct::scene {
auto ComputeReflectionProbeVolume(const ReflectionProbe& probe,
                                  const LocalToWorld& transform) noexcept -> ReflectionProbeVolume {
    const auto& m = transform.matrix.m;
    const math::float3 center{m[3][0], m[3][1], m[3][2]};
    const math::float3 edges{math::Length(math::float3{m[0][0], m[0][1], m[0][2]}),
                             math::Length(math::float3{m[1][0], m[1][1], m[1][2]}),
                             math::Length(math::float3{m[2][0], m[2][1], m[2][2]})};
    ReflectionProbeVolume volume{.capturePosition = center + probe.captureOffset,
                                 .bounds = {center - edges * .5F, center + edges * .5F}};
    if (!math::IsFinite(center) || !math::IsFinite(edges) ||
        !math::IsFinite(volume.capturePosition) || !math::IsFinite(volume.bounds.min) ||
        !math::IsFinite(volume.bounds.max) || !std::isfinite(probe.blendDistance) ||
        probe.blendDistance < 0) {
        volume.invalid = ReflectionProbeInvalidReason::InvalidValue;
    } else if (edges.x <= 0 || edges.y <= 0 || edges.z <= 0) {
        volume.invalid = ReflectionProbeInvalidReason::BoxSize;
    } else {
        const auto c = volume.capturePosition, lo = volume.bounds.min, hi = volume.bounds.max;
        if (c.x < lo.x || c.y < lo.y || c.z < lo.z || c.x > hi.x || c.y > hi.y || c.z > hi.z)
            volume.invalid = ReflectionProbeInvalidReason::CaptureOutside;
    }
    return volume;
}
} // namespace duct::scene
