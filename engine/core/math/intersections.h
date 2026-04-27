#pragma once

#include "geometry.h"
#include "geometry_primitives.h"
#include "mat4.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>

namespace duct {
namespace math {

namespace detail {

inline void ConsiderForwardHit(float candidate, float& nearest, bool& found) {
    if (candidate >= 0.0F && (!found || candidate < nearest)) {
        nearest = candidate;
        found = true;
    }
}

[[nodiscard]] inline bool IntersectRayCylinderSide(const Ray& ray, const Cylinder& cylinder,
                                                   float& t) {
    const float3 axis = cylinder.topCenter - cylinder.bottomCenter;
    const float height = Length(axis);
    if (height <= kEpsilon || LengthSquared(ray.direction) <= kEpsilon) {
        return false;
    }

    const float3 unitAxis = axis / height;
    const float3 originOffset = ray.origin - cylinder.bottomCenter;
    const float directionOnAxis = Dot(ray.direction, unitAxis);
    const float originOnAxis = Dot(originOffset, unitAxis);
    const float3 directionPerpendicular = ray.direction - unitAxis * directionOnAxis;
    const float3 originPerpendicular = originOffset - unitAxis * originOnAxis;

    const float a = Dot(directionPerpendicular, directionPerpendicular);
    if (a <= kEpsilon) {
        return false;
    }

    const float b = 2.0F * Dot(directionPerpendicular, originPerpendicular);
    const float c =
        Dot(originPerpendicular, originPerpendicular) - cylinder.radius * cylinder.radius;
    const float discriminant = b * b - 4.0F * a * c;
    if (discriminant < 0.0F) {
        return false;
    }

    const float sqrtDiscriminant = std::sqrt(discriminant);
    float t0 = (-b - sqrtDiscriminant) / (2.0F * a);
    float t1 = (-b + sqrtDiscriminant) / (2.0F * a);
    if (t0 > t1) {
        std::swap(t0, t1);
    }

    bool found = false;
    float nearest = std::numeric_limits<float>::max();
    for (const float candidate : {t0, t1}) {
        if (candidate < 0.0F) {
            continue;
        }
        const float axisDistance = originOnAxis + candidate * directionOnAxis;
        if (axisDistance >= 0.0F && axisDistance <= height) {
            ConsiderForwardHit(candidate, nearest, found);
        }
    }

    if (!found) {
        return false;
    }

    t = nearest;
    return true;
}

} // namespace detail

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

// Ray vs Triangle — Moller-Trumbore algorithm.
[[nodiscard]] inline bool IntersectRayTriangle(const Ray& ray, const Triangle& tri, float& t,
                                               float& u, float& v) {
    float3 e1 = tri.v1 - tri.v0;
    float3 e2 = tri.v2 - tri.v0;
    float3 pvec = Cross(ray.direction, e2);
    float det = Dot(e1, pvec);

    if (std::abs(det) <= kEpsilon) {
        return false;
    }
    float invDet = 1.0F / det;

    float3 tvec = ray.origin - tri.v0;
    u = Dot(tvec, pvec) * invDet;
    if (u < 0.0F || u > 1.0F) {
        return false;
    }

    float3 qvec = Cross(tvec, e1);
    v = Dot(ray.direction, qvec) * invDet;
    if (v < 0.0F || u + v > 1.0F) {
        return false;
    }

    t = Dot(e2, qvec) * invDet;
    return t >= 0.0F;
}

[[nodiscard]] inline bool IntersectRayCapsule(const Ray& ray, const Capsule& capsule, float& t) {
    bool found = false;
    float nearest = std::numeric_limits<float>::max();

    float candidate = 0.0F;
    const Cylinder side{capsule.base, capsule.tip, capsule.radius};
    if (detail::IntersectRayCylinderSide(ray, side, candidate)) {
        detail::ConsiderForwardHit(candidate, nearest, found);
    }
    if (IntersectRaySphere(ray, Sphere{capsule.base, capsule.radius}, candidate)) {
        detail::ConsiderForwardHit(candidate, nearest, found);
    }
    if (IntersectRaySphere(ray, Sphere{capsule.tip, capsule.radius}, candidate)) {
        detail::ConsiderForwardHit(candidate, nearest, found);
    }

    if (!found) {
        return false;
    }

    t = nearest;
    return true;
}

[[nodiscard]] inline bool IntersectRayCylinder(const Ray& ray, const Cylinder& cyl, float& t) {
    const float3 axis = cyl.topCenter - cyl.bottomCenter;
    const float height = Length(axis);
    if (height <= kEpsilon || LengthSquared(ray.direction) <= kEpsilon) {
        return false;
    }

    bool found = false;
    float nearest = std::numeric_limits<float>::max();
    float candidate = 0.0F;

    if (detail::IntersectRayCylinderSide(ray, cyl, candidate)) {
        detail::ConsiderForwardHit(candidate, nearest, found);
    }

    const float3 unitAxis = axis / height;
    const float directionOnAxis = Dot(ray.direction, unitAxis);
    if (std::abs(directionOnAxis) > kEpsilon) {
        for (const float capDistance : {0.0F, height}) {
            candidate =
                (capDistance - Dot(ray.origin - cyl.bottomCenter, unitAxis)) / directionOnAxis;
            if (candidate < 0.0F) {
                continue;
            }

            const float3 capCenter = cyl.bottomCenter + unitAxis * capDistance;
            const float3 hitPoint = ray.origin + ray.direction * candidate;
            if (LengthSquared(hitPoint - capCenter) <= cyl.radius * cyl.radius) {
                detail::ConsiderForwardHit(candidate, nearest, found);
            }
        }
    }

    if (!found) {
        return false;
    }

    t = nearest;
    return true;
}

[[nodiscard]] inline bool IntersectRayCone(const Ray& ray, const Cone& cone, float& t) {
    const float3 unitDirection = Normalize(cone.direction);
    if (LengthSquared(unitDirection) <= kEpsilon || cone.height <= kEpsilon ||
        LengthSquared(ray.direction) <= kEpsilon) {
        return false;
    }

    const float cosAngle = std::cos(cone.angle);
    const float cosAngleSquared = cosAngle * cosAngle;
    const float3 originOffset = ray.origin - cone.apex;
    const float directionOnAxis = Dot(ray.direction, unitDirection);
    const float originOnAxis = Dot(originOffset, unitDirection);
    const float directionLengthSquared = Dot(ray.direction, ray.direction);
    const float originLengthSquared = Dot(originOffset, originOffset);
    const float originDirection = Dot(originOffset, ray.direction);

    const float a = directionOnAxis * directionOnAxis - directionLengthSquared * cosAngleSquared;
    const float bHalf = directionOnAxis * originOnAxis - originDirection * cosAngleSquared;
    const float c = originOnAxis * originOnAxis - originLengthSquared * cosAngleSquared;

    bool found = false;
    float nearest = std::numeric_limits<float>::max();

    auto considerConeSide = [&](float candidate) {
        if (candidate < 0.0F) {
            return;
        }
        const float3 hitPoint = ray.origin + ray.direction * candidate;
        const float axisDistance = Dot(hitPoint - cone.apex, unitDirection);
        if (axisDistance >= 0.0F && axisDistance <= cone.height) {
            detail::ConsiderForwardHit(candidate, nearest, found);
        }
    };

    float discriminant = bHalf * bHalf - a * c;
    if (discriminant >= -kEpsilon) {
        if (discriminant < 0.0F) {
            discriminant = 0.0F;
        }

        if (std::abs(a) <= kEpsilon) {
            if (std::abs(bHalf) > kEpsilon) {
                considerConeSide(-c / (2.0F * bHalf));
            }
        } else {
            const float sqrtDiscriminant = std::sqrt(discriminant);
            const float invA = 1.0F / a;
            considerConeSide((-bHalf - sqrtDiscriminant) * invA);
            considerConeSide((-bHalf + sqrtDiscriminant) * invA);
        }
    }

    const float capRadius = cone.height * std::tan(cone.angle);
    if (std::abs(directionOnAxis) > kEpsilon) {
        const float capHit = (cone.height - originOnAxis) / directionOnAxis;
        if (capHit >= 0.0F) {
            const float3 capCenter = cone.apex + unitDirection * cone.height;
            const float3 hitPoint = ray.origin + ray.direction * capHit;
            if (LengthSquared(hitPoint - capCenter) <= capRadius * capRadius) {
                detail::ConsiderForwardHit(capHit, nearest, found);
            }
        }
    }

    if (!found) {
        return false;
    }

    t = nearest;
    return true;
}

[[nodiscard]] inline bool IntersectSphereAABB(const Sphere& sphere, const AABB& aabb) {
    float3 closest{};
    closest.x = std::max(aabb.min.x, std::min(sphere.center.x, aabb.max.x));
    closest.y = std::max(aabb.min.y, std::min(sphere.center.y, aabb.max.y));
    closest.z = std::max(aabb.min.z, std::min(sphere.center.z, aabb.max.z));
    return LengthSquared(sphere.center - closest) <= sphere.radius * sphere.radius;
}

[[nodiscard]] inline bool IntersectSphereOBB(const Sphere& sphere, const OBB& obb) {
    float3 closest = obb.ClosestPoint(sphere.center);
    return LengthSquared(sphere.center - closest) <= sphere.radius * sphere.radius;
}

[[nodiscard]] inline bool IntersectSweptAABB(const AABB& a, const float3& velA, const AABB& b,
                                             const float3& velB, float& tFirst, float& tLast) {
    float3 relVel = velA - velB;

    tFirst = 0.0F;
    tLast = 1.0F;

    for (int axis = 0; axis < 3; ++axis) {
        float aMin = axis == 0 ? a.min.x : (axis == 1 ? a.min.y : a.min.z);
        float aMax = axis == 0 ? a.max.x : (axis == 1 ? a.max.y : a.max.z);
        float bMin = axis == 0 ? b.min.x : (axis == 1 ? b.min.y : b.min.z);
        float bMax = axis == 0 ? b.max.x : (axis == 1 ? b.max.y : b.max.z);
        float relV = axis == 0 ? relVel.x : (axis == 1 ? relVel.y : relVel.z);

        if (std::abs(relV) <= kEpsilon) {
            if (aMax < bMin || aMin > bMax) {
                return false;
            }
            continue;
        }

        float invV = 1.0F / relV;
        float t0 = (bMin - aMax) * invV;
        float t1 = (bMax - aMin) * invV;
        if (t0 > t1) {
            std::swap(t0, t1);
        }

        if (t0 > tFirst) {
            tFirst = t0;
        }
        if (t1 < tLast) {
            tLast = t1;
        }

        if (tFirst > tLast) {
            return false;
        }
    }

    return true;
}

[[nodiscard]] inline Frustum ExtractFrustumPlanes(const float4x4& viewProj) {
    return BuildFrustumFromViewProjection(viewProj);
}

} // namespace math
} // namespace duct
