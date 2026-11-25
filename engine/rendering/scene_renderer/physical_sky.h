#pragma once

#include "engine/rendering/scene_renderer/render_lighting.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/light.h"

#include <vector>

namespace duct::scene_renderer {

inline constexpr std::uint32_t kPhysicalSkyBakeAlgorithm = 1;
inline constexpr math::float3 kPhysicalSkyFallbackSunDirection{0.5F, 0.866025404F, 0.0F};

struct PhysicalSun {
    math::float3 direction{};
    math::float3 irradiance{};
    math::float3 transmission{};
    float diameter = 0.0F;
    float visibility = 0.0F;
    bool fallback = false;
};

[[nodiscard]] auto ResolvePhysicalSun(const scene::PhysicalSkySettings& sky,
                                      const RenderLightingData& lighting) noexcept -> PhysicalSun;

void ApplyAtmosphericSun(RenderLightingData& lighting, const PhysicalSun& sun) noexcept;

// Scene-linear, disk-free radiance at the 2 m reference height, in RHI cube order.
[[nodiscard]] auto BuildPhysicalSkyCube(const scene::PhysicalSkySettings& sky,
                                        const PhysicalSun& sun, unsigned side)
    -> std::vector<math::float3>;

template <class Bytes>
void AppendPhysicalSkyBakeInputs(Bytes& bytes, const scene::PhysicalSkySettings& sky,
                                 const RenderLightingData& lighting) {
    bytes.Text("physical atmosphere");
    bytes.Number(kPhysicalSkyBakeAlgorithm);
    bytes.Float(sky.skyIntensity);
    bytes.Float(sky.skyHaze);
    bytes.Float(sky.skyOzone);
    bytes.Vector(sky.skyGroundAlbedo);
    const bool fallback = !lighting.hasDirectionalLight;
    bytes.Number(fallback);
    bytes.Vector(fallback ? kPhysicalSkyFallbackSunDirection : lighting.directionTowardLight);
    bytes.Vector(fallback ? math::float3{1.0F, 1.0F, 1.0F} : lighting.color);
    bytes.Float(fallback ? 1.0F : lighting.intensity);
    bytes.Float(fallback ? scene::kDirectionalLightDefaultAngularDiameter
                         : lighting.angularDiameter);
}

} // namespace duct::scene_renderer
