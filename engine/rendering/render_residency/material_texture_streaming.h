#pragma once

#include "engine/core/math/geometry.h"
#include "engine/rendering/render_core/render_output_surface.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/resource/resource_types/material_resource.h"

#include <cstdint>
#include <optional>

namespace duct::render_residency {

using TextureDemandClass = render::MaterialTextureViewRole;

struct MaterialTextureView {
    const math::float4x4& clipFromWorld;
    render::Extent2D extent;
    TextureDemandClass priority;
};

struct MaterialTextureProjection {
    // Pixels per world metre, bounded over the entire projected AABB.
    double pixelsPerMetre;
    double coverage;
};

[[nodiscard]] auto ProjectMaterialBounds(const MaterialTextureView& view,
                                         const math::AABB& worldBounds)
    -> MaterialTextureProjection;
[[nodiscard]] auto MaterialWorldStretch(const math::float4x4& worldFromLocal)
    -> std::optional<double>;
[[nodiscard]] auto EstimateMaterialMip(const MaterialTextureProjection& projection,
                                       std::optional<double> stretch,
                                       std::optional<double> metresPerUv,
                                       const resource::TextureSampling& sampling,
                                       std::uint32_t width, std::uint32_t height) -> double;

struct MaterialMipDemand {
    TextureDemandClass priority = TextureDemandClass::None;
    double mip = 0;
    double coverage = 0;
    void Merge(TextureDemandClass incoming, double level, double area) noexcept;
};

struct MaterialMipHistory {
    std::uint8_t finer = 0;
    std::uint8_t coarser = 0;
    void Observe(MaterialMipDemand demand, std::uint32_t activeBase) noexcept;
    [[nodiscard]] auto Target(MaterialMipDemand demand, std::uint32_t activeBase,
                              std::uint32_t tailBase) const noexcept -> std::uint32_t;
};

struct MaterialMipCopy {
    rhi::TextureHandle source;
    rhi::TextureHandle destination;
    rhi::TextureCopyRegion region;
};

inline constexpr std::uint64_t kMaterialMipCopyBudget = 8U * 1024U * 1024U;
inline constexpr std::uint64_t kMaterialMipCandidateBudget = 128U * 1024U * 1024U;
inline constexpr std::size_t kMaterialMipCandidateCount = 2;

} // namespace duct::render_residency
