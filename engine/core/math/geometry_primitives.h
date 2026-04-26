#pragma once

#include "vec3.h"

#include <algorithm>
#include <cmath>

namespace duct {
namespace math {

// === New Primitives ===

struct OBB {
    float3 center{};
    float3 extents{1.0F, 1.0F, 1.0F};
    float3 axes[3] = {{1,0,0}, {0,1,0}, {0,0,1}};

    [[nodiscard]] float3 ClosestPoint(float3 p) const {
        float3 d = p - center;
        float3 closest = center;
        for (int i = 0; i < 3; ++i) {
            const float3& axis = axes[i];
            float ext = (i == 0) ? extents.x : ((i == 1) ? extents.y : extents.z);
            float dist = Dot(d, axis);
            if (dist > ext) dist = ext;
            else if (dist < -ext) dist = -ext;
            closest = closest + axis * dist;
        }
        return closest;
    }
};

struct Capsule {
    float3 base{0.0F, -1.0F, 0.0F};
    float3 tip{0.0F, 1.0F, 0.0F};
    float radius = 0.5F;

    [[nodiscard]] float3 ClosestPoint(float3 p) const {
        float3 ab = tip - base;
        float t = Dot(p - base, ab) / Dot(ab, ab);
        if (t < 0.0F) t = 0.0F;
        else if (t > 1.0F) t = 1.0F;
        float3 segmentPoint = base + ab * t;
        float3 dir = p - segmentPoint;
        float len = Length(dir);
        if (len <= kEpsilon) return segmentPoint;
        return segmentPoint + dir * (radius / len);
    }
};

struct Cylinder {
    float3 bottomCenter{0.0F, -1.0F, 0.0F};
    float3 topCenter{0.0F, 1.0F, 0.0F};
    float radius = 0.5F;

    [[nodiscard]] float3 ClosestPoint(float3 p) const {
        float3 axis = topCenter - bottomCenter;
        float height = Length(axis);
        float3 axisNorm = axis / height;
        float t = Dot(p - bottomCenter, axisNorm);
        if (t < 0.0F) t = 0.0F;
        else if (t > height) t = height;
        float3 axisPoint = bottomCenter + axisNorm * t;
        float3 radial = p - axisPoint;
        float radialLen = Length(radial);
        if (radialLen <= radius) return p;
        return axisPoint + radial * (radius / radialLen);
    }
};

struct Cone {
    float3 apex{0.0F, 1.0F, 0.0F};
    float3 direction{0.0F, -1.0F, 0.0F};
    float angle = duct::math::kPi / 8.0F; // half-angle in radians
    float height = 2.0F;

    [[nodiscard]] float3 ClosestPoint(float3 p) const {
        float3 dirNorm = Normalize(direction);
        float3 toPoint = p - apex;
        float t = Dot(toPoint, dirNorm); // projection along axis
        if (t <= 0.0F) return apex; // behind apex
        if (t >= height) {
            // On bottom cap plane
            float3 capCenter = apex + dirNorm * height;
            float capRadius = height * std::tan(angle);
            float3 radial = p - capCenter;
            float radialLen = Length(radial);
            if (radialLen <= capRadius) return p;
            return capCenter + radial * (capRadius / radialLen);
        }
        // On the cone surface
        float coneRadius = t * std::tan(angle);
        float3 axisPoint = apex + dirNorm * t;
        float3 radial = p - axisPoint;
        float radialLen = Length(radial);
        if (radialLen <= coneRadius) return p;
        return axisPoint + radial * (coneRadius / radialLen);
    }
};

struct Triangle {
    float3 v0{};
    float3 v1{1.0F, 0.0F, 0.0F};
    float3 v2{0.0F, 1.0F, 0.0F};

    [[nodiscard]] float3 Normal() const {
        return Normalize(Cross(v1 - v0, v2 - v0));
    }

    [[nodiscard]] float Area() const {
        return Length(Cross(v1 - v0, v2 - v0)) * 0.5F;
    }

    [[nodiscard]] float3 Barycentric(float3 p) const {
        float3 v0v1 = v1 - v0;
        float3 v0v2 = v2 - v0;
        float3 v0p = p - v0;
        float d00 = Dot(v0v1, v0v1);
        float d01 = Dot(v0v1, v0v2);
        float d11 = Dot(v0v2, v0v2);
        float d20 = Dot(v0p, v0v1);
        float d21 = Dot(v0p, v0v2);
        float invDenom = 1.0F / (d00 * d11 - d01 * d01);
        float v = (d11 * d20 - d01 * d21) * invDenom;
        float w = (d00 * d21 - d01 * d20) * invDenom;
        float u = 1.0F - v - w;
        return {u, v, w};
    }

    [[nodiscard]] float3 ClosestPoint(float3 p) const {
        float3 v0v1 = v1 - v0;
        float3 v0v2 = v2 - v0;
        float3 v0p = p - v0;
        float d00 = Dot(v0v1, v0v1);
        float d01 = Dot(v0v1, v0v2);
        float d11 = Dot(v0v2, v0v2);
        float d20 = Dot(v0p, v0v1);
        float d21 = Dot(v0p, v0v2);
        float invDenom = 1.0F / (d00 * d11 - d01 * d01);
        float v = (d11 * d20 - d01 * d21) * invDenom;
        float w = (d00 * d21 - d01 * d20) * invDenom;
        float u = 1.0F - v - w;

        if (u >= 0.0F && v >= 0.0F && w >= 0.0F) {
            return p; // inside triangle
        }

        // Closest point is on an edge or vertex
        // Check edges
        auto closestOnSegment = [](float3 a, float3 b, float3 p) -> float3 {
            float3 ab = b - a;
            float t = Dot(p - a, ab) / Dot(ab, ab);
            if (t < 0.0F) t = 0.0F;
            else if (t > 1.0F) t = 1.0F;
            return a + ab * t;
        };

        float3 c0 = closestOnSegment(v0, v1, p);
        float3 c1 = closestOnSegment(v1, v2, p);
        float3 c2 = closestOnSegment(v2, v0, p);

        float d0 = LengthSquared(p - c0);
        float d1 = LengthSquared(p - c1);
        float d2 = LengthSquared(p - c2);

        if (d0 <= d1 && d0 <= d2) return c0;
        if (d1 <= d2) return c1;
        return c2;
    }
};

} // namespace math
} // namespace duct
