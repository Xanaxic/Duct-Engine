#include "environment.h"

#include "engine/resource/resource_types/environment_resource.h"
#include "engine/scene/serialization/asset_reflection_bridge.h"

#include <cmath>

namespace duct::scene {

auto EnvironmentComponent::Exposure() const noexcept -> ExposureSettings {
    return {.exposureMode = exposureMode,
            .manualEV = manualEV,
            .compensationEV = compensationEV,
            .minEV = minEV,
            .maxEV = maxEV,
            .lowPercent = lowPercent,
            .highPercent = highPercent,
            .speedUp = speedUp,
            .speedDown = speedDown};
}

auto ExposurePercentToBasisPoints(float percent) noexcept -> std::uint32_t {
    return static_cast<std::uint32_t>(std::lround(static_cast<double>(percent) * 100.0));
}

auto ValidateExposureFields(const ExposureSettings& settings) noexcept -> ExposureFieldIssue {
    const auto inRange = [](float value, float lower, float upper) {
        return std::isfinite(value) && value >= lower && value <= upper;
    };
    if (settings.exposureMode != ExposureMode::Manual &&
        settings.exposureMode != ExposureMode::Auto)
        return ExposureFieldIssue::Mode;
    if (!inRange(settings.manualEV, -kExposureEVLimit, kExposureEVLimit))
        return ExposureFieldIssue::ManualEV;
    if (!inRange(settings.compensationEV, -kExposureCompensationLimit, kExposureCompensationLimit))
        return ExposureFieldIssue::Compensation;
    if (!inRange(settings.minEV, -kExposureEVLimit, kExposureEVLimit) ||
        !inRange(settings.maxEV, settings.minEV, kExposureEVLimit))
        return ExposureFieldIssue::EVRange;
    if (!inRange(settings.lowPercent, 0.0F, 100.0F) ||
        !inRange(settings.highPercent, 0.0F, 100.0F) ||
        ExposurePercentToBasisPoints(settings.lowPercent) >=
            ExposurePercentToBasisPoints(settings.highPercent))
        return ExposureFieldIssue::Percentiles;
    if (!inRange(settings.speedUp, kExposureSpeedMin, kExposureSpeedMax) ||
        !inRange(settings.speedDown, kExposureSpeedMin, kExposureSpeedMax))
        return ExposureFieldIssue::Speed;
    return ExposureFieldIssue::None;
}

auto ExposureIssueMessage(ExposureFieldIssue issue) noexcept -> const char* {
    switch (issue) {
    case ExposureFieldIssue::None:
        return "";
    case ExposureFieldIssue::Mode:
        return "Choose Manual or Auto exposure.";
    case ExposureFieldIssue::ManualEV:
        return "Set Manual EV between -24 and 24.";
    case ExposureFieldIssue::Compensation:
        return "Set Compensation between -8 and 8 EV.";
    case ExposureFieldIssue::EVRange:
        return "Set Min EV and Max EV from -24 to 24, with Min EV at or below Max EV.";
    case ExposureFieldIssue::Percentiles:
        return "Set Low Percent below High Percent after rounding to 0.01%, within 0–100%.";
    case ExposureFieldIssue::Speed:
        return "Set Speed Up and Speed Down between 0.1 and 16.";
    }
    return "Invalid exposure settings.";
}

auto ComputeExposureMultiplier(float baseEV, float compensationEV) noexcept -> float {
    return std::exp2(compensationEV - baseEV);
}

auto EnvironmentComponent::AmbientOcclusion() const noexcept -> AmbientOcclusionSettings {
    return {.enabled = aoEnabled, .radius = aoRadius, .intensity = aoIntensity};
}

auto ValidateAmbientOcclusionFields(const AmbientOcclusionSettings& settings) noexcept
    -> AmbientOcclusionFieldIssue {
    if (!settings.enabled)
        return AmbientOcclusionFieldIssue::None;
    if (!std::isfinite(settings.radius) || settings.radius < kAORadiusMin ||
        settings.radius > kAORadiusMax)
        return AmbientOcclusionFieldIssue::Radius;
    if (!std::isfinite(settings.intensity) || settings.intensity < 0.0F ||
        settings.intensity > 1.0F)
        return AmbientOcclusionFieldIssue::Intensity;
    return AmbientOcclusionFieldIssue::None;
}

auto AmbientOcclusionIssueMessage(AmbientOcclusionFieldIssue issue) noexcept -> const char* {
    switch (issue) {
    case AmbientOcclusionFieldIssue::None:
        return "";
    case AmbientOcclusionFieldIssue::Radius:
        return "Set Ambient Occlusion Radius between 0.05 and 1.00 m.";
    case AmbientOcclusionFieldIssue::Intensity:
        return "Set Ambient Occlusion Intensity between 0.00 and 1.00.";
    }
    return "Invalid Ambient Occlusion settings.";
}

auto EnvironmentComponent::Bloom() const noexcept -> BloomSettings {
    return {.enabled = bloomEnabled,
            .intensity = bloomIntensity,
            .threshold = bloomThreshold,
            .softKnee = bloomSoftKnee,
            .filterRadius = bloomFilterRadius};
}

auto ValidateBloomFields(const BloomSettings& settings) noexcept -> BloomFieldIssue {
    if (!settings.enabled)
        return BloomFieldIssue::None;
    const auto inRange = [](float value, float min, float max) {
        return std::isfinite(value) && value >= min && value <= max;
    };
    if (!inRange(settings.intensity, 0.0F, kBloomIntensityMax))
        return BloomFieldIssue::Intensity;
    if (!inRange(settings.threshold, 0.0F, kBloomThresholdMax))
        return BloomFieldIssue::Threshold;
    if (!inRange(settings.softKnee, 0.0F, 1.0F))
        return BloomFieldIssue::SoftKnee;
    if (!inRange(settings.filterRadius, kBloomRadiusMin, kBloomRadiusMax))
        return BloomFieldIssue::FilterRadius;
    return BloomFieldIssue::None;
}

auto BloomIssueMessage(BloomFieldIssue issue) noexcept -> const char* {
    switch (issue) {
    case BloomFieldIssue::None:
        return "";
    case BloomFieldIssue::Intensity:
        return "Set Bloom Intensity between 0 and 4.";
    case BloomFieldIssue::Threshold:
        return "Set Bloom Threshold between 0 and 16.";
    case BloomFieldIssue::SoftKnee:
        return "Set Bloom Soft Knee between 0 and 1.";
    case BloomFieldIssue::FilterRadius:
        return "Set Bloom Filter Radius between 0.25 and 2.";
    }
    return "Invalid Bloom settings.";
}

auto EnvironmentComponent::PhysicalSky() const noexcept -> PhysicalSkySettings {
    return {.skyMode = skyMode,
            .skyIntensity = skyIntensity,
            .skyHaze = skyHaze,
            .skyOzone = skyOzone,
            .skyGroundAlbedo = skyGroundAlbedo,
            .skyShowSunDisk = skyShowSunDisk,
            .skyAerialPerspective = skyAerialPerspective,
            .fogEnabled = fogEnabled,
            .fogDensity = fogDensity,
            .fogHeight = fogHeight,
            .fogHeightFalloff = fogHeightFalloff,
            .fogStartDistance = fogStartDistance,
            .fogMaxOpacity = fogMaxOpacity,
            .fogColor = fogColor,
            .fogSunInscattering = fogSunInscattering,
            .fogVolumetric = fogVolumetric,
            .fogVolumetricDistance = fogVolumetricDistance,
            .fogVolumetricAnisotropy = fogVolumetricAnisotropy,
            .fogVolumetricExtinctionScale = fogVolumetricExtinctionScale};
}

auto ValidatePhysicalSkyFields(const PhysicalSkySettings& settings) noexcept
    -> PhysicalSkyFieldIssue {
    using Issue = PhysicalSkyFieldIssue;
    if (settings.skyMode == SkyMode::Hdri)
        return Issue::None;
    if (settings.skyMode != SkyMode::Physical)
        return Issue::Mode;
    const auto bounded = [](float value, float max) {
        return std::isfinite(value) && value >= 0.0F && value <= max;
    };
    const auto color = [&](math::float3 value, float max) {
        return bounded(value.x, max) && bounded(value.y, max) && bounded(value.z, max);
    };
    if (!bounded(settings.skyIntensity, kSkyIntensityMax))
        return Issue::Intensity;
    if (!bounded(settings.skyHaze, kSkyHazeMax))
        return Issue::Haze;
    if (!bounded(settings.skyOzone, kSkyOzoneMax))
        return Issue::Ozone;
    if (!color(settings.skyGroundAlbedo, kSkyGroundAlbedoMax))
        return Issue::GroundAlbedo;

    return Issue::None;
}

auto PhysicalSkyIssueMessage(PhysicalSkyFieldIssue issue) noexcept -> const char* {
    using Issue = PhysicalSkyFieldIssue;
    switch (issue) {
    case Issue::None:
        return "";
    case Issue::Mode:
        return "Choose HDRI or Physical sky.";
    case Issue::Intensity:
        return "Set Sky Intensity between 0 and 8.";
    case Issue::Haze:
        return "Set Haze between 0 and 4.";
    case Issue::Ozone:
        return "Set Ozone between 0 and 2.";
    case Issue::GroundAlbedo:
        return "Set each Ground Albedo channel between 0 and 0.90.";
    }
    return "Invalid physical sky settings.";
}

auto ValidateFogFields(const PhysicalSkySettings& settings) noexcept -> FogFieldIssue {
    using Issue = FogFieldIssue;
    const auto bounded = [](float value, float maximum) {
        return std::isfinite(value) && value >= 0.0F && value <= maximum;
    };
    if (!bounded(settings.fogDensity, 1.0F))
        return Issue::Density;
    if (!std::isfinite(settings.fogHeight))
        return Issue::Height;
    if (!bounded(settings.fogHeightFalloff, 1.0F))
        return Issue::HeightFalloff;
    if (!std::isfinite(settings.fogStartDistance) || settings.fogStartDistance < 0.0F)
        return Issue::StartDistance;
    if (!bounded(settings.fogMaxOpacity, 1.0F))
        return Issue::MaxOpacity;
    if (!bounded(settings.fogColor.x, 1.0F) || !bounded(settings.fogColor.y, 1.0F) ||
        !bounded(settings.fogColor.z, 1.0F))
        return Issue::Color;
    if (!bounded(settings.fogSunInscattering, 4.0F))
        return Issue::SunInscattering;
    if (!bounded(settings.fogVolumetricDistance, 256.0F) || settings.fogVolumetricDistance < 8.0F)
        return Issue::VolumetricDistance;
    if (!std::isfinite(settings.fogVolumetricAnisotropy) ||
        std::abs(settings.fogVolumetricAnisotropy) > 0.9F)
        return Issue::VolumetricAnisotropy;
    if (!bounded(settings.fogVolumetricExtinctionScale, 8.0F))
        return Issue::VolumetricExtinctionScale;
    return Issue::None;
}

auto FogIssueMessage(FogFieldIssue issue) noexcept -> const char* {
    switch (issue) {
    case FogFieldIssue::None:
        return "";
    case FogFieldIssue::Density:
        return "Set Fog Density between 0 and 1.";
    case FogFieldIssue::Height:
        return "Set a finite Fog Height.";
    case FogFieldIssue::HeightFalloff:
        return "Set Fog Height Falloff between 0 and 1.";
    case FogFieldIssue::StartDistance:
        return "Set a finite, nonnegative Fog Start Distance.";
    case FogFieldIssue::MaxOpacity:
        return "Set Fog Max Opacity between 0 and 1.";
    case FogFieldIssue::Color:
        return "Set each Fog Color channel between 0 and 1.";
    case FogFieldIssue::SunInscattering:
        return "Set Fog Sun Inscattering between 0 and 4.";
    case FogFieldIssue::VolumetricDistance:
        return "Set View Distance between 8 and 256 m.";
    case FogFieldIssue::VolumetricAnisotropy:
        return "Set Anisotropy between -0.9 and 0.9.";
    case FogFieldIssue::VolumetricExtinctionScale:
        return "Set Extinction Scale between 0 and 8.";
    }
    return "Invalid fog settings.";
}

} // namespace duct::scene

DUCT_ASSET_REF_REFLECT(duct::resource::EnvironmentResource)

DUCT_REFLECT_BEGIN_STABLE(duct::scene::EnvironmentComponent, "duct::scene::EnvironmentComponent")
DUCT_REGISTER_ENUM_BEGIN(duct::scene::ExposureMode, "duct::scene::ExposureMode")
DUCT_ENUM_VALUE(duct::scene::ExposureMode, Manual)
DUCT_ENUM_VALUE(duct::scene::ExposureMode, Auto)
DUCT_REGISTER_ENUM_END(registry);
DUCT_REGISTER_ENUM_BEGIN(duct::scene::SkyMode, "duct::scene::SkyMode")
DUCT_ENUM_VALUE(duct::scene::SkyMode, Hdri)
DUCT_ENUM_VALUE(duct::scene::SkyMode, Physical)
DUCT_REGISTER_ENUM_END(registry);
DUCT_PROPERTY(environment, "Environment")
DUCT_PROPERTY(isActive, "Active")
DUCT_VERSION(2)
DUCT_ENUM_PROPERTY(exposureMode, "Exposure Mode", "duct::scene::ExposureMode")
DUCT_PROPERTY(manualEV, "Manual EV")
DUCT_PROPERTY(compensationEV, "Compensation")
DUCT_PROPERTY(minEV, "Min EV")
DUCT_PROPERTY(maxEV, "Max EV")
DUCT_PROPERTY(lowPercent, "Low Percent")
DUCT_PROPERTY(highPercent, "High Percent")
DUCT_PROPERTY(speedUp, "Speed Up")
DUCT_PROPERTY(speedDown, "Speed Down")
DUCT_VERSION(3)
DUCT_PROPERTY(aoEnabled, "Ambient Occlusion")
DUCT_PROPERTY(aoRadius, "Radius")
DUCT_PROPERTY(aoIntensity, "Intensity")
DUCT_VERSION(4)
DUCT_PROPERTY(bloomEnabled, "Bloom")
DUCT_PROPERTY(bloomIntensity, "Intensity")
DUCT_PROPERTY(bloomThreshold, "Threshold")
DUCT_PROPERTY(bloomSoftKnee, "Soft Knee")
DUCT_PROPERTY(bloomFilterRadius, "Filter Radius")
// Schema 5's trailing AA mode moved to project configuration in schema 6.
DUCT_VERSION(7)
DUCT_ENUM_PROPERTY(skyMode, "Sky Mode", "duct::scene::SkyMode")
DUCT_PROPERTY(skyIntensity, "Intensity")
DUCT_PROPERTY(skyHaze, "Haze")
DUCT_PROPERTY(skyOzone, "Ozone")
DUCT_PROPERTY(skyGroundAlbedo, "Ground Albedo")
DUCT_PROPERTY(skyShowSunDisk, "Sun Disk")
DUCT_PROPERTY(skyAerialPerspective, "Aerial Perspective")
DUCT_PROPERTY(fogEnabled, "Fog Enabled")
DUCT_PROPERTY(fogDensity, "Fog Density")
DUCT_PROPERTY(fogHeight, "Fog Height")
DUCT_PROPERTY(fogHeightFalloff, "Fog Height Falloff")
DUCT_PROPERTY(fogStartDistance, "Fog Start Distance")
DUCT_PROPERTY(fogMaxOpacity, "Fog Max Opacity")
DUCT_PROPERTY(fogColor, "Fog Color")
DUCT_PROPERTY(fogSunInscattering, "Fog Sun Inscattering")
DUCT_VERSION(8)
DUCT_PROPERTY(fogVolumetric, "Volumetric")
DUCT_PROPERTY(fogVolumetricDistance, "View Distance")
DUCT_PROPERTY(fogVolumetricAnisotropy, "Anisotropy")
DUCT_PROPERTY(fogVolumetricExtinctionScale, "Extinction Scale")
DUCT_REFLECT_END()
