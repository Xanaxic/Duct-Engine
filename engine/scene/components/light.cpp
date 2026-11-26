#include "light.h"

#include "engine/core/math/epsilon.h"

DUCT_REFLECT_BEGIN_STABLE(duct::scene::DirectionalLight, "duct::scene::DirectionalLight")
DUCT_PROPERTY(color, "Color")
DUCT_PROPERTY(intensity, "Intensity")
DUCT_PROPERTY(ambientStrength, "Ambient Strength")
DUCT_VERSION(3)
DUCT_PROPERTY(castsShadow, "Casts Shadow")
DUCT_PROPERTY(shadowDepthBias, "Shadow Depth Bias")
DUCT_PROPERTY(shadowNormalOffset, "Shadow Normal Offset")
DUCT_PROPERTY(shadowDistance, "Shadow Distance")
DUCT_VERSION(4)
DUCT_PROPERTY(angularDiameter, "Angular Diameter")
DUCT_VERSION(5)
DUCT_PROPERTY(volumetricScattering, "Volumetric Scattering")
DUCT_VERSION(6)
DUCT_PROPERTY(contactShadowLength, "Contact Length")
DUCT_VERSION(7)
DUCT_PROPERTY(lightShaftIntensity, "Light Shafts")
DUCT_REFLECT_END()

DUCT_REFLECT_BEGIN_STABLE(duct::scene::PointLight, "duct::scene::PointLight")
DUCT_PROPERTY(enabled, "Enabled")
DUCT_PROPERTY(color, "Color")
DUCT_PROPERTY(intensity, "Intensity")
DUCT_PROPERTY(range, "Range")
DUCT_VERSION(2)
DUCT_PROPERTY(baked, "Baked")
DUCT_VERSION(3)
DUCT_PROPERTY(castsShadow, "Casts Shadow")
DUCT_PROPERTY(shadowDepthBias, "Shadow Depth Bias")
DUCT_PROPERTY(shadowNormalOffset, "Shadow Normal Offset")
DUCT_VERSION(4)
DUCT_PROPERTY(volumetricScattering, "Volumetric Scattering")
DUCT_VERSION(5)
DUCT_PROPERTY(sourceRadius, "Source Radius")
DUCT_REFLECT_END()

DUCT_REFLECT_BEGIN_STABLE(duct::scene::SpotLight, "duct::scene::SpotLight")
DUCT_PROPERTY(enabled, "Enabled")
DUCT_PROPERTY(color, "Color")
DUCT_PROPERTY(intensity, "Intensity")
DUCT_PROPERTY(range, "Range")
DUCT_PROPERTY(innerHalfAngle, "Inner Half Angle")
DUCT_PROPERTY(outerHalfAngle, "Outer Half Angle")
DUCT_VERSION(2)
DUCT_PROPERTY(baked, "Baked")
DUCT_VERSION(3)
DUCT_PROPERTY(castsShadow, "Casts Shadow")
DUCT_PROPERTY(shadowDepthBias, "Shadow Depth Bias")
DUCT_PROPERTY(shadowNormalOffset, "Shadow Normal Offset")
DUCT_VERSION(4)
DUCT_PROPERTY(volumetricScattering, "Volumetric Scattering")
DUCT_VERSION(5)
DUCT_PROPERTY(sourceRadius, "Source Radius")
DUCT_REFLECT_END()

DUCT_REFLECT_BEGIN_STABLE(duct::scene::RectangleLight, "duct::scene::RectangleLight")
DUCT_PROPERTY(enabled, "Enabled")
DUCT_PROPERTY(color, "Color")
DUCT_PROPERTY(luminance, "Luminance")
DUCT_PROPERTY(width, "Width")
DUCT_PROPERTY(height, "Height")
DUCT_PROPERTY(range, "Range")
DUCT_VERSION(2)
DUCT_PROPERTY(baked, "Baked")
DUCT_VERSION(3)
DUCT_PROPERTY(castsShadow, "Casts Shadow")
DUCT_PROPERTY(shadowDepthBias, "Shadow Depth Bias")
DUCT_PROPERTY(shadowNormalOffset, "Shadow Normal Offset")
DUCT_VERSION(4)
DUCT_PROPERTY(volumetricScattering, "Volumetric Scattering")
DUCT_REFLECT_END()

namespace duct::scene {

auto IsContactShadowLengthValid(float value) noexcept -> bool {
    return math::IsFinite(value) && value >= 0.0F && value <= kContactShadowLengthMax;
}

auto IsLocalLightSourceRadiusValid(float value) noexcept -> bool {
    return math::IsFinite(value) && value >= 0.0F && value <= kLocalLightSourceRadiusMax;
}

auto IsVolumetricScatteringValid(float value) noexcept -> bool {
    return math::IsFinite(value) && value >= 0.0F && value <= kVolumetricScatteringMax;
}

bool HasFiniteDirectionalLightFields(const DirectionalLight& light) noexcept {
    return math::IsFinite(light.color) && math::IsFinite(light.intensity) &&
           math::IsFinite(light.ambientStrength) && math::IsFinite(light.shadowDepthBias) &&
           math::IsFinite(light.shadowNormalOffset) && math::IsFinite(light.shadowDistance) &&
           math::IsFinite(light.angularDiameter);
}

namespace {

auto ValidateLocalPhotometry(math::float3 color, float intensity, float range) noexcept
    -> LocalLightFieldIssue {
    if (!math::IsFinite(color) || color.x < 0 || color.y < 0 || color.z < 0)
        return LocalLightFieldIssue::Color;
    if (!math::IsFinite(intensity) || intensity < 0)
        return LocalLightFieldIssue::Intensity;
    if (!math::IsFinite(range) || range < kLocalLightMinimumRange)
        return LocalLightFieldIssue::Range;
    return LocalLightFieldIssue::None;
}

} // namespace

auto IsLocalLightShadowBiasValid(float value) noexcept -> bool {
    return math::IsFinite(value) && value >= kLocalLightShadowBiasMin &&
           value <= kLocalLightShadowBiasMax;
}

auto ValidateLocalLightShadowFields(float depthBias, float normalOffset) noexcept -> bool {
    return IsLocalLightShadowBiasValid(depthBias) && IsLocalLightShadowBiasValid(normalOffset);
}

auto ValidateLocalLightFields(const PointLight& light) noexcept -> LocalLightFieldIssue {
    return ValidateLocalPhotometry(light.color, light.intensity, light.range);
}

auto ValidateLocalLightFields(const SpotLight& light) noexcept -> LocalLightFieldIssue {
    const auto issue = ValidateLocalPhotometry(light.color, light.intensity, light.range);
    if (issue != LocalLightFieldIssue::None)
        return issue;
    if (!math::IsFinite(light.innerHalfAngle) || !math::IsFinite(light.outerHalfAngle) ||
        light.innerHalfAngle < 0 || light.innerHalfAngle > light.outerHalfAngle ||
        light.outerHalfAngle < kSpotMinimumOuterHalfAngle ||
        light.outerHalfAngle > kSpotMaximumHalfAngle)
        return LocalLightFieldIssue::Angles;
    return LocalLightFieldIssue::None;
}

auto ValidateLocalLightFields(const RectangleLight& light) noexcept -> LocalLightFieldIssue {
    const auto issue = ValidateLocalPhotometry(light.color, light.luminance, light.range);
    if (issue != LocalLightFieldIssue::None)
        return issue;
    if (!math::IsFinite(light.width) || !math::IsFinite(light.height) ||
        light.width < kRectangleLightMinimumDimension ||
        light.height < kRectangleLightMinimumDimension)
        return LocalLightFieldIssue::Dimensions;
    return LocalLightFieldIssue::None;
}

} // namespace duct::scene
