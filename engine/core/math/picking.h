#pragma once

#include "geometry.h"
#include "projection.h"
#include "vec3.h"

#include <algorithm>
#include <cmath>

namespace duct::math {

// Compute the closest points between two rays.
// Sets t1 and t2 such that ray1(t1) and ray2(t2) are the closest pair.
inline void ClosestPointRayRay(const Ray& ray1, const Ray& ray2, float& t1, float& t2) {
    const float3 d1 = ray1.direction;
    const float3 d2 = ray2.direction;
    const float3 offset = ray1.origin - ray2.origin;

    const float a = Dot(d1, d1);
    const float b = Dot(d1, d2);
    const float c = Dot(d2, d2);
    const float d_dot = Dot(d1, offset);
    const float e = Dot(d2, offset);

    float denominator = a * c - b * b;
    if (std::abs(denominator) <= kEpsilon) {
        t1 = 0.0F;
        t2 = e > c ? e / c : 0.0F;
        return;
    }

    t1 = (b * e - c * d_dot) / denominator;
    t2 = (a * e - b * d_dot) / denominator;
}

// Compute the closest points between two line segments.
// Clamps tA to [0,1] on segment (a0, a1), tB similarly for (b0, b1).
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: a0/a1/b0/b1 are segment endpoints; tA/tB are output parameters of different semantic roles (parametric positions on each segment)
inline void ClosestPointSegmentSegment(float3 a0, float3 a1, float3 b0, float3 b1, float& tA,
                                       float& tB) {
    const float3 dA = a1 - a0;
    const float3 dB = b1 - b0;
    const float3 offset = a0 - b0;

    const float a = Dot(dA, dA);
    const float b = Dot(dA, dB);
    const float c = Dot(dB, dB);
    const float d_dot = Dot(dA, offset);
    const float e = Dot(dB, offset);

    float denominator = a * c - b * b;

    // Default to segment endpoints if parallel/co-linear
    if (std::abs(denominator) <= kEpsilon) {
        tA = 0.0F;
        tB = e > c ? e / c : 0.0F;
        tA = std::max(0.0F, std::min(1.0F, tA));
        tB = std::max(0.0F, std::min(1.0F, tB));
        return;
    }

    // Unclamped closest points on infinite lines
    tA = (b * e - c * d_dot) / denominator;
    tB = (a * e - b * d_dot) / denominator;

    // Region-based clamping: check if tA is in [0,1]
    if (tA < 0.0F) {
        tA = 0.0F;
        tB = std::max(0.0F, std::min(1.0F, e / c));
    } else if (tA > 1.0F) {
        tA = 1.0F;
        tB = std::max(0.0F, std::min(1.0F, (e + b) / c));
    } else {
        tB = std::max(0.0F, std::min(1.0F, tB));
    }
}

// Ray-Plane intersection. Returns false if ray is parallel to plane.
[[nodiscard]] inline bool IntersectRayPlane(const Ray& ray, const Plane& plane, float& t) {
    float denom = Dot(ray.direction, plane.normal);
    if (std::abs(denom) <= kEpsilon) {
        return false;
    }
    t = -(SignedDistance(plane, ray.origin)) / denom;
    return t >= 0.0F;
}

// Ray-Disk intersection (disk: center + normal + radius). Returns hit distance t.
[[nodiscard]] inline bool IntersectRayDisk(const Ray& ray, float3 center, float3 normal,
                                           float radius, float& t) {
    float denom = Dot(ray.direction, normal);
    if (std::abs(denom) <= kEpsilon) {
        return false;
    }
    t = Dot(center - ray.origin, normal) / denom;
    if (t < 0.0F) {
        return false;
    }
    float3 hitPoint = ray.origin + ray.direction * t;
    return LengthSquared(hitPoint - center) <= radius * radius;
}

// Distance from a point to a ray.
[[nodiscard]] inline float DistancePointRay(float3 point, const Ray& ray) {
    float3 offset = point - ray.origin;
    float t = Dot(offset, ray.direction) / Dot(ray.direction, ray.direction);
    if (t <= 0.0F) {
        return Length(offset);
    }
    float3 projected = ray.origin + ray.direction * t;
    return Length(point - projected);
}

// Build a world-space picking ray from screen coordinates.
// Assumes Vulkan viewport: origin top-left, Y-down.
[[nodiscard]] inline Result<Ray> TryBuildPickingRay(float screenX, float screenY,
                                                    const float4x4& invViewProj,
                                                    float viewportWidth, float viewportHeight) {
    return TryUnprojectScreenToWorldRay(screenX, screenY, invViewProj, viewportWidth,
                                        viewportHeight);
}

[[nodiscard]] inline Ray BuildPickingRay(float screenX, float screenY, const float4x4& invViewProj,
                                         float viewportWidth, float viewportHeight) {
    return TryBuildPickingRay(screenX, screenY, invViewProj, viewportWidth, viewportHeight)
        .Unwrap();
}

} // namespace duct::math
