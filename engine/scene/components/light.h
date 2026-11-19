#pragma once

#include "engine/core/math/vec3.h"
#include "engine/serialization/reflection_macros.h"

#include <cstdint>

namespace duct::scene {

struct DirectionalLight {
    duct::math::float3 color{1.0F, 1.0F, 1.0F};
    float intensity = 1.0F;
    float ambientStrength = 0.03F;
    float shadowDepthBias = 1.0F;
    float shadowNormalOffset = 1.0F;
    float shadowDistance = 100.0F;
    bool castsShadow = false;

    DUCT_REFLECT()
};

struct PointLight {
    math::float3 color{1.0F, 1.0F, 1.0F};
    float intensity = 0.0F; // cd
    float range = 5.0F;     // m
    bool enabled = true;

    DUCT_REFLECT()
};

struct SpotLight {
    math::float3 color{1.0F, 1.0F, 1.0F};
    float intensity = 0.0F;                              // cd
    float range = 5.0F;                                  // m
    float innerHalfAngle = 20.0F * (math::kPi / 180.0F); // rad
    float outerHalfAngle = 30.0F * (math::kPi / 180.0F); // rad
    bool enabled = true;

    DUCT_REFLECT()
};

inline constexpr float kLocalLightMinimumRange = 0.01F;
inline constexpr float kSpotMinimumOuterHalfAngle = 0.1F * (math::kPi / 180.0F);
inline constexpr float kSpotMaximumHalfAngle = 0.5F * math::kPi;

enum class LocalLightFieldIssue : std::uint8_t { None, Color, Intensity, Range, Angles };

// Persistence deliberately preserves fields outside this authoring domain.
[[nodiscard]] auto ValidateLocalLightFields(const PointLight& light) noexcept
    -> LocalLightFieldIssue;
[[nodiscard]] auto ValidateLocalLightFields(const SpotLight& light) noexcept
    -> LocalLightFieldIssue;

} // namespace duct::scene
