#pragma once

#include "engine/core/math/vec3.h"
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

enum class SkyMode : std::uint8_t { Hdri = 0, Physical = 1 };

inline constexpr float kSkyIntensityMax = 8.0F;
inline constexpr float kSkyHazeMax = 4.0F;
inline constexpr float kSkyOzoneMax = 2.0F;
inline constexpr float kSkyGroundAlbedoMax = 0.90F;

struct PhysicalSkySettings {
    SkyMode skyMode = SkyMode::Hdri;
    float skyIntensity = 1.0F;
    float skyHaze = 1.0F;
    float skyOzone = 1.0F;
    math::float3 skyGroundAlbedo{0.20F, 0.20F, 0.20F};
    bool skyShowSunDisk = true;
    bool skyAerialPerspective = true;
    bool fogEnabled = false;
    float fogDensity = 0.005F;
    float fogHeight = 0.0F;
    float fogHeightFalloff = 0.01F;
    float fogStartDistance = 0.0F;
    float fogMaxOpacity = 1.0F;
    math::float3 fogColor{0.5F, 0.6F, 0.7F};
    float fogSunInscattering = 0.5F;
    bool fogVolumetric = false;
    float fogVolumetricDistance = 64.0F;
    float fogVolumetricAnisotropy = 0.6F;
    float fogVolumetricExtinctionScale = 1.0F;
    auto operator==(const PhysicalSkySettings&) const -> bool = default;
};

inline constexpr PhysicalSkySettings kDefaultPhysicalSkySettings{};

enum class PhysicalSkyFieldIssue : std::uint8_t {
    None,
    Mode,
    Intensity,
    Haze,
    Ozone,
    GroundAlbedo
};

enum class FogFieldIssue : std::uint8_t {
    None,
    Density,
    Height,
    HeightFalloff,
    StartDistance,
    MaxOpacity,
    Color,
    SunInscattering,
    VolumetricDistance,
    VolumetricAnisotropy,
    VolumetricExtinctionScale
};

[[nodiscard]] auto ValidatePhysicalSkyFields(const PhysicalSkySettings& settings) noexcept
    -> PhysicalSkyFieldIssue;
[[nodiscard]] auto PhysicalSkyIssueMessage(PhysicalSkyFieldIssue issue) noexcept -> const char*;
[[nodiscard]] auto ValidateFogFields(const PhysicalSkySettings& settings) noexcept -> FogFieldIssue;
[[nodiscard]] auto FogIssueMessage(FogFieldIssue issue) noexcept -> const char*;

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

    SkyMode skyMode = kDefaultPhysicalSkySettings.skyMode;
    float skyIntensity = kDefaultPhysicalSkySettings.skyIntensity;
    float skyHaze = kDefaultPhysicalSkySettings.skyHaze;
    float skyOzone = kDefaultPhysicalSkySettings.skyOzone;
    math::float3 skyGroundAlbedo = kDefaultPhysicalSkySettings.skyGroundAlbedo;
    bool skyShowSunDisk = kDefaultPhysicalSkySettings.skyShowSunDisk;
    bool skyAerialPerspective = kDefaultPhysicalSkySettings.skyAerialPerspective;
    bool fogEnabled = kDefaultPhysicalSkySettings.fogEnabled;
    float fogDensity = kDefaultPhysicalSkySettings.fogDensity;
    float fogHeight = kDefaultPhysicalSkySettings.fogHeight;
    float fogHeightFalloff = kDefaultPhysicalSkySettings.fogHeightFalloff;
    float fogStartDistance = kDefaultPhysicalSkySettings.fogStartDistance;
    float fogMaxOpacity = kDefaultPhysicalSkySettings.fogMaxOpacity;
    math::float3 fogColor = kDefaultPhysicalSkySettings.fogColor;
    float fogSunInscattering = kDefaultPhysicalSkySettings.fogSunInscattering;
    bool fogVolumetric = kDefaultPhysicalSkySettings.fogVolumetric;
    float fogVolumetricDistance = kDefaultPhysicalSkySettings.fogVolumetricDistance;
    float fogVolumetricAnisotropy = kDefaultPhysicalSkySettings.fogVolumetricAnisotropy;
    float fogVolumetricExtinctionScale = kDefaultPhysicalSkySettings.fogVolumetricExtinctionScale;

    [[nodiscard]] auto PhysicalSky() const noexcept -> PhysicalSkySettings;
    [[nodiscard]] auto Bloom() const noexcept -> BloomSettings;
    [[nodiscard]] auto Exposure() const noexcept -> ExposureSettings;
    [[nodiscard]] auto AmbientOcclusion() const noexcept -> AmbientOcclusionSettings;

    DUCT_REFLECT()
};

} // namespace duct::scene
