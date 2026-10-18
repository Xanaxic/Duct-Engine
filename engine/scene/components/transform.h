#pragma once

#include "engine/core/math/mat4.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec3.h"
#include "engine/serialization/reflection_macros.h"

namespace duct::scene {

struct Transform {
    duct::math::float3 position{};
    duct::math::Quat rotation = duct::math::Quat::Identity();
    duct::math::float3 scale{1.0F, 1.0F, 1.0F};

    DUCT_REFLECT()
};

struct LocalToWorld {
    duct::math::float4x4 matrix = duct::math::float4x4::Identity();
    // Composed separately from the matrix so scale and shear cannot change orientation.
    duct::math::Quat rotation = duct::math::Quat::Identity();
};

} // namespace duct::scene
