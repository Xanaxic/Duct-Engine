#pragma once

#include "engine/core/math/vec3.h"
#include "engine/serialization/reflection_macros.h"

namespace duct::scene {

struct DirectionalLight {
    duct::math::float3 directionTowardLight{0.0F, 1.0F, 0.0F};
    duct::math::float3 color{1.0F, 1.0F, 1.0F};
    float intensity = 1.0F;
    float ambientStrength = 0.03F;
    float shadowDepthBias = 1.0F;
    float shadowNormalOffset = 1.0F;
    bool castsShadow = false;

    DUCT_REFLECT()
};

} // namespace duct::scene
