#pragma once

#include "constants.h"
#include "mat4.h"
#include "vec3.h"
#include "vec4.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace duct {
namespace math {

struct Ray {
    float3 origin{};
    float3 direction{0.0F, 0.0F, -1.0F};
};

struct AABB {
    float3 min{};
    float3 max{};
};

struct Sphere {
    float3 center{};
    float radius = 0.0F;
};

struct Plane {
    float3 normal{0.0F, 1.0F, 0.0F};
    float distance = 0.0F;
};

struct Frustum {
    Plane planes[6] = {};
};

[[nodiscard]] constexpr float SignedDistance(const Plane& plane, float3 point) {
    return Dot(plane.normal, point) + plane.distance;
}

[[nodiscard]] inline bool IntersectRayAABB(const Ray& ray, const AABB& aabb, float& tMin,
                                           float& tMax) {
    tMin = 0.0F;
    tMax = std::numeric_limits<float>::max();

    for (int axis = 0; axis < 3; ++axis) {
        const float origin = axis == 0 ? ray.origin.x : (axis == 1 ? ray.origin.y : ray.origin.z);
        const float direction =
            axis == 0 ? ray.direction.x : (axis == 1 ? ray.direction.y : ray.direction.z);
        const float minBound = axis == 0 ? aabb.min.x : (axis == 1 ? aabb.min.y : aabb.min.z);
        const float maxBound = axis == 0 ? aabb.max.x : (axis == 1 ? aabb.max.y : aabb.max.z);

        if (std::abs(direction) <= kEpsilon) {
            if (origin < minBound || origin > maxBound) {
                return false;
            }
            continue;
        }

        const float invDirection = 1.0F / direction;
        float axisT0 = (minBound - origin) * invDirection;
        float axisT1 = (maxBound - origin) * invDirection;
        if (axisT0 > axisT1) {
            std::swap(axisT0, axisT1);
        }

        tMin = std::max(tMin, axisT0);
        tMax = std::min(tMax, axisT1);
        if (tMin > tMax) {
            return false;
        }
    }

    return true;
}

[[nodiscard]] inline bool IntersectRaySphere(const Ray& ray, const Sphere& sphere, float& t) {
    const float3 offset = ray.origin - sphere.center;
    const float a = Dot(ray.direction, ray.direction);
    if (a <= kEpsilon) {
        return false;
    }

    const float b = Dot(offset, ray.direction);
    const float c = Dot(offset, offset) - sphere.radius * sphere.radius;

    const float discriminant = b * b - a * c;
    if (discriminant < 0.0F) {
        return false;
    }

    const float sqrtDiscriminant = std::sqrt(discriminant);
    const float invA = 1.0F / a;

    const float t0 = (-b - sqrtDiscriminant) * invA;
    const float t1 = (-b + sqrtDiscriminant) * invA;

    if (t1 < 0.0F) {
        return false;
    }

    t = t0 >= 0.0F ? t0 : t1;
    return true;
}

[[nodiscard]] inline bool IntersectSphereFrustum(const Sphere& sphere, const Frustum& frustum) {
    for (const Plane& plane : frustum.planes) {
        if (SignedDistance(plane, sphere.center) < -sphere.radius) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] inline bool IntersectAABBFrustum(const AABB& aabb, const Frustum& frustum) {
    for (const Plane& plane : frustum.planes) {
        const float3 positive{
            plane.normal.x >= 0.0F ? aabb.max.x : aabb.min.x,
            plane.normal.y >= 0.0F ? aabb.max.y : aabb.min.y,
            plane.normal.z >= 0.0F ? aabb.max.z : aabb.min.z,
        };

        if (SignedDistance(plane, positive) < 0.0F) {
            return false;
        }
    }

    return true;
}

// --- AABB Helper Functions ---

[[nodiscard]] constexpr float3 Center(const AABB& aabb) {
    return (aabb.min + aabb.max) * 0.5F;
}

[[nodiscard]] constexpr float3 Extents(const AABB& aabb) {
    return (aabb.max - aabb.min) * 0.5F;
}

[[nodiscard]] constexpr float SurfaceArea(const AABB& aabb) {
    float3 e = aabb.max - aabb.min;
    return 2.0F * (e.x * e.y + e.y * e.z + e.x * e.z);
}

[[nodiscard]] constexpr float Volume(const AABB& aabb) {
    float3 e = aabb.max - aabb.min;
    return e.x * e.y * e.z;
}

[[nodiscard]] constexpr AABB Union(const AABB& a, const AABB& b) {
    return AABB{
        float3{std::min(a.min.x, b.min.x), std::min(a.min.y, b.min.y), std::min(a.min.z, b.min.z)},
        float3{std::max(a.max.x, b.max.x), std::max(a.max.y, b.max.y), std::max(a.max.z, b.max.z)},
    };
}

[[nodiscard]] constexpr AABB Expand(const AABB& aabb, float3 amount) {
    return AABB{aabb.min - amount, aabb.max + amount};
}

[[nodiscard]] constexpr bool Contains(const AABB& aabb, float3 point) {
    return point.x >= aabb.min.x && point.x <= aabb.max.x && point.y >= aabb.min.y &&
           point.y <= aabb.max.y && point.z >= aabb.min.z && point.z <= aabb.max.z;
}

// Transform an AABB by a float4x4 (conservative — returns the AABB that encloses
// the 8 transformed corners).
[[nodiscard]] inline AABB TransformAABB(const float4x4& m, const AABB& aabb) {
    float3 corners[8] = {
        float3{aabb.min.x, aabb.min.y, aabb.min.z}, float3{aabb.min.x, aabb.min.y, aabb.max.z},
        float3{aabb.min.x, aabb.max.y, aabb.min.z}, float3{aabb.min.x, aabb.max.y, aabb.max.z},
        float3{aabb.max.x, aabb.min.y, aabb.min.z}, float3{aabb.max.x, aabb.min.y, aabb.max.z},
        float3{aabb.max.x, aabb.max.y, aabb.min.z}, float3{aabb.max.x, aabb.max.y, aabb.max.z},
    };

    float4 transformed0 = m * float4{corners[0].x, corners[0].y, corners[0].z, 1.0F};
    AABB result{float3{transformed0.x, transformed0.y, transformed0.z},
                float3{transformed0.x, transformed0.y, transformed0.z}};

    for (int i = 1; i < 8; ++i) {
        float4 tf = m * float4{corners[i].x, corners[i].y, corners[i].z, 1.0F};
        result.min.x = std::min(result.min.x, tf.x);
        result.min.y = std::min(result.min.y, tf.y);
        result.min.z = std::min(result.min.z, tf.z);
        result.max.x = std::max(result.max.x, tf.x);
        result.max.y = std::max(result.max.y, tf.y);
        result.max.z = std::max(result.max.z, tf.z);
    }
    return result;
}

[[nodiscard]] inline Sphere SphereFromAABB(const AABB& aabb) {
    float3 c = Center(aabb);
    float3 e = Extents(aabb);
    return Sphere{c, Length(e)};
}

[[nodiscard]] inline AABB AABBFromPoints(const float3* points, int count) {
    if (count <= 0) {
        return AABB{};
    }
    AABB result{points[0], points[0]};
    for (int i = 1; i < count; ++i) {
        result.min.x = std::min(result.min.x, points[i].x);
        result.min.y = std::min(result.min.y, points[i].y);
        result.min.z = std::min(result.min.z, points[i].z);
        result.max.x = std::max(result.max.x, points[i].x);
        result.max.y = std::max(result.max.y, points[i].y);
        result.max.z = std::max(result.max.z, points[i].z);
    }
    return result;
}

// --- Frustum Classification ---

enum class FrustumTest {
    Outside,
    Intersect,
    Inside,
};

[[nodiscard]] inline Plane NormalizePlane(const Plane& plane) {
    float len = Length(plane.normal);
    if (len <= kEpsilon) {
        return plane;
    }
    float invLen = 1.0F / len;
    return Plane{plane.normal * invLen, plane.distance * invLen};
}

[[nodiscard]] inline FrustumTest ClassifySphereFrustum(const Sphere& sphere,
                                                       const Frustum& frustum) {
    bool allInside = true;
    for (const Plane& plane : frustum.planes) {
        float dist = SignedDistance(plane, sphere.center);
        if (dist < -sphere.radius) {
            return FrustumTest::Outside;
        }
        if (dist < sphere.radius) {
            allInside = false;
        }
    }
    return allInside ? FrustumTest::Inside : FrustumTest::Intersect;
}

[[nodiscard]] inline FrustumTest ClassifyAABBFrustum(const AABB& aabb, const Frustum& frustum) {
    FrustumTest result = FrustumTest::Inside;
    for (const Plane& plane : frustum.planes) {
        // Select the most-positive corner for this plane's normal
        float3 positive{
            plane.normal.x >= 0.0F ? aabb.max.x : aabb.min.x,
            plane.normal.y >= 0.0F ? aabb.max.y : aabb.min.y,
            plane.normal.z >= 0.0F ? aabb.max.z : aabb.min.z,
        };
        float3 negative{
            plane.normal.x >= 0.0F ? aabb.min.x : aabb.max.x,
            plane.normal.y >= 0.0F ? aabb.min.y : aabb.max.y,
            plane.normal.z >= 0.0F ? aabb.min.z : aabb.max.z,
        };

        if (SignedDistance(plane, positive) < 0.0F) {
            return FrustumTest::Outside;
        }
        if (SignedDistance(plane, negative) < 0.0F) {
            result = FrustumTest::Intersect;
        }
    }
    return result;
}

// Build a frustum from a view-projection matrix (extracts 6 planes).
[[nodiscard]] inline Frustum BuildFrustumFromViewProjection(const float4x4& vp) {
    // Planes are extracted from the rows of the combined VP matrix.
    // Left:   row3 + row0
    // Right:  row3 - row0
    // Bottom: row3 + row1
    // Top:    row3 - row1
    // Near:   row2          (Vulkan/D3D depth [0,1])
    // Far:    row3 - row2
    Frustum f;

    // Left plane
    f.planes[0].normal = {vp.m[0][3] + vp.m[0][0], vp.m[1][3] + vp.m[1][0],
                          vp.m[2][3] + vp.m[2][0]};
    f.planes[0].distance = vp.m[3][3] + vp.m[3][0];

    // Right plane
    f.planes[1].normal = {vp.m[0][3] - vp.m[0][0], vp.m[1][3] - vp.m[1][0],
                          vp.m[2][3] - vp.m[2][0]};
    f.planes[1].distance = vp.m[3][3] - vp.m[3][0];

    // Bottom plane
    f.planes[2].normal = {vp.m[0][3] + vp.m[0][1], vp.m[1][3] + vp.m[1][1],
                          vp.m[2][3] + vp.m[2][1]};
    f.planes[2].distance = vp.m[3][3] + vp.m[3][1];

    // Top plane
    f.planes[3].normal = {vp.m[0][3] - vp.m[0][1], vp.m[1][3] - vp.m[1][1],
                          vp.m[2][3] - vp.m[2][1]};
    f.planes[3].distance = vp.m[3][3] - vp.m[3][1];

    // Near plane: z_clip >= 0, so the plane is row2 rather than row3 + row2.
    f.planes[4].normal = {vp.m[0][2], vp.m[1][2], vp.m[2][2]};
    f.planes[4].distance = vp.m[3][2];

    // Far plane
    f.planes[5].normal = {vp.m[0][3] - vp.m[0][2], vp.m[1][3] - vp.m[1][2],
                          vp.m[2][3] - vp.m[2][2]};
    f.planes[5].distance = vp.m[3][3] - vp.m[3][2];

    // Normalize all planes
    for (int i = 0; i < 6; ++i) {
        f.planes[i] = NormalizePlane(f.planes[i]);
    }

    return f;
}

} // namespace math
} // namespace duct
