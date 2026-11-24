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

auto EnvironmentComponent::AntiAliasing() const noexcept -> AntiAliasingSettings {
    return {.mode = antiAliasing};
}

auto ValidateAntiAliasingFields(AntiAliasingSettings settings) noexcept -> AntiAliasingFieldIssue {
    return settings.mode == AntiAliasingMode::Off || settings.mode == AntiAliasingMode::TAA
               ? AntiAliasingFieldIssue::None
               : AntiAliasingFieldIssue::Mode;
}

auto AntiAliasingIssueMessage(AntiAliasingFieldIssue issue) noexcept -> const char* {
    return issue == AntiAliasingFieldIssue::None ? "" : "Choose Off or TAA for Anti-Aliasing.";
}

} // namespace duct::scene

DUCT_ASSET_REF_REFLECT(duct::resource::EnvironmentResource)

DUCT_REFLECT_BEGIN_STABLE(duct::scene::EnvironmentComponent, "duct::scene::EnvironmentComponent")
DUCT_REGISTER_ENUM_BEGIN(duct::scene::ExposureMode, "duct::scene::ExposureMode")
DUCT_ENUM_VALUE(duct::scene::ExposureMode, Manual)
DUCT_ENUM_VALUE(duct::scene::ExposureMode, Auto)
DUCT_REGISTER_ENUM_END(registry);
DUCT_REGISTER_ENUM_BEGIN(duct::scene::AntiAliasingMode, "duct::scene::AntiAliasingMode")
DUCT_ENUM_VALUE(duct::scene::AntiAliasingMode, Off)
DUCT_ENUM_VALUE(duct::scene::AntiAliasingMode, TAA)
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
DUCT_VERSION(5)
DUCT_ENUM_PROPERTY(antiAliasing, "Anti-Aliasing", "duct::scene::AntiAliasingMode")
DUCT_REFLECT_END()
