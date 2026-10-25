#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/render_core/render_indirect_lighting.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_lighting.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace duct::render_pipeline_forward {

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // structure was padded due to alignment specifier
#endif

struct alignas(16) FrameUniforms {
    duct::math::float4x4 viewProjection = duct::math::float4x4::Identity();
    duct::math::float4x4 inverseViewProjection = duct::math::float4x4::Identity();
    duct::math::float4 cameraPosition{};
    duct::math::float4 lightDirectionIntensity{};
    duct::math::float4 lightColorAmbient{};
    std::uint32_t environmentFlags[4]{};
};

struct alignas(16) IrradianceVolumeUniforms {
    math::float4 boxMinDmax{}, boxMaxBias{};
    std::array<std::uint32_t, 4> countsColumns{};
    std::array<std::uint32_t, 4> geometryColumnsRows{};
};
static_assert(sizeof(IrradianceVolumeUniforms) == 64);

[[nodiscard]] inline auto BuildIrradianceVolumeUniforms(const resource::IrradianceGrid& grid,
                                                        float maxDistance)
    -> IrradianceVolumeUniforms {
    const auto layout =
        resource::MakeIrradianceAtlasLayout(static_cast<std::uint32_t>(grid.ProbeCount()));
    const auto& b = grid.bounds;
    const auto geometry = resource::MakeIrradianceGeometryLayout(grid);
    return {{b.min.x, b.min.y, b.min.z, maxDistance},
            {b.max.x, b.max.y, b.max.z, grid.SurfaceBias()},
            {grid.counts[0], grid.counts[1], grid.counts[2], layout.columns},
            {geometry.columns, geometry.rows, 0, 0}};
}

[[nodiscard]] inline auto
BuildIrradianceVolumeUniforms(const resource::IrradianceVolumeResourceDesc& desc)
    -> IrradianceVolumeUniforms {
    return BuildIrradianceVolumeUniforms(desc.grid, desc.maxDistance);
}

struct alignas(16) ShadowUniforms {
    std::array<math::float4x4, 4> shadowMatrix{};
    math::float4 splitDepth{};
    math::float4 texelWorld{};
    math::float4 depthRange{};
    math::float4 viewForwardNear{};
    math::float4 offsetsBlend{};
};
static_assert(sizeof(ShadowUniforms) == 336);
static_assert(offsetof(ShadowUniforms, splitDepth) == 256);
static_assert(offsetof(ShadowUniforms, texelWorld) == 272);
static_assert(offsetof(ShadowUniforms, depthRange) == 288);
static_assert(offsetof(ShadowUniforms, viewForwardNear) == 304);
static_assert(offsetof(ShadowUniforms, offsetsBlend) == 320);

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

static_assert(sizeof(FrameUniforms) == 192);
static_assert(alignof(FrameUniforms) == 16);
static_assert(offsetof(FrameUniforms, viewProjection) == 0);
static_assert(offsetof(FrameUniforms, inverseViewProjection) == 64);
static_assert(offsetof(FrameUniforms, cameraPosition) == 128);
static_assert(offsetof(FrameUniforms, lightDirectionIntensity) == 144);
static_assert(offsetof(FrameUniforms, lightColorAmbient) == 160);
static_assert(offsetof(FrameUniforms, environmentFlags) == 176);

[[nodiscard]] auto BuildFrameUniforms(
    const scene_renderer::RenderViewData& view, const scene_renderer::RenderLightingData& lighting,
    bool hasEnvironmentLighting = false,
    render::IndirectLightingView indirectLightingView = render::IndirectLightingView::Normal)
    -> Result<FrameUniforms>;

} // namespace duct::render_pipeline_forward
