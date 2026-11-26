#pragma once

#include "engine/core/math/vec3.h"
#include "engine/serialization/reflection_macros.h"

#include <cstdint>

namespace duct::scene {

inline constexpr float kDirectionalLightAngularDiameterMin = 0.0F;
inline constexpr float kDirectionalLightAngularDiameterMax = 10.0F * (math::kPi / 180.0F);
inline constexpr float kDirectionalLightDefaultAngularDiameter = 0.53F * (math::kPi / 180.0F);

struct DirectionalLight {
    duct::math::float3 color{1.0F, 1.0F, 1.0F};
    float intensity = 1.0F;
    float ambientStrength = 0.03F;
    float shadowDepthBias = 1.0F;
    float shadowNormalOffset = 1.0F;
    float shadowDistance = 100.0F;
    bool castsShadow = false;
    float angularDiameter = kDirectionalLightDefaultAngularDiameter; // rad

    float volumetricScattering = 1.0F;
    float contactShadowLength = 0.0F; // m
    float lightShaftIntensity = 0.0F;

    DUCT_REFLECT()
};

inline constexpr float kContactShadowLengthMax = 0.5F;
inline constexpr float kLocalLightSourceRadiusMax = 2.0F;
[[nodiscard]] auto IsContactShadowLengthValid(float value) noexcept -> bool;
[[nodiscard]] auto IsLocalLightSourceRadiusValid(float value) noexcept -> bool;

inline constexpr float kVolumetricScatteringMax = 16.0F;
[[nodiscard]] auto IsVolumetricScatteringValid(float value) noexcept -> bool;

[[nodiscard]] bool HasFiniteDirectionalLightFields(const DirectionalLight& light) noexcept;

struct PointLight {
    math::float3 color{1.0F, 1.0F, 1.0F};
    float intensity = 0.0F; // cd
    float range = 5.0F;     // m
    bool enabled = true;
    bool baked = false;
    bool castsShadow = false;
    float shadowDepthBias = 1.0F;
    float shadowNormalOffset = 0.5F;

    float volumetricScattering = 1.0F;
    float sourceRadius = 0.0F; // m

    DUCT_REFLECT()
};

struct SpotLight {
    math::float3 color{1.0F, 1.0F, 1.0F};
    float intensity = 0.0F;                              // cd
    float range = 5.0F;                                  // m
    float innerHalfAngle = 20.0F * (math::kPi / 180.0F); // rad
    float outerHalfAngle = 30.0F * (math::kPi / 180.0F); // rad
    bool enabled = true;
    bool baked = false;
    bool castsShadow = false;
    float shadowDepthBias = 1.0F;
    float shadowNormalOffset = 0.5F;

    float volumetricScattering = 1.0F;
    float sourceRadius = 0.0F; // m

    DUCT_REFLECT()
};

struct RectangleLight {
    math::float3 color{1.0F, 1.0F, 1.0F};
    float luminance = 10.0F; // cd/m²
    float width = 0.6F;      // m, local X
    float height = 0.3F;     // m, local Y
    float range = 5.0F;      // m, from the closest point on the emitter
    bool enabled = true;
    bool baked = false;
    bool castsShadow = false;
    float shadowDepthBias = 1.0F;
    float shadowNormalOffset = 0.5F;

    float volumetricScattering = 1.0F;

    DUCT_REFLECT()
};

inline constexpr float kLocalLightShadowBiasMin = 0.0F;
inline constexpr float kLocalLightShadowBiasMax = 4.0F;
inline constexpr float kLocalLightMinimumRange = 0.01F;
inline constexpr float kRectangleLightMinimumDimension = 0.01F;
inline constexpr float kSpotMinimumOuterHalfAngle = 0.1F * (math::kPi / 180.0F);
inline constexpr float kSpotMaximumHalfAngle = 0.5F * math::kPi;

enum class LocalLightFieldIssue : std::uint8_t {
    None,
    Color,
    Intensity,
    Range,
    Angles,
    Dimensions
};

[[nodiscard]] auto IsLocalLightShadowBiasValid(float value) noexcept -> bool;
[[nodiscard]] auto ValidateLocalLightShadowFields(float depthBias, float normalOffset) noexcept
    -> bool;

// Persistence deliberately preserves fields outside this authoring domain.
[[nodiscard]] auto ValidateLocalLightFields(const PointLight& light) noexcept
    -> LocalLightFieldIssue;
[[nodiscard]] auto ValidateLocalLightFields(const SpotLight& light) noexcept
    -> LocalLightFieldIssue;
[[nodiscard]] auto ValidateLocalLightFields(const RectangleLight& light) noexcept
    -> LocalLightFieldIssue;

} // namespace duct::scene
