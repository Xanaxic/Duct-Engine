#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/pipelines/forward/cascaded_shadow_manager.h"
#include "engine/rendering/render_core/render_indirect_lighting.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_irradiance_volume.h"
#include "engine/rendering/scene_renderer/render_lighting.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace duct::render_pipeline_forward {

inline constexpr std::uint32_t kHasPrepassCoverage = 1U << 0;
inline constexpr std::uint32_t kHasScreenSpaceAO = 1U << 1;
inline constexpr std::uint32_t kHasContactShadows = 1U << 2;
inline constexpr std::uint32_t kOceanDiffuseReceiver = 1U << 3;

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
    std::array<std::uint32_t, 4> lightGrid{};   // nx, ny, mask words per cell, light count
    std::array<std::uint32_t, 4> lightExtent{}; // output pixel width, height and viewport origin
    math::float4 lightDepth{};                  // near, far, perspective flag, log(far / near)
    math::float4 lightViewDepth{};              // negative view-matrix Z row
    std::array<std::uint32_t, 4> mediumFlags{};
    math::float4 fogDensityHeightFalloffStart{};
    math::float4 fogColorMaxOpacity{};
    math::float4 fogSunRgbStrength{};
    math::float4 apDistanceMap{};
    math::float4 viewportOriginInvExtent{};
    math::float4 jitterUvAndProjection{};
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
    const auto spacing = grid.Spacing();
    const float h = std::min({spacing.x, spacing.y, spacing.z});
    const float normalBias =
        std::min(render::kIrradianceNormalBiasScale * h, render::kIrradianceNormalBiasMaxMeters);
    return {{b.min.x, b.min.y, b.min.z, maxDistance},
            {b.max.x, b.max.y, b.max.z, normalBias},
            {grid.counts[0], grid.counts[1], grid.counts[2], layout.columns},
            {geometry.columns, geometry.rows,
             std::bit_cast<std::uint32_t>(render::kIrradianceViewBiasMeters), 0}};
}

[[nodiscard]] inline auto
BuildIrradianceVolumeUniforms(const resource::IrradianceVolumeResourceDesc& desc)
    -> IrradianceVolumeUniforms {
    return BuildIrradianceVolumeUniforms(desc.grid, desc.maxDistance);
}

struct alignas(16) IrradianceRegionUniforms {
    IrradianceVolumeUniforms volume;
    math::float4 energyMapping{1, 1, 0, 0}, geometryMapping{1, 1, 0, 0};
    std::array<std::uint32_t, 4> offsets{};
};
static_assert(sizeof(IrradianceRegionUniforms) == 112);
[[nodiscard]] inline auto BuildIrradianceRegionUniforms(const resource::IrradianceGrid& grid,
                                                        float maxDistance)
    -> IrradianceRegionUniforms {
    IrradianceRegionUniforms result{.volume = BuildIrradianceVolumeUniforms(grid, maxDistance)};
    const auto& lo = grid.bounds.min;
    const auto& hi = grid.bounds.max;
    // World transforms and raster interpolation can reconstruct an exact boundary receiver a
    // few FP32 roundoff units outside its box. This numerical containment guard does not move
    // p/q or blend illumination across a geometric gap.
    const float magnitude = std::max({1.0F, std::abs(lo.x), std::abs(lo.y), std::abs(lo.z),
                                      std::abs(hi.x), std::abs(hi.y), std::abs(hi.z)});
    result.offsets[1] =
        std::bit_cast<std::uint32_t>(4 * std::numeric_limits<float>::epsilon() * magnitude);
    return result;
}
struct alignas(16) IrradianceSetUniforms {
    std::array<std::uint32_t, 4> countPreview{};
    std::array<IrradianceRegionUniforms, render::kIrradianceVolumeSlots> regions{};
};
static_assert(sizeof(IrradianceSetUniforms) == 16 + 112 * render::kIrradianceVolumeSlots);

[[nodiscard]] inline auto
BuildIrradianceSetUniforms(const scene_renderer::GpuIrradianceVolume& source)
    -> IrradianceSetUniforms {
    IrradianceSetUniforms result;
    result.countPreview[0] = static_cast<std::uint32_t>(source.layout.regions.size());
    for (std::size_t i = 0; i < source.layout.regions.size(); ++i) {
        const auto& region = source.layout.regions[i];
        auto& uniform = result.regions[i];
        uniform = BuildIrradianceRegionUniforms(region.grid, region.maxDistance);
        const auto e = resource::MakeIrradianceAtlasLayout(
            static_cast<std::uint32_t>(region.grid.ProbeCount()));
        const auto g = resource::MakeIrradianceGeometryLayout(region.grid);
        uniform.energyMapping = {float(e.columns * 8) / source.layout.dimensions[0][0],
                                 float(e.rows * 8) / source.layout.dimensions[0][1], 0,
                                 float(region.rowOffsets[0]) / source.layout.dimensions[0][1]};
        uniform.geometryMapping = {float(g.columns * 16) / source.layout.dimensions[1][0],
                                   float(g.rows * 24) / source.layout.dimensions[1][1], 0,
                                   float(region.rowOffsets[1]) / source.layout.dimensions[1][1]};
        uniform.offsets[0] = region.rowOffsets[2];
    }
    return result;
}
[[nodiscard]] inline auto
BuildIrradianceSetUniforms(const resource::IrradianceVolumeResourceDesc& source)
    -> IrradianceSetUniforms {
    IrradianceSetUniforms result;
    result.countPreview[0] = 1;
    result.regions[0] = BuildIrradianceRegionUniforms(source.grid, source.maxDistance);
    return result;
}

struct alignas(16) ShadowUniforms {
    std::array<math::float4x4, 4> shadowMatrix{};
    math::float4 splitDepth{};
    math::float4 texelWorld{};
    math::float4 depthRange{};
    math::float4 viewForwardNear{};
    math::float4 offsetsBlend{};
    // Directional enabled, local enabled, capture-space noise, committed TAA phase.
    std::array<std::uint32_t, 4> flags{};
    math::float4 pcssParams{}; // tan(half diameter), reciprocal map size, map size, reserved
    // Sunlight below the still water: world to each refracted shadow level's logical clip.
    std::array<math::float4x4, kRefractedShadowLevels> refractedShadow{};
    // Still-water height, mapped underwater path (m), RMS wave slope √(2σ²), refracted shadow
    // present.
    math::float4 underwater{};
};
static_assert(sizeof(ShadowUniforms) == 512);
static_assert(offsetof(ShadowUniforms, splitDepth) == 256);
static_assert(offsetof(ShadowUniforms, texelWorld) == 272);
static_assert(offsetof(ShadowUniforms, depthRange) == 288);
static_assert(offsetof(ShadowUniforms, viewForwardNear) == 304);
static_assert(offsetof(ShadowUniforms, offsetsBlend) == 320);
static_assert(offsetof(ShadowUniforms, flags) == 336);
static_assert(offsetof(ShadowUniforms, pcssParams) == 352);
static_assert(offsetof(ShadowUniforms, refractedShadow) == 368);
static_assert(offsetof(ShadowUniforms, underwater) == 496);

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

static_assert(sizeof(FrameUniforms) == 368);
static_assert(alignof(FrameUniforms) == 16);
static_assert(offsetof(FrameUniforms, viewProjection) == 0);
static_assert(offsetof(FrameUniforms, inverseViewProjection) == 64);
static_assert(offsetof(FrameUniforms, cameraPosition) == 128);
static_assert(offsetof(FrameUniforms, lightDirectionIntensity) == 144);
static_assert(offsetof(FrameUniforms, lightColorAmbient) == 160);
static_assert(offsetof(FrameUniforms, environmentFlags) == 176);
static_assert(offsetof(FrameUniforms, lightGrid) == 192);
static_assert(offsetof(FrameUniforms, lightViewDepth) == 240);
static_assert(offsetof(FrameUniforms, mediumFlags) == 256);
static_assert(offsetof(FrameUniforms, fogDensityHeightFalloffStart) == 272);
static_assert(offsetof(FrameUniforms, fogColorMaxOpacity) == 288);
static_assert(offsetof(FrameUniforms, fogSunRgbStrength) == 304);
static_assert(offsetof(FrameUniforms, apDistanceMap) == 320);
static_assert(offsetof(FrameUniforms, viewportOriginInvExtent) == 336);
static_assert(offsetof(FrameUniforms, jitterUvAndProjection) == 352);

[[nodiscard]] auto BuildFrameUniforms(
    const scene_renderer::RenderViewData& view, const scene_renderer::RenderLightingData& lighting,
    bool hasEnvironmentLighting = false,
    render::IndirectLightingView indirectLightingView = render::IndirectLightingView::Normal)
    -> Result<FrameUniforms>;

} // namespace duct::render_pipeline_forward
