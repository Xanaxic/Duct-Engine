#include "engine/rendering/pipelines/forward/cascaded_shadow_manager.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/vec2.h"
#include "engine/core/math/vec4.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace duct::render_pipeline_forward {
namespace {

auto Unproject(const math::float4x4& inverse, math::float4 point) -> Result<math::float3> {
    const auto homogeneous = inverse * point;
    if (!std::isfinite(homogeneous.w) || homogeneous.w == 0) {
        return Result<math::float3>::Err(ErrorCode::InvalidData,
                                         "CSM requires a finite camera frustum",
                                         ErrorSubsystem::Rendering);
    }
    const math::float3 result{homogeneous.x / homogeneous.w, homogeneous.y / homogeneous.w,
                              homogeneous.z / homogeneous.w};
    if (!std::isfinite(result.x) || !std::isfinite(result.y) || !std::isfinite(result.z)) {
        return Result<math::float3>::Err(ErrorCode::InvalidData,
                                         "CSM camera frustum contains a non-finite point",
                                         ErrorSubsystem::Rendering);
    }
    return Result<math::float3>::Ok(result);
}

} // namespace

auto CascadedShadowManager::CalculateSplitDepths(float nearPlane, float farPlane)
    -> Result<std::array<float, kShadowCascadeCount>> {
    if (!std::isfinite(nearPlane) || !std::isfinite(farPlane) || nearPlane <= 0 ||
        farPlane <= nearPlane) {
        return Result<std::array<float, kShadowCascadeCount>>::Err(
            ErrorCode::InvalidData, "CSM requires finite 0 < near < far",
            ErrorSubsystem::Rendering);
    }
    constexpr double kPracticalNearMeters = 0.5;
    constexpr double kLogWeight = 0.65;
    const double far = farPlane;
    // Let the floor fade out over the first metre so short coverages stay ordered.
    // Only the logarithmic term is floored; cascade zero still starts at the camera near plane.
    const double effectiveNear = std::max(
        static_cast<double>(nearPlane), std::min(kPracticalNearMeters, far - kPracticalNearMeters));
    std::array<float, kShadowCascadeCount> splits{};
    for (std::uint32_t i = 1; i <= kShadowCascadeCount; ++i) {
        const double fraction = static_cast<double>(i) / kShadowCascadeCount;
        const double logarithmic = effectiveNear * std::pow(far / effectiveNear, fraction);
        const double uniform = nearPlane + fraction * (far - nearPlane);
        splits[i - 1] = static_cast<float>(kLogWeight * logarithmic + (1 - kLogWeight) * uniform);
    }
    splits.back() = farPlane;
    return Result<std::array<float, kShadowCascadeCount>>::Ok(splits);
}

auto CascadedShadowManager::Update(const scene_renderer::RenderViewData& camera,
                                   math::float3 directionTowardLight, float shadowDistance,
                                   std::span<const math::AABB> casterBounds) -> Result<bool> {
    DUCT_ASSERT(std::isfinite(shadowDistance) && shadowDistance > 0,
                "RenderLightingSystem guarantees a finite positive active shadow distance");
    DUCT_TRY_ASSIGN(auto inverseProjection, camera.projectionMatrix.TryInverse());
    DUCT_TRY_ASSIGN(auto inverseView, camera.viewMatrix.TryInverse());
    DUCT_TRY_ASSIGN(auto nearCenter, Unproject(inverseProjection, {0, 0, 0, 1}));
    DUCT_TRY_ASSIGN(auto farCenter, Unproject(inverseProjection, {0, 0, 1, 1}));
    const float nearDepth = -nearCenter.z;
    const float cameraFar = -farCenter.z;
    if (cameraFar <= nearDepth) {
        return Result<bool>::Err(ErrorCode::InvalidData, "CSM requires ordered camera clip planes",
                                 ErrorSubsystem::Rendering);
    }
    const float farDepth = std::min(cameraFar, shadowDistance);
    if (farDepth <= nearDepth) {
        cascades_ = {};
        nearDepth_ = nearDepth;
        return Result<bool>::Ok(false);
    }
    const bool orthographic = camera.projectionMatrix.m[2][3] == 0.0F;
    std::array<float, kShadowCascadeCount> splits{};
    if (orthographic) {
        const double span = static_cast<double>(farDepth) - nearDepth;
        for (std::uint32_t i = 1; i <= kShadowCascadeCount; ++i) {
            splits[i - 1] = static_cast<float>(nearDepth + span * i / kShadowCascadeCount);
        }
        splits.back() = farDepth;
    } else {
        DUCT_TRY_ASSIGN(splits, CalculateSplitDepths(nearDepth, farDepth));
    }
    const float lengthSquared = math::LengthSquared(directionTowardLight);
    if (!std::isfinite(lengthSquared) || lengthSquared <= math::kEpsilon) {
        return Result<bool>::Err(ErrorCode::InvalidData, "CSM requires a valid light direction",
                                 ErrorSubsystem::Rendering);
    }
    directionTowardLight = math::Normalize(directionTowardLight);
    const auto up =
        std::abs(directionTowardLight.y) > 0.99F ? math::float3{0, 0, 1} : math::float3{0, 1, 0};
    // The light basis and its texel grid remain anchored at the world origin.
    DUCT_TRY_ASSIGN(auto lightView,
                    math::float4x4::TryLookAt({0, 0, 0}, -directionTowardLight, up));
    std::array<math::float3, 4> nearCorners{};
    std::array<math::float3, 4> farCorners{};
    for (std::size_t i = 0; i < 4; ++i) {
        const float x = (i & 1) != 0 ? 1.0F : -1.0F;
        const float y = (i & 2) != 0 ? 1.0F : -1.0F;
        DUCT_TRY_ASSIGN(nearCorners[i], Unproject(inverseProjection, {x, y, 0, 1}));
        DUCT_TRY_ASSIGN(farCorners[i], Unproject(inverseProjection, {x, y, 1, 1}));
    }
    float casterNear = std::numeric_limits<float>::infinity();
    for (const auto& bounds : casterBounds) {
        if (bounds.min.x > bounds.max.x || bounds.min.y > bounds.max.y ||
            bounds.min.z > bounds.max.z) {
            return Result<bool>::Err(ErrorCode::InvalidData, "CSM caster bounds are unordered",
                                     ErrorSubsystem::Rendering);
        }
        for (std::size_t corner = 0; corner < 8; ++corner) {
            const math::float4 point{(corner & 1) != 0 ? bounds.max.x : bounds.min.x,
                                     (corner & 2) != 0 ? bounds.max.y : bounds.min.y,
                                     (corner & 4) != 0 ? bounds.max.z : bounds.min.z, 1};
            const float depth = -(lightView * point).z;
            if (!std::isfinite(depth)) {
                return Result<bool>::Err(ErrorCode::InvalidData, "CSM caster bounds must be finite",
                                         ErrorSubsystem::Rendering);
            }
            casterNear = std::min(casterNear, depth);
        }
    }
    std::array<CascadeData, kShadowCascadeCount> cascades{};
    for (std::size_t i = 0; i < cascades.size(); ++i) {
        float splitNear = i == 0 ? nearDepth : splits[i - 1];
        // The next cascade must cover the previous cascade's blend band as well.
        if (i > 0) {
            const float previousNear = i == 1 ? nearDepth : splits[i - 2];
            splitNear -= (splitNear - previousNear) * kShadowBlendFraction;
        }
        const float nearFraction = (splitNear - nearDepth) / (cameraFar - nearDepth);
        const float farFraction = (splits[i] - nearDepth) / (cameraFar - nearDepth);
        std::array<math::float3, 8> points{};
        math::float3 center{};
        for (std::size_t corner = 0; corner < nearCorners.size(); ++corner) {
            const auto edge = farCorners[corner] - nearCorners[corner];
            points[corner * 2] = nearCorners[corner] + edge * nearFraction;
            points[corner * 2 + 1] = nearCorners[corner] + edge * farFraction;
            center = center + points[corner * 2] + points[corner * 2 + 1];
        }
        center = center / static_cast<float>(points.size());
        float radiusSquared = 0;
        for (const auto point : points) {
            radiusSquared = std::max(radiusSquared, math::LengthSquared(point - center));
        }
        // Compute the radius before applying the camera pose. Reserve half a texel so rounding
        // the center cannot exclude a split corner, then round up in fixed 1/16 world units.
        constexpr float snapGuard = static_cast<float>(kShadowMapSize) / (kShadowMapSize - 1);
        const float radius =
            std::ceil(std::sqrt(radiusSquared) * snapGuard / kShadowRadiusStep) * kShadowRadiusStep;
        if (!std::isfinite(radius) || radius <= 0) {
            return Result<bool>::Err(ErrorCode::InvalidData, "CSM requires a finite split sphere",
                                     ErrorSubsystem::Rendering);
        }
        DUCT_TRY_ASSIGN(auto worldCenter,
                        Unproject(inverseView, {center.x, center.y, center.z, 1}));
        const auto lightCenter =
            lightView * math::float4{worldCenter.x, worldCenter.y, worldCenter.z, 1};
        const float texelWorld = 2 * radius / kShadowMapSize;
        const float nearPlane = std::min(casterNear, -lightCenter.z - radius);
        const float farPlane = -lightCenter.z + radius;
        const float depthRange = farPlane - nearPlane;
        if (!std::isfinite(depthRange) || depthRange <= 0) {
            return Result<bool>::Err(ErrorCode::InvalidData, "CSM requires a finite depth range",
                                     ErrorSubsystem::Rendering);
        }
        auto projection =
            math::float4x4::Ortho(-radius, radius, -radius, radius, nearPlane, farPlane);
        // Form translation from integer grid coordinates: symmetric extents keep XY scale
        // unchanged even when the camera is far from the world origin. Ortho flips clip Y.
        projection.m[3][0] = -std::round(lightCenter.x / texelWorld) * (2.0F / kShadowMapSize);
        projection.m[3][1] = std::round(lightCenter.y / texelWorld) * (2.0F / kShadowMapSize);
        cascades[i].shadowMatrix = projection * lightView;
        cascades[i].splitDepth = splits[i];
        cascades[i].texelWorld = texelWorld;
        cascades[i].depthRange = depthRange;
    }
    cascades_ = cascades;
    nearDepth_ = nearDepth;
    viewForward_ = {-camera.viewMatrix.m[0][2], -camera.viewMatrix.m[1][2],
                    -camera.viewMatrix.m[2][2]};
    return Result<bool>::Ok(true);
}

auto BuildRefractedShadow(math::float3 eye, float seaLevel, math::float3 towardLight)
    -> std::optional<RefractedShadow> {
    const float length = std::sqrt(math::Dot(towardLight, towardLight));
    if (!(length > 0.0F) || !(towardLight.y > 0.0F))
        return std::nullopt;
    const math::float3 light = towardLight / length;
    // Snell refraction through the still water, with the established green-water index.
    constexpr float eta = 1.0F / 1.333F;
    const float cosine = std::sqrt(1.0F - eta * eta * (1.0F - light.y * light.y));
    // A ray reaching depth d entered the water this far towards the sun, per metre of depth.
    const math::float2 entry{eta * light.x / cosine, eta * light.z / cosine};
    const float depthScale = 1.0F / (kRefractedShadowPath * cosine);
    RefractedShadow shadow;
    for (std::uint32_t level = 0; level < kRefractedShadowLevels; ++level) {
        const float extent = kRefractedShadowExtent[level];
        const float texel = extent / static_cast<float>(kRefractedShadowSize);
        // Whole-texel centres keep the map fixed in the world while the camera moves.
        const math::float2 centre{std::round(eye.x / texel) * texel,
                                  std::round(eye.z / texel) * texel};
        const float scale = 2.0F / extent;
        auto& m = shadow.clipFromWorld[level];
        // Entry column: x + entry.x * (seaLevel - y), likewise for rows along z.
        m.m[0][0] = scale;
        m.m[1][0] = -scale * entry.x;
        m.m[3][0] = scale * (entry.x * seaLevel - centre.x);
        m.m[1][1] = -scale * entry.y;
        m.m[2][1] = scale;
        m.m[3][1] = scale * (entry.y * seaLevel - centre.y);
        m.m[1][2] = -depthScale;
        m.m[3][2] = depthScale * seaLevel;
        m.m[3][3] = 1.0F;
    }
    return shadow;
}

} // namespace duct::render_pipeline_forward
