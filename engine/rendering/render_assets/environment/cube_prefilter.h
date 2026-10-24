#pragma once

#include "cube_radiance.h"
#include "engine/core/error/result.h"

#include <atomic>
#include <cstddef>
#include <functional>
#include <span>

namespace duct::render_assets {

// Face-major RGBA16F; no scene/probe identity belongs to the filtering algorithm.
struct CubeMipChain {
    std::uint32_t size = 0;
    std::uint32_t mipLevels = 0;
    std::vector<std::byte> pixels;
};

struct RadianceSampling {
    // Empty means seamless sampling of the source cube. Environment convolution samples its
    // original equirectangular HDR and retains that baker's Y-axis Hammersley frame.
    std::function<math::float4(math::float3)> radiance;
    math::float3 tangentAxis{0, 0, 1};
};

[[nodiscard]] auto RadicalInverse(std::uint32_t bits) noexcept -> float;
// Validate and allocate all faces/mips before scheduling face jobs.
[[nodiscard]] auto PrepareCubePrefilter(const CubeRadiance& source) -> Result<CubeMipChain>;
// Source and sampling have already been validated by the caller. The normal is unit length.
// The same GGX kernel filters reflection radiance and geometric sky visibility.
[[nodiscard]] auto FilterCubeDirection(const CubeRadiance& source, math::float3 normal,
                                       float roughness, std::uint32_t sampleCount,
                                       const std::atomic_bool& cancelled,
                                       const RadianceSampling& sampling = {})
    -> Result<math::float4>;
// Each job owns exactly one face of the prepared storage. Join all jobs before publishing.
[[nodiscard]] auto PrefilterCubeFace(const CubeRadiance& source, std::uint32_t face,
                                     std::span<std::byte> pixels, std::uint32_t sampleCount,
                                     const std::atomic_bool& cancelled,
                                     const RadianceSampling& sampling = {}) -> Result<void>;

} // namespace duct::render_assets
