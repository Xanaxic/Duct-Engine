#pragma once

#include "engine/core/math/mat4.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_lighting.h"

#include <cstddef>

namespace duct::scene_renderer {

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // structure was padded due to alignment specifier
#endif

struct alignas(16) SceneFrameUniforms {
    duct::math::float4x4 viewProjection = duct::math::float4x4::Identity();
    duct::math::float4 cameraPosition{};
    duct::math::float4 lightDirectionIntensity{};
    duct::math::float4 lightColorAmbient{};
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

static_assert(sizeof(SceneFrameUniforms) == 112);
static_assert(alignof(SceneFrameUniforms) == 16);
static_assert(offsetof(SceneFrameUniforms, viewProjection) == 0);
static_assert(offsetof(SceneFrameUniforms, cameraPosition) == 64);
static_assert(offsetof(SceneFrameUniforms, lightDirectionIntensity) == 80);
static_assert(offsetof(SceneFrameUniforms, lightColorAmbient) == 96);

[[nodiscard]] auto BuildSceneFrameUniforms(const RenderViewData& view,
                                           const RenderLightingData& lighting)
    -> SceneFrameUniforms;

} // namespace duct::scene_renderer
