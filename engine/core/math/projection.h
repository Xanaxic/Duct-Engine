#pragma once

#include "../error/result.h"
#include "geometry.h"
#include "mat4.h"
#include "vec2.h"
#include "vec4.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace duct::math {

// Project a world-space point to homogeneous clip space.
[[nodiscard]] inline float4 ProjectWorldToClip(float3 worldPos, const float4x4& viewProj) {
    return viewProj * float4{worldPos.x, worldPos.y, worldPos.z, 1.0F};
}

// Project a world-space point to NDC (Vulkan: Z in [0,1], Y-down, X in [-1,1]).
[[nodiscard]] inline Result<float2> TryProjectWorldToNDC(float3 worldPos,
                                                         const float4x4& viewProj) {
    float4 clip = ProjectWorldToClip(worldPos, viewProj);
    if (std::abs(clip.w) <= kEpsilon) {
        return Result<float2>::Err(ErrorCode::InvalidData,
                                   "point cannot be projected because clip.w is zero",
                                   duct::ErrorSubsystem::Core);
    }
    float invW = 1.0F / clip.w;
    return Result<float2>::Ok({clip.x * invW, clip.y * invW});
}

[[nodiscard]] inline float2 ProjectWorldToNDC(float3 worldPos, const float4x4& viewProj) {
    return TryProjectWorldToNDC(worldPos, viewProj).Unwrap();
}

// Project a world-space point to pixel screen-space coordinates.
// Vulkan viewport convention: origin top-left, Y-down.
[[nodiscard]] inline Result<float2> TryProjectWorldToScreen(float3 worldPos,
                                                            const float4x4& viewProj,
                                                            float viewportWidth,
                                                            float viewportHeight) {
    if (viewportWidth <= 0.0F || viewportHeight <= 0.0F) {
        return Result<float2>::Err(ErrorCode::InvalidData, "viewport dimensions must be positive",
                                   duct::ErrorSubsystem::Core);
    }

    auto ndcResult = TryProjectWorldToNDC(worldPos, viewProj);
    if (ndcResult.IsErr()) {
        return Result<float2>::Err(std::move(ndcResult).TakeError());
    }

    float2 ndc = ndcResult.Unwrap();
    return Result<float2>::Ok({
        (ndc.x * 0.5F + 0.5F) * viewportWidth,
        (ndc.y * 0.5F + 0.5F) * viewportHeight,
    });
}

[[nodiscard]] inline float2 ProjectWorldToScreen(float3 worldPos, const float4x4& viewProj,
                                                 float viewportWidth, float viewportHeight) {
    return TryProjectWorldToScreen(worldPos, viewProj, viewportWidth, viewportHeight).Unwrap();
}

// Unproject screen-space coordinates to a world-space ray.
// Returns a Ray with origin at near plane, direction toward the pixel.
[[nodiscard]] inline Result<Ray> TryUnprojectScreenToWorldRay(float screenX, float screenY,
                                                              const float4x4& invViewProj,
                                                              float viewportWidth,
                                                              float viewportHeight) {
    if (viewportWidth <= 0.0F || viewportHeight <= 0.0F) {
        return Result<Ray>::Err(ErrorCode::InvalidData, "viewport dimensions must be positive",
                                duct::ErrorSubsystem::Core);
    }

    // Screen -> NDC. Duct uses Vulkan-style Y-down NDC, so screen Y maps directly.
    float ndcX = (screenX / viewportWidth) * 2.0F - 1.0F;
    float ndcY = (screenY / viewportHeight) * 2.0F - 1.0F;

    float4 nearClip{ndcX, ndcY, 0.0F, 1.0F};
    float4 farClip{ndcX, ndcY, 1.0F, 1.0F};

    float4 nearWorld = invViewProj * nearClip;
    float4 farWorld = invViewProj * farClip;

    if (std::abs(nearWorld.w) <= kEpsilon || std::abs(farWorld.w) <= kEpsilon) {
        return Result<Ray>::Err(ErrorCode::InvalidData,
                                "screen point cannot be unprojected because world.w is zero",
                                duct::ErrorSubsystem::Core);
    }

    float invNearW = 1.0F / nearWorld.w;
    float invFarW = 1.0F / farWorld.w;

    float3 origin{nearWorld.x * invNearW, nearWorld.y * invNearW, nearWorld.z * invNearW};
    float3 target{farWorld.x * invFarW, farWorld.y * invFarW, farWorld.z * invFarW};
    float3 direction = target - origin;
    if (LengthSquared(direction) <= kEpsilon) {
        return Result<Ray>::Err(ErrorCode::InvalidData,
                                "screen point unprojects to a zero-length ray",
                                duct::ErrorSubsystem::Core);
    }

    return Result<Ray>::Ok(Ray{origin, Normalize(direction)});
}

[[nodiscard]] inline Ray UnprojectScreenToWorldRay(float screenX, float screenY,
                                                   const float4x4& invViewProj, float viewportWidth,
                                                   float viewportHeight) {
    return TryUnprojectScreenToWorldRay(screenX, screenY, invViewProj, viewportWidth,
                                        viewportHeight)
        .Unwrap();
}

// Compute approximate screen-space radius of a sphere (in pixels).
// Useful for LOD selection.
[[nodiscard]] inline Result<float>
TryComputeScreenRadius(const Sphere& sphere, const float4x4& viewProj, float viewportHeight) {
    if (sphere.radius < 0.0F) {
        return Result<float>::Err(ErrorCode::InvalidData, "sphere radius must be non-negative",
                                  duct::ErrorSubsystem::Core);
    }
    if (viewportHeight <= 0.0F) {
        return Result<float>::Err(ErrorCode::InvalidData, "viewport height must be positive",
                                  duct::ErrorSubsystem::Core);
    }

    float4 clip = ProjectWorldToClip(sphere.center, viewProj);
    float3 rightPoint = sphere.center + float3{sphere.radius, 0.0F, 0.0F};
    float4 clipRight = ProjectWorldToClip(rightPoint, viewProj);

    if (std::abs(clip.w) <= kEpsilon || std::abs(clipRight.w) <= kEpsilon) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "sphere cannot be projected because clip.w is zero",
                                  duct::ErrorSubsystem::Core);
    }

    float ndcX0 = clip.x / clip.w;
    float ndcX1 = clipRight.x / clipRight.w;
    return Result<float>::Ok(std::abs(ndcX1 - ndcX0) * viewportHeight * 0.5F);
}

[[nodiscard]] inline float ComputeScreenRadius(const Sphere& sphere, const float4x4& viewProj,
                                               float viewportHeight) {
    return TryComputeScreenRadius(sphere, viewProj, viewportHeight).Unwrap();
}

// Compute a conservative 2D axis-aligned bounding box for an AABB in screen space.
// Returns an AABB where min/max are in pixel coordinates.
[[nodiscard]] inline Result<AABB> TryComputeProjectedAABB(const AABB& aabb,
                                                          const float4x4& viewProj,
                                                          float viewportWidth,
                                                          float viewportHeight) {
    if (viewportWidth <= 0.0F || viewportHeight <= 0.0F) {
        return Result<AABB>::Err(ErrorCode::InvalidData, "viewport dimensions must be positive",
                                 duct::ErrorSubsystem::Core);
    }

    float3 corners[8] = {
        float3{aabb.min.x, aabb.min.y, aabb.min.z}, float3{aabb.min.x, aabb.min.y, aabb.max.z},
        float3{aabb.min.x, aabb.max.y, aabb.min.z}, float3{aabb.min.x, aabb.max.y, aabb.max.z},
        float3{aabb.max.x, aabb.min.y, aabb.min.z}, float3{aabb.max.x, aabb.min.y, aabb.max.z},
        float3{aabb.max.x, aabb.max.y, aabb.min.z}, float3{aabb.max.x, aabb.max.y, aabb.max.z},
    };

    float3 resultMin{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), 0.0F};
    float3 resultMax{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
                     0.0F};

    for (float3 corner : corners) {
        auto screenResult =
            TryProjectWorldToScreen(corner, viewProj, viewportWidth, viewportHeight);
        if (screenResult.IsErr()) {
            return Result<AABB>::Err(std::move(screenResult).TakeError());
        }
        float2 screen = screenResult.Unwrap();
        resultMin.x = std::min(resultMin.x, screen.x);
        resultMin.y = std::min(resultMin.y, screen.y);
        resultMax.x = std::max(resultMax.x, screen.x);
        resultMax.y = std::max(resultMax.y, screen.y);
    }

    return Result<AABB>::Ok(AABB{resultMin, resultMax});
}

[[nodiscard]] inline AABB ComputeProjectedAABB(const AABB& aabb, const float4x4& viewProj,
                                               float viewportWidth, float viewportHeight) {
    return TryComputeProjectedAABB(aabb, viewProj, viewportWidth, viewportHeight).Unwrap();
}

// Extract the 8 world-space corners of the view frustum.
// Corners order: near(0-3) then far(4-7); within each quad: bottom-left, bottom-right,
// top-right, top-left.
[[nodiscard]] inline Result<void> TryExtractFrustumCorners(const float4x4& invViewProj,
                                                           float3 outCorners[8]) {
    if (outCorners == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "outCorners must not be null",
                                 duct::ErrorSubsystem::Core);
    }

    // NDC corner points (Vulkan: Z near=0, far=1)
    const float ndcCorners[8][3] = {
        {-1.0F, 1.0F, 0.0F},  // near bottom-left  (Vulkan Y-down)
        {1.0F, 1.0F, 0.0F},   // near bottom-right
        {1.0F, -1.0F, 0.0F},  // near top-right
        {-1.0F, -1.0F, 0.0F}, // near top-left
        {-1.0F, 1.0F, 1.0F},  // far bottom-left
        {1.0F, 1.0F, 1.0F},   // far bottom-right
        {1.0F, -1.0F, 1.0F},  // far top-right
        {-1.0F, -1.0F, 1.0F}, // far top-left
    };

    for (int i = 0; i < 8; ++i) {
        float4 clip{ndcCorners[i][0], ndcCorners[i][1], ndcCorners[i][2], 1.0F};
        float4 world = invViewProj * clip;
        if (std::abs(world.w) <= kEpsilon) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "frustum corner cannot be extracted because world.w is zero",
                                     duct::ErrorSubsystem::Core);
        }
        float invW = 1.0F / world.w;
        outCorners[i] = float3{world.x * invW, world.y * invW, world.z * invW};
    }

    return Result<void>::Ok();
}

inline void ExtractFrustumCorners(const float4x4& invViewProj, float3 outCorners[8]) {
    TryExtractFrustumCorners(invViewProj, outCorners).Unwrap();
}

} // namespace duct::math
