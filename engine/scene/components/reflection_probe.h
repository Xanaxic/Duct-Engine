#pragma once

#include "engine/core/math/geometry.h"
#include "engine/resource/resource_ref.h"
#include "engine/scene/components/transform.h"
#include "engine/serialization/reflection_macros.h"

namespace duct::resource {
class ReflectionProbeResource;
}

namespace duct::scene {

// Meter-valued capture offset in world axes. The entity transform determines the world box.
struct ReflectionProbe {
    math::float3 captureOffset{};
    std::int32_t priority = 0;
    float blendDistance = 0.5F;
    resource::Ref<resource::ReflectionProbeResource> reflection;

    DUCT_REFLECT()
};

enum class ReflectionProbeInvalidReason { None, BoxSize, CaptureOutside, InvalidValue };

struct ReflectionProbeVolume {
    math::float3 capturePosition{};
    math::AABB bounds{};
    ReflectionProbeInvalidReason invalid = ReflectionProbeInvalidReason::None;
};

// Column lengths define world-axis edge lengths, including inherited scale. Offset is never
// rotated or scaled. Invalid editing states are data, not runtime failures.
[[nodiscard]] auto ComputeReflectionProbeVolume(const ReflectionProbe& probe,
                                                const LocalToWorld& transform) noexcept
    -> ReflectionProbeVolume;

} // namespace duct::scene
