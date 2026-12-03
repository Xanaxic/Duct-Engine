#include "engine/rendering/scene_renderer/physical_sky.h"

#include "engine/rendering/scene_renderer/physical_atmosphere_shared.h"

#include <span>

namespace duct::scene_renderer::atmosphere {
namespace {

constexpr unsigned kTauWidth = 256, kTauHeight = 64, kMultiSize = 32;

auto Sample(std::span<const AtmosVec> values, unsigned width, unsigned height, float u, float v)
    -> AtmosVec {
    const float x = clamp(u, 0.0F, 1.0F) * float(width - 1),
                y = clamp(v, 0.0F, 1.0F) * float(height - 1);
    const auto i = static_cast<unsigned>(x), j = static_cast<unsigned>(y);
    const auto nextX = min(i + 1, width - 1), nextY = min(j + 1, height - 1);
    const float a = x - float(i), b = y - float(j);
    const auto top = values[j * width + i] * (1.0F - a) + values[j * width + nextX] * a;
    const auto bottom = values[nextY * width + i] * (1.0F - a) + values[nextY * width + nextX] * a;
    return top * (1.0F - b) + bottom * b;
}

} // namespace

struct AtmosLookup {
    std::span<const AtmosVec> tau, multiple;
};

inline auto AtmosReadTau(AtmosLookup lookup, float x, float y) -> AtmosVec {
    return Sample(lookup.tau, kTauWidth, kTauHeight, x, y);
}

inline auto AtmosReadMultiple(AtmosLookup lookup, float x, float y) -> AtmosVec {
    return Sample(lookup.multiple, kMultiSize, kMultiSize, x, y);
}

} // namespace duct::scene_renderer::atmosphere

#include "engine/rendering/scene_renderer/physical_atmosphere_scatter.inl"

namespace duct::scene_renderer {
namespace {
using namespace atmosphere;
auto Medium(const scene::PhysicalSkySettings& sky) -> AtmosMedium {
    return {sky.skyHaze, sky.skyOzone, sky.skyGroundAlbedo};
}
} // namespace

auto ResolvePhysicalSun(const scene::PhysicalSkySettings& sky,
                        const RenderLightingData& lighting) noexcept -> PhysicalSun {
    using namespace atmosphere;
    // Hiding the editor light removes the direct sun and disk, but keeps
    // the atmosphere illuminated by the same authored sun.
    const bool fallback = !lighting.hasDirectionalLight && !lighting.directionalLightHidden;
    const math::float3 direction =
        fallback ? kPhysicalSkyFallbackSunDirection : lighting.directionTowardLight;
    const auto source =
        fallback ? math::float3{1.0F, 1.0F, 1.0F} : lighting.color * lighting.intensity;
    const auto diameter = lighting.directionalLightHidden ? 0.0F
                          : fallback ? scene::kDirectionalLightDefaultAngularDiameter
                                     : lighting.angularDiameter;
    const float mu = max(direction.y, AtmosHorizon(kReferenceHeightKm));
    return {direction,
            source * kSunCalibration,
            AtmosExpNegative(AtmosOpticalDepth(Medium(sky), kReferenceHeightKm, mu)),
            diameter,
            AtmosDiskVisibility(direction.y, diameter * 0.5F),
            fallback || lighting.directionalLightHidden};
}

void ApplyAtmosphericSun(RenderLightingData& lighting, const PhysicalSun& sun) noexcept {
    if (!sun.fallback) {
        lighting.color = atmosphere::AtmosProduct(sun.irradiance, sun.transmission);
        lighting.intensity = sun.visibility;
    }
}

auto BuildPhysicalSkyCube(const scene::PhysicalSkySettings& sky, const PhysicalSun& sun,
                          unsigned side) -> std::vector<math::float3> {
    using namespace atmosphere;
    const auto medium = Medium(sky);
    std::vector<math::float3> tau(kTauWidth * kTauHeight), multi(kMultiSize * kMultiSize);
    for (unsigned y = 0; y < kTauHeight; ++y) {
        const float h = AtmosTauHeight(float(y) / float(kTauHeight - 1));
        for (unsigned x = 0; x < kTauWidth; ++x)
            tau[y * kTauWidth + x] =
                AtmosOpticalDepth(medium, h, AtmosTauMu(h, float(x) / float(kTauWidth - 1)));
    }
    const AtmosLookup lookup{tau, multi};
    for (unsigned y = 0; y < kMultiSize; ++y)
        for (unsigned x = 0; x < kMultiSize; ++x)
            multi[y * kMultiSize + x] = AtmosMultipleScattering(
                medium, lookup, kAtmosphereKm * float(y) / float(kMultiSize - 1),
                2.0F * float(x) / float(kMultiSize - 1) - 1.0F);

    std::vector<math::float3> result;
    result.reserve(6 * side * side);
    const auto source = sun.irradiance * sky.skyIntensity;
    for (unsigned face = 0; face < 6; ++face)
        for (unsigned y = 0; y < side; ++y)
            for (unsigned x = 0; x < side; ++x) {
                const auto ray =
                    AtmosCubeDirection(face, 2.F * (float(x) + .5F) / float(side) - 1.F,
                                       2.F * (float(y) + .5F) / float(side) - 1.F);
                result.push_back(
                    AtmosProduct(source, AtmosIntegrate(medium, lookup, kReferenceHeightKm, ray,
                                                        sun.direction, 32, false)
                                             .light));
            }
    return result;
}

} // namespace duct::scene_renderer
