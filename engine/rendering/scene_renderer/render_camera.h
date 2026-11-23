#pragma once

#include "engine/core/identity/entity_handle.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"

namespace duct::scene_renderer {

// float4x4 has alignas(16); containing struct padding is benign by design.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)
#endif
struct RenderViewData {
    bool hasActiveCamera = false;
    duct::math::float4x4 viewMatrix = duct::math::float4x4::Identity();
    duct::math::float4x4 projectionMatrix = duct::math::float4x4::Identity();
    duct::math::float4x4 viewProjectionMatrix = duct::math::float4x4::Identity();
    duct::math::float3 cameraPosition{};
    ecs::EntityHandle cameraEntity{};
};
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

} // namespace duct::scene_renderer
