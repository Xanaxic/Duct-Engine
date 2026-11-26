#pragma once

#include "engine/core/error/result.h"
#include "engine/scene/scene_lightmaps.h"

#include <span>
#include <string_view>

namespace duct::editor {

inline constexpr std::uint32_t kLightmapChartGuard = 2;
inline constexpr std::uint32_t kLightmapPageHalo = 1;
inline constexpr std::uint32_t kLightmapWorkHalo = 16;

struct LightmapAtlasLimits {
    std::uint32_t dimension;
    std::uint32_t layers;
};

struct PackedLightmapReceiver {
    core::SceneEntityId entity;
    scene::LightmapSurface surface;
    std::uint32_t x = 0, y = 0, size = 0;
};

[[nodiscard]] auto LightmapReceiverEdge(double worldArea, double uvArea, float density)
    -> Result<std::uint32_t>;
[[nodiscard]] auto PlanLightmapAtlas(std::span<PackedLightmapReceiver> receivers,
                                     scene::LightmapBakeSettings settings,
                                     LightmapAtlasLimits limits) -> Result<std::uint32_t>;

} // namespace duct::editor
