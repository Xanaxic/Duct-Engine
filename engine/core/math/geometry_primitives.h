#pragma once

#include "constants.h"
#include "geometry.h"
#include "math_utils.h"
#include "vec3.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace duct::math {

namespace detail {

[[nodiscard]] constexpr float ClampScalar(float value, float minValue, float maxValue) {
    return value < minValue ? minValue : (value > maxValue ? maxValue : value);
}

[[nodiscard]] inline float3 ClosestPointOnSegment(float3 start, float3 end, float3 point) {
    const float3 segment = end - start;
    const float segmentLengthSquared = LengthSquared(segment);
    if (segmentLengthSquared <= kEpsilon) {
        return start;
    }

    const float t = ClampScalar(Dot(point - start, segment) / segmentLengthSquared, 0.0F, 1.0F);
    return start + segment * t;
}

// Work in the cone's axial/radial cross-section, then lift the result back to 3D.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: (startAxis, startRadius, endAxis,
// endRadius, pointAxis, pointRadius) are positional pairs; swapping axis/radius within a pair would
// be a semantic error, not a type error
inline void ClosestPointOnSegment2D(float startAxis, float startRadius, float endAxis,
                                    float endRadius, float pointAxis, float pointRadius,
                                    float& resultAxis, float& resultRadius) {
    const float segmentAxis = endAxis - startAxis;
    const float segmentRadius = endRadius - startRadius;
    const float segmentLengthSquared = segmentAxis * segmentAxis + segmentRadius * segmentRadius;

    if (segmentLengthSquared <= kEpsilon) {
        resultAxis = startAxis;
        resultRadius = startRadius;
        return;
    }

    const float t = ClampScalar(
        ((pointAxis - startAxis) * segmentAxis + (pointRadius - startRadius) * segmentRadius) /
            segmentLengthSquared,
        0.0F, 1.0F);
    resultAxis = startAxis + segmentAxis * t;
    resultRadius = startRadius + segmentRadius * t;
}

} // namespace detail

struct OBB {
    float3 center{};
    float3 extents{1.0F, 1.0F, 1.0F};
    float3 axes[3] = {{1.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 1.0F}};

    [[nodiscard]] static OBB FromAABB(const AABB& aabb) {
        OBB obb;
        obb.center = (aabb.min + aabb.max) * 0.5F;
        obb.extents = (aabb.max - aabb.min) * 0.5F;
        obb.axes[0] = {1.0F, 0.0F, 0.0F};
        obb.axes[1] = {0.0F, 1.0F, 0.0F};
        obb.axes[2] = {0.0F, 0.0F, 1.0F};
        return obb;
    }

    [[nodiscard]] float3 ClosestPoint(float3 point) const {
        const float3 offset = point - center;
        float3 closest = center;
        for (int axisIndex = 0; axisIndex < 3; ++axisIndex) {
            const float3 unitAxis = Normalize(axes[axisIndex]);
            const float extent =
                axisIndex == 0 ? extents.x : (axisIndex == 1 ? extents.y : extents.z);
            const float distance = detail::ClampScalar(Dot(offset, unitAxis), -extent, extent);
            closest = closest + unitAxis * distance;
        }
        return closest;
    }
};

struct Capsule {
    float3 base{0.0F, -1.0F, 0.0F};
    float3 tip{0.0F, 1.0F, 0.0F};
    float radius = 0.5F;

    [[nodiscard]] float3 ClosestPoint(float3 point) const {
        const float3 segmentPoint = detail::ClosestPointOnSegment(base, tip, point);
        const float3 offset = point - segmentPoint;
        const float distanceSquared = LengthSquared(offset);
        const float radiusSquared = radius * radius;

        if (distanceSquared <= radiusSquared) {
            return point;
        }
        if (distanceSquared <= kEpsilon) {
            return segmentPoint;
        }

        return segmentPoint + offset * (radius / Sqrt(distanceSquared));
    }
};

struct Cylinder {
    float3 bottomCenter{0.0F, -1.0F, 0.0F};
    float3 topCenter{0.0F, 1.0F, 0.0F};
    float radius = 0.5F;

    [[nodiscard]] float3 ClosestPoint(float3 point) const {
        const float3 axis = topCenter - bottomCenter;
        const float height = Length(axis);
        if (height <= kEpsilon) {
            const float3 offset = point - bottomCenter;
            const float distanceSquared = LengthSquared(offset);
            if (distanceSquared <= radius * radius) {
                return point;
            }
            return distanceSquared <= kEpsilon
                       ? bottomCenter
                       : bottomCenter + offset * (radius / Sqrt(distanceSquared));
        }

        const float3 unitAxis = axis / height;
        const float rawAxisDistance = Dot(point - bottomCenter, unitAxis);
        const float clampedAxisDistance = detail::ClampScalar(rawAxisDistance, 0.0F, height);
        const float3 unclampedAxisPoint = bottomCenter + unitAxis * rawAxisDistance;
        const float3 clampedAxisPoint = bottomCenter + unitAxis * clampedAxisDistance;
        const float3 radial = point - unclampedAxisPoint;
        const float radialLengthSquared = LengthSquared(radial);
        const bool insideHeight = rawAxisDistance >= 0.0F && rawAxisDistance <= height;

        if (insideHeight && radialLengthSquared <= radius * radius) {
            return point;
        }
        if (radialLengthSquared <= kEpsilon) {
            return clampedAxisPoint;
        }

        const float radialScale = std::min(radius / Sqrt(radialLengthSquared), 1.0F);
        return clampedAxisPoint + radial * radialScale;
    }
};

struct Cone {
    float3 apex{0.0F, 1.0F, 0.0F};
    float3 direction{0.0F, -1.0F, 0.0F};
    float angle = duct::math::kPi / 8.0F; // half-angle in radians
    float height = 2.0F;

    [[nodiscard]] float3 ClosestPoint(float3 point) const {
        const float3 unitDirection = Normalize(direction);
        if (LengthSquared(unitDirection) <= kEpsilon || height <= kEpsilon) {
            return apex;
        }

        const float capRadius = height * Tan(angle);
        const float rawAxisDistance = Dot(point - apex, unitDirection);
        const float3 rawAxisPoint = apex + unitDirection * rawAxisDistance;
        const float3 radial = point - rawAxisPoint;
        const float radialLength = Length(radial);
        const float coneRadiusAtPoint = rawAxisDistance * Tan(angle);

        if (rawAxisDistance >= 0.0F && rawAxisDistance <= height &&
            radialLength <= coneRadiusAtPoint) {
            return point;
        }

        float bestAxis = 0.0F;
        float bestRadius = 0.0F;
        float bestDistanceSquared = std::numeric_limits<float>::max();

        auto considerSegment = [&](float startAxis, float startRadius, float endAxis,
                                   float endRadius) {
            float candidateAxis = 0.0F;
            float candidateRadius = 0.0F;
            detail::ClosestPointOnSegment2D(startAxis, startRadius, endAxis, endRadius,
                                            rawAxisDistance, radialLength, candidateAxis,
                                            candidateRadius);
            const float axisDelta = rawAxisDistance - candidateAxis;
            const float radiusDelta = radialLength - candidateRadius;
            const float distanceSquared = axisDelta * axisDelta + radiusDelta * radiusDelta;
            if (distanceSquared < bestDistanceSquared) {
                bestDistanceSquared = distanceSquared;
                bestAxis = candidateAxis;
                bestRadius = candidateRadius;
            }
        };

        considerSegment(0.0F, 0.0F, height, 0.0F);
        considerSegment(height, 0.0F, height, capRadius);
        considerSegment(0.0F, 0.0F, height, capRadius);

        const float3 radialDirection = radialLength > kEpsilon ? radial / radialLength : float3{};
        return apex + unitDirection * bestAxis + radialDirection * bestRadius;
    }
};

struct Triangle {
    float3 v0{};
    float3 v1{1.0F, 0.0F, 0.0F};
    float3 v2{0.0F, 1.0F, 0.0F};

    [[nodiscard]] float3 Normal() const { return Normalize(Cross(v1 - v0, v2 - v0)); }

    [[nodiscard]] float Area() const { return Length(Cross(v1 - v0, v2 - v0)) * 0.5F; }

    [[nodiscard]] float3 Barycentric(float3 point) const {
        const float3 edge01 = v1 - v0;
        const float3 edge02 = v2 - v0;
        const float3 pointOffset = point - v0;
        const float d00 = Dot(edge01, edge01);
        const float d01 = Dot(edge01, edge02);
        const float d11 = Dot(edge02, edge02);
        const float d20 = Dot(pointOffset, edge01);
        const float d21 = Dot(pointOffset, edge02);
        const float denominator = d00 * d11 - d01 * d01;
        if (std::abs(denominator) <= kEpsilon) {
            return {1.0F, 0.0F, 0.0F};
        }

        const float invDenominator = 1.0F / denominator;
        const float baryV = (d11 * d20 - d01 * d21) * invDenominator;
        const float baryW = (d00 * d21 - d01 * d20) * invDenominator;
        const float baryU = 1.0F - baryV - baryW;
        return {baryU, baryV, baryW};
    }

    [[nodiscard]] float3 ClosestPoint(float3 point) const {
        const float3 normal = Cross(v1 - v0, v2 - v0);
        const float normalLengthSquared = LengthSquared(normal);
        if (normalLengthSquared > kEpsilon) {
            const float signedOffset = Dot(point - v0, normal) / normalLengthSquared;
            const float3 projectedPoint = point - normal * signedOffset;
            const float3 barycentric = Barycentric(projectedPoint);
            if (barycentric.x >= 0.0F && barycentric.y >= 0.0F && barycentric.z >= 0.0F) {
                return projectedPoint;
            }
        }

        const float3 closest01 = detail::ClosestPointOnSegment(v0, v1, point);
        const float3 closest12 = detail::ClosestPointOnSegment(v1, v2, point);
        const float3 closest20 = detail::ClosestPointOnSegment(v2, v0, point);

        const float distance01 = LengthSquared(point - closest01);
        const float distance12 = LengthSquared(point - closest12);
        const float distance20 = LengthSquared(point - closest20);

        if (distance01 <= distance12 && distance01 <= distance20) {
            return closest01;
        }
        if (distance12 <= distance20) {
            return closest12;
        }
        return closest20;
    }
};

} // namespace duct::math
