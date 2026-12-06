#pragma once

#include "engine/core/math/vec3.h"
#include "engine/serialization/reflection_macros.h"

#include <cstdint>
#include <span>
#include <string_view>

namespace duct::scene {

enum class OceanPreset : std::uint8_t { Calm = 0, Breeze = 1, Storm = 2, Custom = 3 };
enum class OceanQuality : std::uint8_t { Low = 0, High = 1, Ultra = 2 };
enum class OceanDebugView : std::uint8_t {
    Final,
    Normal,
    Fresnel,
    Specular,
    Scatter,
    Reflection,
    Foam,
    Lod,
    FoamAged,
    ActiveFoam,
    ResidualFoam,
    LightPath,
    SkyVisibility,
    FoamCoverage,
    SsrHit,
    SsrConfidence,
    WaterlineCoverage,
    MediumTopology
};

// The horizontal surface takes its elevation from the entity's world transform.
struct OceanComponent {
    bool isActive = true;
    OceanPreset preset = OceanPreset::Breeze;
    float seaState = 2.0F;
    float windDirectionDeg = 0.0F;
    float waveScale = 1.0F;
    float choppiness = 1.0F;
    float normalStrength = 1.0F;
    float capillaryStrength = 0.40F;
    float waveOcclusionStrength = 1.0F;

    float swellIntensity = 0.3F;
    float swellDirectionOffsetDeg = 40.0F;
    float swellWavelength = 300.0F;
    float swellGamma = 7.0F;
    float spreadBlend = 0.5F;
    float shortWaveFade = 0.05F;
    float waterDepth = 200.0F;

    math::float3 absorption{0.35F, 0.055F, 0.025F};
    math::float3 waterScatterColor{0.008F, 0.060F, 0.035F};
    float ssrStrength = 1.0F;
    float refractionStrength = 1.0F;
    float causticsStrength = 1.0F;
    float contactFoamWidth = 0.65F;
    float scatteringReach = 12.0F;
    float roughness = 0.23F;
    float sunGlintSharpness = 1.0F;
    float environmentStrength = 1.0F;
    float viewScatterStrength = 0.75F;
    float lightScatterStrength = 2.0F;
    float transmissionStrength = 1.0F;
    math::float3 bubbleColor{0.16F, 0.66F, 0.58F};

    bool foamEnabled = true;
    float foamStrength = 1.35F;
    float foamJacobianThreshold = 0.88F;
    float foamCurvFull = 0.35F;
    float foamFreshDecay = 1.5F;
    float foamOldDecay = 0.16F;
    float foamAgingTransfer = 0.55F;
    float foamDiffusion = 0.10F;
    math::float3 foamColor{0.82F, 0.84F, 0.85F};
    float foamOldColorScale = 0.88F;
    float foamNormalStrength = 0.25F;
    float langmuirStrength = 1.0F;
    float spindriftStrength = 1.0F;

    OceanQuality quality = OceanQuality::High;
    float timeScale = 1.0F;
    float repeatTime = 200.0F;
    std::int32_t seed = 1;
    float fadeDistanceScale = 1.0F;
    float lodDistanceFactor = 8.0F;
    float lodAltitudeBlend = 1.0F;
    OceanDebugView debugView = OceanDebugView::Final;

    DUCT_REFLECT()
};

struct OceanScalarField {
    float OceanComponent::* member;
    std::string_view name;
    std::string_view label;
    float minimum;
    float maximum;
};

enum class OceanFieldIssue : std::uint8_t { None, Preset, Quality, ScalarRange, Color, DebugView };

[[nodiscard]] auto OceanScalarFields() noexcept -> std::span<const OceanScalarField>;
void ApplyOceanPreset(OceanComponent& ocean, OceanPreset preset) noexcept;
[[nodiscard]] auto ValidateOceanFields(const OceanComponent& ocean) noexcept -> OceanFieldIssue;
[[nodiscard]] auto OceanIssueMessage(OceanFieldIssue issue) noexcept -> std::string_view;
[[nodiscard]] auto OceanResolution(OceanQuality quality) noexcept -> std::uint32_t;

} // namespace duct::scene
