#pragma once

#include "engine/core/math/vec3.h"

namespace duct::scene {

/// Linear velocity in world units per second. Pure data, consumed by
/// VelocityIntegrator in the fixed-timestep simulation domain. Not serialized
/// (no DUCT_REFLECT): authoritative runtime state only.
struct Velocity {
    duct::math::float3 linear;
};

} // namespace duct::scene
