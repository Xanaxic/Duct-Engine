#pragma once

#include "../error/result.h"
#include "geometry.h"

#include <cstdint>
#include <span>

namespace duct::math {

// Cull an array of AABBs against a frustum. Outputs a visibility mask: outMask[i] & 1 == visible.
// Scalar reference path — SIMD-accelerated version lives in simd_math.h.
[[nodiscard]] inline Result<void> TryCullAABBs(std::span<const AABB> aabbs, const Frustum& frustum,
                                               std::span<uint8_t> outMask) {
    if (outMask.size() < aabbs.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CullAABBs output mask is smaller than input bounds",
                                 duct::ErrorSubsystem::Core);
    }

    for (size_t i = 0; i < aabbs.size(); ++i) {
        // Fast reject: use the same plane-positive-point test as IntersectAABBFrustum
        bool visible = true;
        for (const Plane& plane : frustum.planes) {
            float3 positive{
                plane.normal.x >= 0.0F ? aabbs[i].max.x : aabbs[i].min.x,
                plane.normal.y >= 0.0F ? aabbs[i].max.y : aabbs[i].min.y,
                plane.normal.z >= 0.0F ? aabbs[i].max.z : aabbs[i].min.z,
            };
            if (SignedDistance(plane, positive) < 0.0F) {
                visible = false;
                break;
            }
        }
        outMask[i] = visible ? 1 : 0;
    }
    return Result<void>::Ok();
}

inline void CullAABBs(std::span<const AABB> aabbs, const Frustum& frustum,
                      std::span<uint8_t> outMask) {
    TryCullAABBs(aabbs, frustum, outMask).Unwrap();
}

// Cull an array of Spheres against a frustum. Outputs a visibility mask.
[[nodiscard]] inline Result<void> TryCullSpheres(std::span<const Sphere> spheres,
                                                 const Frustum& frustum,
                                                 std::span<uint8_t> outMask) {
    if (outMask.size() < spheres.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CullSpheres output mask is smaller than input bounds",
                                 duct::ErrorSubsystem::Core);
    }

    for (size_t i = 0; i < spheres.size(); ++i) {
        bool visible = true;
        for (const Plane& plane : frustum.planes) {
            if (SignedDistance(plane, spheres[i].center) < -spheres[i].radius) {
                visible = false;
                break;
            }
        }
        outMask[i] = visible ? 1 : 0;
    }
    return Result<void>::Ok();
}

inline void CullSpheres(std::span<const Sphere> spheres, const Frustum& frustum,
                        std::span<uint8_t> outMask) {
    TryCullSpheres(spheres, frustum, outMask).Unwrap();
}

} // namespace duct::math
