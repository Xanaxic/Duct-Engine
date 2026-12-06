#include "ocean.h"

#include "engine/core/math/epsilon.h"

#include <array>
#include <cmath>

DUCT_REFLECT_BEGIN_STABLE(duct::scene::OceanComponent, "duct::scene::OceanComponent")
DUCT_REGISTER_ENUM_BEGIN(duct::scene::OceanPreset, "duct::scene::OceanPreset")
DUCT_ENUM_VALUE(duct::scene::OceanPreset, Calm)
DUCT_ENUM_VALUE(duct::scene::OceanPreset, Breeze)
DUCT_ENUM_VALUE(duct::scene::OceanPreset, Storm)
DUCT_ENUM_VALUE(duct::scene::OceanPreset, Custom)
DUCT_REGISTER_ENUM_END(registry);
DUCT_REGISTER_ENUM_BEGIN(duct::scene::OceanQuality, "duct::scene::OceanQuality")
DUCT_ENUM_VALUE(duct::scene::OceanQuality, Low)
DUCT_ENUM_VALUE(duct::scene::OceanQuality, High)
DUCT_ENUM_VALUE(duct::scene::OceanQuality, Ultra)
DUCT_REGISTER_ENUM_END(registry);
DUCT_REGISTER_ENUM_BEGIN(duct::scene::OceanDebugView, "duct::scene::OceanDebugView")
DUCT_ENUM_VALUE(duct::scene::OceanDebugView, Final)
DUCT_ENUM_VALUE(duct::scene::OceanDebugView, Normal)
DUCT_ENUM_VALUE(duct::scene::OceanDebugView, Fresnel)
DUCT_ENUM_VALUE(duct::scene::OceanDebugView, Specular)
DUCT_ENUM_VALUE(duct::scene::OceanDebugView, Scatter)
DUCT_ENUM_VALUE(duct::scene::OceanDebugView, Reflection)
DUCT_ENUM_VALUE(duct::scene::OceanDebugView, Foam)
DUCT_ENUM_VALUE(duct::scene::OceanDebugView, Lod)
DUCT_ENUM_VALUE(duct::scene::OceanDebugView, FoamAged)
DUCT_ENUM_VALUE(duct::scene::OceanDebugView, ActiveFoam)
DUCT_ENUM_VALUE(duct::scene::OceanDebugView, ResidualFoam)
DUCT_ENUM_VALUE(duct::scene::OceanDebugView, LightPath)
DUCT_ENUM_VALUE(duct::scene::OceanDebugView, SkyVisibility)
DUCT_ENUM_VALUE(duct::scene::OceanDebugView, FoamCoverage)
DUCT_ENUM_VALUE(duct::scene::OceanDebugView, SsrHit)
DUCT_ENUM_VALUE(duct::scene::OceanDebugView, SsrConfidence)
DUCT_ENUM_VALUE(duct::scene::OceanDebugView, WaterlineCoverage)
DUCT_ENUM_VALUE(duct::scene::OceanDebugView, MediumTopology)
DUCT_REGISTER_ENUM_END(registry);
DUCT_PROPERTY(isActive, "Active")
DUCT_ENUM_PROPERTY(preset, "Preset", "duct::scene::OceanPreset")
DUCT_PROPERTY(seaState, "Sea State")
DUCT_PROPERTY(windDirectionDeg, "Wind Direction")
DUCT_PROPERTY(waveScale, "Wave Scale")
DUCT_PROPERTY(choppiness, "Choppiness")
DUCT_PROPERTY(normalStrength, "Normal Strength")
DUCT_PROPERTY(swellIntensity, "Swell Intensity")
DUCT_PROPERTY(swellDirectionOffsetDeg, "Swell Direction")
DUCT_PROPERTY(swellWavelength, "Swell Wavelength")
DUCT_PROPERTY(swellGamma, "Swell Gamma")
DUCT_PROPERTY(spreadBlend, "Spread Blend")
DUCT_PROPERTY(shortWaveFade, "Short Wave Fade")
DUCT_PROPERTY(waterDepth, "Water Depth")
DUCT_PROPERTY(absorption, "Absorption")
DUCT_PROPERTY(waterScatterColor, "Scatter Color")
DUCT_PROPERTY(scatteringReach, "Scattering Reach")
DUCT_PROPERTY(roughness, "Reflection Roughness")
DUCT_PROPERTY(sunGlintSharpness, "Sun Glint Sharp")
DUCT_PROPERTY(environmentStrength, "Env Reflection")
DUCT_PROPERTY(viewScatterStrength, "View Scatter")
DUCT_PROPERTY(lightScatterStrength, "Light Scatter")
DUCT_PROPERTY(transmissionStrength, "Sun Through Water")
DUCT_PROPERTY(bubbleColor, "Bubble Color")
DUCT_PROPERTY(foamEnabled, "Generate Foam")
DUCT_PROPERTY(foamStrength, "Foam Strength")
DUCT_PROPERTY(foamJacobianThreshold, "Band Width")
DUCT_PROPERTY(foamCurvFull, "Crest Focus")
DUCT_PROPERTY(foamFreshDecay, "Fresh Decay")
DUCT_PROPERTY(foamOldDecay, "Old Decay")
DUCT_PROPERTY(foamAgingTransfer, "Aging Transfer")
DUCT_PROPERTY(foamDiffusion, "Diffusion")
DUCT_PROPERTY(foamColor, "Foam Color")
DUCT_PROPERTY(foamOldColorScale, "Old Foam Tint")
DUCT_PROPERTY(foamNormalStrength, "Foam Grain")
DUCT_ENUM_PROPERTY(quality, "Quality", "duct::scene::OceanQuality")
DUCT_PROPERTY(timeScale, "Time Scale")
DUCT_PROPERTY(repeatTime, "Repeat Time")
DUCT_PROPERTY(seed, "Seed")
DUCT_PROPERTY(fadeDistanceScale, "Fade Distance Scale")
DUCT_PROPERTY(lodDistanceFactor, "LOD Distance Factor")
DUCT_PROPERTY(lodAltitudeBlend, "Altitude Blend")
DUCT_ENUM_PROPERTY(debugView, "Shading Debug", "duct::scene::OceanDebugView")
DUCT_VERSION(2)
DUCT_PROPERTY(capillaryStrength, "Capillary Strength")
DUCT_PROPERTY(waveOcclusionStrength, "Wave Occlusion")
DUCT_VERSION(3)
DUCT_PROPERTY(langmuirStrength, "Langmuir Strength")
DUCT_PROPERTY(spindriftStrength, "Spindrift Strength")
DUCT_VERSION(4)
DUCT_PROPERTY(refractionStrength, "Refraction Strength")
DUCT_PROPERTY(causticsStrength, "Caustics Strength")
DUCT_PROPERTY(contactFoamWidth, "Contact Foam Width")
DUCT_VERSION(5)
DUCT_PROPERTY(ssrStrength, "Screen-Space Reflections")
DUCT_REFLECT_END()

namespace duct::scene {
namespace {

constexpr std::array kScalarFields{
    OceanScalarField{&OceanComponent::seaState, "seaState", "Sea State", 0, 10},
    OceanScalarField{&OceanComponent::windDirectionDeg, "windDirectionDeg", "Wind Direction", 0,
                     360},
    OceanScalarField{&OceanComponent::waveScale, "waveScale", "Wave Scale", 0.5F, 3},
    OceanScalarField{&OceanComponent::choppiness, "choppiness", "Choppiness", 0, 2},
    OceanScalarField{&OceanComponent::normalStrength, "normalStrength", "Normal Strength", 0, 3},
    OceanScalarField{&OceanComponent::capillaryStrength, "capillaryStrength", "Capillary Strength",
                     0, 2},
    OceanScalarField{&OceanComponent::waveOcclusionStrength, "waveOcclusionStrength",
                     "Wave Occlusion", 0, 1},
    OceanScalarField{&OceanComponent::swellIntensity, "swellIntensity", "Swell Intensity", 0, 1},
    OceanScalarField{&OceanComponent::swellDirectionOffsetDeg, "swellDirectionOffsetDeg",
                     "Swell Direction", -180, 180},
    OceanScalarField{&OceanComponent::swellWavelength, "swellWavelength", "Swell Wavelength", 150,
                     1500},
    OceanScalarField{&OceanComponent::swellGamma, "swellGamma", "Swell Gamma", 1, 7},
    OceanScalarField{&OceanComponent::spreadBlend, "spreadBlend", "Spread Blend", 0, 1},
    OceanScalarField{&OceanComponent::shortWaveFade, "shortWaveFade", "Short Wave Fade", 0, 0.5F},
    OceanScalarField{&OceanComponent::waterDepth, "waterDepth", "Water Depth", 5, 500},
    OceanScalarField{&OceanComponent::scatteringReach, "scatteringReach", "Scattering Reach", 1,
                     40},
    OceanScalarField{&OceanComponent::ssrStrength, "ssrStrength", "Screen-Space Reflections", 0, 1},
    OceanScalarField{&OceanComponent::refractionStrength, "refractionStrength",
                     "Refraction Strength", 0, 1},
    OceanScalarField{&OceanComponent::causticsStrength, "causticsStrength", "Caustics Strength", 0,
                     2},
    OceanScalarField{&OceanComponent::contactFoamWidth, "contactFoamWidth", "Contact Foam Width", 0,
                     3},
    OceanScalarField{&OceanComponent::roughness, "roughness", "Reflection Roughness", 0.01F, 1},
    OceanScalarField{&OceanComponent::sunGlintSharpness, "sunGlintSharpness", "Sun Glint Sharp",
                     0.25F, 3},
    OceanScalarField{&OceanComponent::environmentStrength, "environmentStrength", "Env Reflection",
                     0, 2},
    OceanScalarField{&OceanComponent::viewScatterStrength, "viewScatterStrength", "View Scatter", 0,
                     3},
    OceanScalarField{&OceanComponent::lightScatterStrength, "lightScatterStrength", "Light Scatter",
                     0, 4},
    OceanScalarField{&OceanComponent::transmissionStrength, "transmissionStrength",
                     "Sun Through Water", 0, 5},
    OceanScalarField{&OceanComponent::foamStrength, "foamStrength", "Foam Strength", 0, 2},
    OceanScalarField{&OceanComponent::foamJacobianThreshold, "foamJacobianThreshold", "Band Width",
                     0.5F, 1},
    OceanScalarField{&OceanComponent::foamCurvFull, "foamCurvFull", "Crest Focus", 0.05F, 0.6F},
    OceanScalarField{&OceanComponent::foamFreshDecay, "foamFreshDecay", "Fresh Decay", 0.5F, 10},
    OceanScalarField{&OceanComponent::foamOldDecay, "foamOldDecay", "Old Decay", 0.02F, 3},
    OceanScalarField{&OceanComponent::langmuirStrength, "langmuirStrength", "Langmuir Strength", 0,
                     2},
    OceanScalarField{&OceanComponent::spindriftStrength, "spindriftStrength", "Spindrift Strength",
                     0, 2},
    OceanScalarField{&OceanComponent::foamAgingTransfer, "foamAgingTransfer", "Aging Transfer",
                     0.1F, 2},
    OceanScalarField{&OceanComponent::foamDiffusion, "foamDiffusion", "Diffusion", 0, 0.2F},
    OceanScalarField{&OceanComponent::foamOldColorScale, "foamOldColorScale", "Old Foam Tint", 0.2F,
                     1},
    OceanScalarField{&OceanComponent::foamNormalStrength, "foamNormalStrength", "Foam Grain", 0, 1},
    OceanScalarField{&OceanComponent::timeScale, "timeScale", "Time Scale", 0, 4},
    OceanScalarField{&OceanComponent::repeatTime, "repeatTime", "Repeat Time", 30, 600},
    OceanScalarField{&OceanComponent::fadeDistanceScale, "fadeDistanceScale", "Fade Distance Scale",
                     0.25F, 4},
    OceanScalarField{&OceanComponent::lodDistanceFactor, "lodDistanceFactor", "LOD Distance Factor",
                     2, 32},
    OceanScalarField{&OceanComponent::lodAltitudeBlend, "lodAltitudeBlend", "Altitude Blend", 0, 1},
};

} // namespace

auto OceanScalarFields() noexcept -> std::span<const OceanScalarField> {
    return kScalarFields;
}

void ApplyOceanPreset(OceanComponent& ocean, OceanPreset preset) noexcept {
    if (preset > OceanPreset::Custom)
        return;
    ocean.preset = preset;
    switch (preset) {
    case OceanPreset::Calm:
        ocean.seaState = 0.5F;
        break;
    case OceanPreset::Breeze:
        ocean.seaState = 2.0F;
        break;
    case OceanPreset::Storm:
        ocean.seaState = 7.0F;
        break;
    case OceanPreset::Custom:
        break;
    }
}

auto ValidateOceanFields(const OceanComponent& ocean) noexcept -> OceanFieldIssue {
    if (ocean.preset > OceanPreset::Custom)
        return OceanFieldIssue::Preset;
    if (ocean.debugView > OceanDebugView::MediumTopology)
        return OceanFieldIssue::DebugView;
    if (OceanResolution(ocean.quality) == 0)
        return OceanFieldIssue::Quality;
    for (const auto& field : kScalarFields) {
        const float value = ocean.*field.member;
        if (!std::isfinite(value) || value < field.minimum || value > field.maximum)
            return OceanFieldIssue::ScalarRange;
    }
    const auto validColor = [](math::float3 color) {
        return math::IsFinite(color) && color.x >= 0 && color.y >= 0 && color.z >= 0;
    };
    if (!validColor(ocean.absorption) || !validColor(ocean.waterScatterColor) ||
        !validColor(ocean.bubbleColor) || !validColor(ocean.foamColor))
        return OceanFieldIssue::Color;
    return OceanFieldIssue::None;
}

auto OceanIssueMessage(OceanFieldIssue issue) noexcept -> std::string_view {
    switch (issue) {
    case OceanFieldIssue::None:
        return {};
    case OceanFieldIssue::Preset:
        return "Invalid Ocean preset";
    case OceanFieldIssue::Quality:
        return "Invalid Ocean quality";
    case OceanFieldIssue::DebugView:
        return "Invalid Ocean shading debug view";
    case OceanFieldIssue::ScalarRange:
        return "Ocean value outside its allowed range";
    case OceanFieldIssue::Color:
        return "Ocean colors must be finite non-negative linear RGB";
    }
    return "Invalid Ocean settings";
}

auto OceanResolution(OceanQuality quality) noexcept -> std::uint32_t {
    switch (quality) {
    case OceanQuality::Low:
        return 256;
    case OceanQuality::High:
        return 512;
    case OceanQuality::Ultra:
        return 1024;
    }
    return 0;
}

} // namespace duct::scene
