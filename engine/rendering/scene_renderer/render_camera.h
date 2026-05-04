#pragma once

#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"

namespace duct::scene_renderer {

struct RenderCamera {
    float fovY = duct::math::kPi / 4.0F;
    float nearPlane = 0.1F;
    float farPlane = 1000.0F;
    bool active = true;
};

struct RenderViewport {
    float aspect = 16.0F / 9.0F;
};

struct RenderViewData {
    duct::math::float4x4 viewMatrix = duct::math::float4x4::Identity();
    duct::math::float4x4 projectionMatrix = duct::math::float4x4::Identity();
    duct::math::float4x4 viewProjectionMatrix = duct::math::float4x4::Identity();
    duct::math::float3 cameraPosition{};
};

} // namespace duct::scene_renderer
