#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_lighting.h"

#include <cstddef>
#include <cstdint>

namespace duct::render_pipeline_forward {

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // structure was padded due to alignment specifier
#endif

struct alignas(16) ForwardFrameUniforms {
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

static_assert(sizeof(ForwardFrameUniforms) == 192);
static_assert(alignof(ForwardFrameUniforms) == 16);
static_assert(offsetof(ForwardFrameUniforms, viewProjection) == 0);
static_assert(offsetof(ForwardFrameUniforms, inverseViewProjection) == 64);
static_assert(offsetof(ForwardFrameUniforms, cameraPosition) == 128);
static_assert(offsetof(ForwardFrameUniforms, lightDirectionIntensity) == 144);
static_assert(offsetof(ForwardFrameUniforms, lightColorAmbient) == 160);
static_assert(offsetof(ForwardFrameUniforms, environmentFlags) == 176);

[[nodiscard]] auto BuildForwardFrameUniforms(const scene_renderer::RenderViewData& view,
                                             const scene_renderer::RenderLightingData& lighting,
                                             bool hasEnvironmentLighting = false)
    -> Result<ForwardFrameUniforms>;

} // namespace duct::render_pipeline_forward
