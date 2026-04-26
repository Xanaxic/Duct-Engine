#pragma once

#include "geometry.h"
#include "geometry_primitives.h"
#include "mat4.h"

#include <cmath>
#include <limits>

namespace duct {
namespace math {

// Ray vs Triangle — Möller-Trumbore algorithm
[[nodiscard]] inline bool IntersectRayTriangle(
    const Ray& ray, const Triangle& tri, float& t, float& u, float& v) {
    float3 e1 = tri.v1 - tri.v0;
    float3 e2 = tri.v2 - tri.v0;
    float3 pvec = Cross(ray.direction, e2);
    float det = Dot(e1, pvec);

    if (std::abs(det) <= kEpsilon) return false;
    float invDet = 1.0F / det;

    float3 tvec = ray.origin - tri.v0;
    u = Dot(tvec, pvec) * invDet;
    if (u < 0.0F || u > 1.0F) return false;

    float3 qvec = Cross(tvec, e1);
    v = Dot(ray.direction, qvec) * invDet;
    if (v < 0.0F || u + v > 1.0F) return false;

    t = Dot(e2, qvec) * invDet;
    return t >= 0.0F;
}

// Ray vs Capsule
[[nodiscard]] inline bool IntersectRayCapsule(
    const Ray& ray, const Capsule& capsule, float& t) {
    float3 ab = capsule.tip - capsule.base;
    float3 ao = ray.origin - capsule.base;
    float a = Dot(ab, ab);
    float b = Dot(ray.direction, ab);
    float c = Dot(ab, ao);
    float d = Dot(ray.direction, ao);
    float e = Dot(ao, ao);

    float f = a - b * b;
    float g = a * d - b * c;
    float h = a * e - c * c - capsule.radius * capsule.radius * a;

    float discriminant = g * g - f * h;
    if (discriminant < 0.0F) return false;

    float sqrtDisc = std::sqrt(discriminant);
    float t0 = (-g - sqrtDisc) / f;
    float t1 = (-g + sqrtDisc) / f;
    if (t0 > t1) std::swap(t0, t1);

    if (t1 < 0.0F) return false;
    t = t0 >= 0.0F ? t0 : t1;
    return true;
}

// Ray vs Cylinder (infinite, then clipped)
[[nodiscard]] inline bool IntersectRayCylinder(
    const Ray& ray, const Cylinder& cyl, float& t) {
    float3 axis = cyl.topCenter - cyl.bottomCenter;
    float height = Length(axis);
    float3 axisNorm = axis / height;

    float3 dPerp = ray.direction - axisNorm * Dot(ray.direction, axisNorm);
    float3 oPerp = (ray.origin - cyl.bottomCenter)
        - axisNorm * Dot(ray.origin - cyl.bottomCenter, axisNorm);

    float a = Dot(dPerp, dPerp);
    float bS = 2.0F * Dot(dPerp, oPerp);
    float c = Dot(oPerp, oPerp) - cyl.radius * cyl.radius;

    if (a <= kEpsilon) return false;

    float disc = bS * bS - 4.0F * a * c;
    if (disc < 0.0F) return false;

    float sqrtDisc = std::sqrt(disc);
    float t0 = (-bS - sqrtDisc) / (2.0F * a);
    float t1 = (-bS + sqrtDisc) / (2.0F * a);
    if (t0 > t1) std::swap(t0, t1);

    // Check height bounds for both candidates
    for (int i = 0; i < 2; ++i) {
        float tc = (i == 0) ? t0 : t1;
        if (tc < 0.0F) continue;
        float3 pt = ray.origin + ray.direction * tc;
        float proj = Dot(pt - cyl.bottomCenter, axisNorm);
        if (proj >= 0.0F && proj <= height) {
            t = tc;
            return true;
        }
    }
    return false;
}

// Ray vs Cone
[[nodiscard]] inline bool IntersectRayCone(
    const Ray& ray, const Cone& cone, float& t) {
    float3 dirNorm = Normalize(cone.direction);
    float cosAngle = std::cos(cone.angle);
    float cosAngle2 = cosAngle * cosAngle;

    float3 v = ray.origin - cone.apex;
    float dv = Dot(ray.direction, dirNorm);
    float cv = Dot(v, dirNorm);
    float dd = Dot(ray.direction, ray.direction);
    float vv = Dot(v, v);
    float vd = Dot(v, ray.direction);

    float a = dv * dv - dd * cosAngle2;
    float bHalf = dv * cv - vd * cosAngle2;
    float c = cv * cv - vv * cosAngle2;

    float disc = bHalf * bHalf - a * c;
    if (disc < -kEpsilon) return false;
    if (disc < 0.0F) disc = 0.0F;

    float sqrtDisc = std::sqrt(disc);
    float t0 = 0.0F;
    float t1 = 0.0F;

    if (std::abs(a) <= kEpsilon) {
        // Linear case: 2*bHalf*t + c = 0
        if (std::abs(bHalf) <= kEpsilon) return false;
        t0 = -c / (2.0F * bHalf);
        t1 = t0;
    } else {
        float invA = 1.0F / a;
        t0 = (-bHalf - sqrtDisc) * invA;
        t1 = (-bHalf + sqrtDisc) * invA;
    }
    if (t0 > t1) std::swap(t0, t1);

    if (t1 < 0.0F) return false;
    t = t0 >= 0.0F ? t0 : t1;

    // Height check
    float3 pt = ray.origin + ray.direction * t;
    float proj = Dot(pt - cone.apex, dirNorm);
    if (proj < 0.0F || proj > cone.height) return false;

    return true;
}

// Sphere vs AABB
[[nodiscard]] inline bool IntersectSphereAABB(const Sphere& sphere, const AABB& aabb) {
    float3 closest{};
    closest.x = std::max(aabb.min.x, std::min(sphere.center.x, aabb.max.x));
    closest.y = std::max(aabb.min.y, std::min(sphere.center.y, aabb.max.y));
    closest.z = std::max(aabb.min.z, std::min(sphere.center.z, aabb.max.z));
    return LengthSquared(sphere.center - closest) <= sphere.radius * sphere.radius;
}

// Sphere vs OBB
[[nodiscard]] inline bool IntersectSphereOBB(const Sphere& sphere, const OBB& obb) {
    float3 closest = obb.ClosestPoint(sphere.center);
    return LengthSquared(sphere.center - closest) <= sphere.radius * sphere.radius;
}

// Swept AABB (Continuous Collision Detection)
[[nodiscard]] inline bool IntersectSweptAABB(
    const AABB& a, const float3& velA,
    const AABB& b, const float3& velB,
    float& tFirst, float& tLast) {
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
            if (aMax < bMin || aMin > bMax) return false;
            continue;
        }

        float invV = 1.0F / relV;
        float t0 = (bMin - aMax) * invV;
        float t1 = (bMax - aMin) * invV;
        if (t0 > t1) std::swap(t0, t1);

        if (t0 > tFirst) tFirst = t0;
        if (t1 < tLast) tLast = t1;

        if (tFirst > tLast) return false;
    }

    return true;
}

// Extract frustum planes from view-projection matrix
[[nodiscard]] inline Frustum ExtractFrustumPlanes(const float4x4& viewProj) {
    Frustum f{};

    // Left plane: row3 + row0
    f.planes[0].normal.x = viewProj.m[0][3] + viewProj.m[0][0];
    f.planes[0].normal.y = viewProj.m[1][3] + viewProj.m[1][0];
    f.planes[0].normal.z = viewProj.m[2][3] + viewProj.m[2][0];
    f.planes[0].distance = viewProj.m[3][3] + viewProj.m[3][0];

    // Right plane: row3 - row0
    f.planes[1].normal.x = viewProj.m[0][3] - viewProj.m[0][0];
    f.planes[1].normal.y = viewProj.m[1][3] - viewProj.m[1][0];
    f.planes[1].normal.z = viewProj.m[2][3] - viewProj.m[2][0];
    f.planes[1].distance = viewProj.m[3][3] - viewProj.m[3][0];

    // Bottom plane: row3 + row1
    f.planes[2].normal.x = viewProj.m[0][3] + viewProj.m[0][1];
    f.planes[2].normal.y = viewProj.m[1][3] + viewProj.m[1][1];
    f.planes[2].normal.z = viewProj.m[2][3] + viewProj.m[2][1];
    f.planes[2].distance = viewProj.m[3][3] + viewProj.m[3][1];

    // Top plane: row3 - row1
    f.planes[3].normal.x = viewProj.m[0][3] - viewProj.m[0][1];
    f.planes[3].normal.y = viewProj.m[1][3] - viewProj.m[1][1];
    f.planes[3].normal.z = viewProj.m[2][3] - viewProj.m[2][1];
    f.planes[3].distance = viewProj.m[3][3] - viewProj.m[3][1];

    // Near plane
    f.planes[4].normal.x = viewProj.m[0][3] + viewProj.m[0][2];
    f.planes[4].normal.y = viewProj.m[1][3] + viewProj.m[1][2];
    f.planes[4].normal.z = viewProj.m[2][3] + viewProj.m[2][2];
    f.planes[4].distance = viewProj.m[3][3] + viewProj.m[3][2];

    // Far plane
    f.planes[5].normal.x = viewProj.m[0][3] - viewProj.m[0][2];
    f.planes[5].normal.y = viewProj.m[1][3] - viewProj.m[1][2];
    f.planes[5].normal.z = viewProj.m[2][3] - viewProj.m[2][2];
    f.planes[5].distance = viewProj.m[3][3] - viewProj.m[3][2];

    // Normalize each plane
    for (int i = 0; i < 6; ++i) {
        float len = Length(f.planes[i].normal);
        if (len > kEpsilon) {
            float invLen = 1.0F / len;
            f.planes[i].normal = f.planes[i].normal * invLen;
            f.planes[i].distance *= invLen;
        }
    }

    return f;
}

} // namespace math
} // namespace duct
