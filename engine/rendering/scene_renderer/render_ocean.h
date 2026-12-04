#pragma once

#include "engine/core/math/geometry.h"
#include "engine/scene/components/ocean.h"
#include "engine/scene/components/scene_id.h"

namespace duct::scene_renderer {

struct RenderOceanData {
    bool hasOcean = false;
    scene::OceanComponent settings{};
    float seaLevel = 0.0F;
    core::SceneEntityId sourceEntity{};
};

// The coarser contact field covers the 256 m foam domain; its grid snaps by at most 16 m.
inline constexpr float kOceanContactDomain = 256.0F;
inline constexpr float kOceanContactSnap = 16.0F;

// Contact geometry crosses the still-water plane. Meshes wholly above or below it do not touch
// the water: a deck or roof above the sea is not a solid at the waterline.
[[nodiscard]] inline auto OceanContactVolume(math::float3 eye, float waterY) noexcept
    -> math::AABB {
    constexpr float half = 0.5F * kOceanContactDomain + kOceanContactSnap;
    return {{eye.x - half, waterY, eye.z - half}, {eye.x + half, waterY, eye.z + half}};
}

} // namespace duct::scene_renderer
