#pragma once

#include "engine/resource/resource_ref.h"
#include "engine/serialization/reflection_macros.h"

#include <cstdint>

namespace duct::resource {
class EnvironmentResource;
} // namespace duct::resource

namespace duct::scene {

enum class ExposureMode : std::uint8_t { Manual = 0, Auto = 1 };

inline constexpr float kExposureEVLimit = 24.0F;
inline constexpr float kExposureCompensationLimit = 8.0F;
inline constexpr float kExposureSpeedMin = 0.1F;
inline constexpr float kExposureSpeedMax = 16.0F;

struct ExposureSettings {
    ExposureMode exposureMode = ExposureMode::Manual;
    float manualEV = 0.0F;
    float compensationEV = 0.0F;
    float minEV = -16.0F;
    float maxEV = 24.0F;
    float lowPercent = 5.0F; // Percent, not a fraction.
    float highPercent = 90.0F;
    float speedUp = 3.0F; // Half-lives per second.
    float speedDown = 1.0F;

    auto operator==(const ExposureSettings&) const -> bool = default;
};

inline constexpr ExposureSettings kDefaultExposureSettings{};

enum class ExposureFieldIssue : std::uint8_t {
    None,
    Mode,
    ManualEV,
    Compensation,
    EVRange,
    Percentiles,
    Speed
};

[[nodiscard]] auto ValidateExposureFields(const ExposureSettings& settings) noexcept
    -> ExposureFieldIssue;
// Input must be finite and in [0, 100].
[[nodiscard]] auto ExposurePercentToBasisPoints(float percent) noexcept -> std::uint32_t;
[[nodiscard]] auto ExposureIssueMessage(ExposureFieldIssue issue) noexcept -> const char*;
[[nodiscard]] auto ComputeExposureMultiplier(float baseEV, float compensationEV) noexcept -> float;

inline constexpr float kAORadiusMin = 0.05F;
inline constexpr float kAORadiusMax = 1.0F;

struct AmbientOcclusionSettings {
    bool enabled = true;
    float radius = 0.45F;
    float intensity = 1.0F;
};

inline constexpr AmbientOcclusionSettings kDefaultAmbientOcclusionSettings{};

enum class AmbientOcclusionFieldIssue : std::uint8_t { None, Radius, Intensity };

[[nodiscard]] auto ValidateAmbientOcclusionFields(const AmbientOcclusionSettings& settings) noexcept
    -> AmbientOcclusionFieldIssue;
[[nodiscard]] auto AmbientOcclusionIssueMessage(AmbientOcclusionFieldIssue issue) noexcept -> const
    char*;

inline constexpr float kBloomIntensityMax = 4.0F;
inline constexpr float kBloomThresholdMax = 16.0F;
inline constexpr float kBloomRadiusMin = 0.25F;
inline constexpr float kBloomRadiusMax = 2.0F;

struct BloomSettings {
    bool enabled = false;
    float intensity = 0.08F;
    float threshold = 1.0F;
    float softKnee = 0.5F;
    float filterRadius = 1.0F;

    auto operator==(const BloomSettings&) const -> bool = default;
};

inline constexpr BloomSettings kDefaultBloomSettings{};

enum class BloomFieldIssue : std::uint8_t { None, Intensity, Threshold, SoftKnee, FilterRadius };

[[nodiscard]] auto ValidateBloomFields(const BloomSettings& settings) noexcept -> BloomFieldIssue;
[[nodiscard]] auto BloomIssueMessage(BloomFieldIssue issue) noexcept -> const char*;

enum class AntiAliasingMode : std::uint8_t { Off = 0, TAA = 1 };

struct AntiAliasingSettings {
    AntiAliasingMode mode = AntiAliasingMode::Off;
};

enum class AntiAliasingFieldIssue : std::uint8_t { None, Mode };

[[nodiscard]] auto ValidateAntiAliasingFields(AntiAliasingSettings settings) noexcept
    -> AntiAliasingFieldIssue;
[[nodiscard]] auto AntiAliasingIssueMessage(AntiAliasingFieldIssue issue) noexcept -> const char*;

struct EnvironmentComponent {
    duct::resource::Ref<duct::resource::EnvironmentResource> environment;
    bool isActive = true;
    ExposureMode exposureMode = kDefaultExposureSettings.exposureMode;
    float manualEV = kDefaultExposureSettings.manualEV;
    float compensationEV = kDefaultExposureSettings.compensationEV;
    float minEV = kDefaultExposureSettings.minEV;
    float maxEV = kDefaultExposureSettings.maxEV;
    float lowPercent = kDefaultExposureSettings.lowPercent;
    float highPercent = kDefaultExposureSettings.highPercent;
    float speedUp = kDefaultExposureSettings.speedUp;
    float speedDown = kDefaultExposureSettings.speedDown;
    bool aoEnabled = kDefaultAmbientOcclusionSettings.enabled;
    float aoRadius = kDefaultAmbientOcclusionSettings.radius;
    float aoIntensity = kDefaultAmbientOcclusionSettings.intensity;

    bool bloomEnabled = kDefaultBloomSettings.enabled;
    float bloomIntensity = kDefaultBloomSettings.intensity;
    float bloomThreshold = kDefaultBloomSettings.threshold;
    float bloomSoftKnee = kDefaultBloomSettings.softKnee;
    float bloomFilterRadius = kDefaultBloomSettings.filterRadius;
    AntiAliasingMode antiAliasing = AntiAliasingMode::Off;

    [[nodiscard]] auto AntiAliasing() const noexcept -> AntiAliasingSettings;
    [[nodiscard]] auto Bloom() const noexcept -> BloomSettings;
    [[nodiscard]] auto Exposure() const noexcept -> ExposureSettings;
    [[nodiscard]] auto AmbientOcclusion() const noexcept -> AmbientOcclusionSettings;

    DUCT_REFLECT()
};

} // namespace duct::scene
