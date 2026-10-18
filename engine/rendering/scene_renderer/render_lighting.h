#pragma once

#include "engine/core/math/vec3.h"

#include <cstdint>

namespace duct::scene_renderer {

enum class RenderLightingStatus : std::uint8_t {
    NoLight,
    Valid,
    InvalidLightData,
    MultipleDirectionalLights,
};

struct RenderLightingData {
    bool hasDirectionalLight = false;
    bool castsShadow = false;
    RenderLightingStatus status = RenderLightingStatus::NoLight;
    std::uint32_t directionalLightCount = 0;
    duct::math::float3 directionTowardLight{0.0F, 1.0F, 0.0F};
    duct::math::float3 color{1.0F, 1.0F, 1.0F};
    float intensity = 0.0F;
    float ambientStrength = 0.03F;
    float shadowDepthBias = 1.0F;
    float shadowNormalOffset = 1.0F;
    float shadowDistance = 100.0F;
};

} // namespace duct::scene_renderer
