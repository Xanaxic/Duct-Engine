#pragma once

#include "constants.h"
#include "vec3.h"

#include <algorithm>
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

[[nodiscard]] inline bool IntersectRayAABB(
    const Ray& ray, const AABB& aabb, float& tMin, float& tMax) {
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

} // namespace math
} // namespace duct
