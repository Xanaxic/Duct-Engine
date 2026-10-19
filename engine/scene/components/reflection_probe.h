#pragma once

#include "engine/core/math/vec3.h"
#include "engine/resource/resource_ref.h"
#include "engine/serialization/reflection_macros.h"

namespace duct::resource {
class ReflectionProbeResource;
}

namespace duct::scene {

// World-space meters. An unassigned reflection is a normal NotBaked probe.
struct ReflectionProbe {
    math::float3 capturePosition{};
    math::float3 boxMin{-1.0F, -1.0F, -1.0F};
    math::float3 boxMax{1.0F, 1.0F, 1.0F};
    std::int32_t priority = 0;
    float blendDistance = 0.5F;
    resource::Ref<resource::ReflectionProbeResource> reflection;

    DUCT_REFLECT()
};

} // namespace duct::scene
