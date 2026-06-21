#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_lighting.h"

#include <cstddef>
#include <cstdint>

namespace duct::scene_renderer {

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // structure was padded due to alignment specifier
#endif

struct alignas(16) SceneFrameUniforms {
    duct::math::float4x4 viewProjection = duct::math::float4x4::Identity();
    duct::math::float4x4 inverseViewProjection = duct::math::float4x4::Identity();
    duct::math::float4 cameraPosition{};
    duct::math::float4 lightDirectionIntensity{};
    duct::math::float4 lightColorAmbient{};
    std::uint32_t environmentFlags[4]{};
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

static_assert(sizeof(SceneFrameUniforms) == 192);
static_assert(alignof(SceneFrameUniforms) == 16);
static_assert(offsetof(SceneFrameUniforms, viewProjection) == 0);
static_assert(offsetof(SceneFrameUniforms, inverseViewProjection) == 64);
static_assert(offsetof(SceneFrameUniforms, cameraPosition) == 128);
static_assert(offsetof(SceneFrameUniforms, lightDirectionIntensity) == 144);
static_assert(offsetof(SceneFrameUniforms, lightColorAmbient) == 160);
static_assert(offsetof(SceneFrameUniforms, environmentFlags) == 176);

[[nodiscard]] auto BuildSceneFrameUniforms(const RenderViewData& view,
                                           const RenderLightingData& lighting,
                                           bool hasEnvironmentLighting = false)
    -> Result<SceneFrameUniforms>;

} // namespace duct::scene_renderer
