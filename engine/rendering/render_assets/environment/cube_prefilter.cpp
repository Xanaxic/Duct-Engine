#include "cube_prefilter.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/math/packing.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace duct::render_assets {
namespace {

struct FaceUv {
    std::uint32_t face;
    float u, v;
};

auto Project(math::float3 direction) -> FaceUv {
    const auto x = std::abs(direction.x), y = std::abs(direction.y), z = std::abs(direction.z);
    std::uint32_t face = 0;
    float major = x;
    if (x >= y && x >= z)
        face = direction.x >= 0 ? 0U : 1U;
    else if (y >= z) {
        face = direction.y >= 0 ? 2U : 3U;
        major = y;
    } else {
        face = direction.z >= 0 ? 4U : 5U;
        major = z;
    }
    return {face, math::Dot(direction, kCubeRight[face]) / major,
            -math::Dot(direction, kCubeUp[face]) / major};
}

auto Tap(const CubeRadiance& cube, std::uint32_t face, int x, int y) -> math::float4 {
    const auto size = static_cast<int>(cube.size);
    if (x < 0 || y < 0 || x >= size || y >= size) {
        const auto uv =
            Project(CubeDirection(face, 2 * (static_cast<float>(x) + 0.5F) / cube.size - 1,
                                  2 * (static_cast<float>(y) + 0.5F) / cube.size - 1));
        face = uv.face;
        x = std::clamp(static_cast<int>((uv.u + 1) * 0.5F * cube.size), 0, size - 1);
        y = std::clamp(static_cast<int>((uv.v + 1) * 0.5F * cube.size), 0, size - 1);
    }
    return cube.faces[face][static_cast<std::size_t>(y) * cube.size + static_cast<std::size_t>(x)];
}

auto Sample(const CubeRadiance& cube, math::float3 direction) -> math::float4 {
    const auto uv = Project(direction);
    const float x = (uv.u + 1) * 0.5F * cube.size - 0.5F, y = (uv.v + 1) * 0.5F * cube.size - 0.5F;
    const auto ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    const float tx = x - std::floor(x), ty = y - std::floor(y);
    const auto a = Tap(cube, uv.face, ix, iy), b = Tap(cube, uv.face, ix + 1, iy);
    const auto c = Tap(cube, uv.face, ix, iy + 1), d = Tap(cube, uv.face, ix + 1, iy + 1);
    const auto top = a + (b - a) * tx, bottom = c + (d - c) * tx;
    return top + (bottom - top) * ty;
}

void Store(std::byte* destination, math::float4 color) {
    const std::array<std::uint16_t, 4> bits{
        math::FloatToHalfBits(color.x), math::FloatToHalfBits(color.y),
        math::FloatToHalfBits(color.z), math::FloatToHalfBits(1)};
    std::memcpy(destination, bits.data(), sizeof(bits));
}
auto Cancelled() -> Result<void> {
    return Result<void>::Err(ErrorCode::OperationCancelled, "GGX cube prefilter cancelled",
                             ErrorSubsystem::Rendering);
}
} // namespace

auto RadicalInverse(std::uint32_t bits) noexcept -> float {
    bits = (bits << 16) | (bits >> 16);
    bits = ((bits & 0x55555555U) << 1) | ((bits & 0xAAAAAAAAU) >> 1);
    bits = ((bits & 0x33333333U) << 2) | ((bits & 0xCCCCCCCCU) >> 2);
    bits = ((bits & 0x0F0F0F0FU) << 4) | ((bits & 0xF0F0F0F0U) >> 4);
    bits = ((bits & 0x00FF00FFU) << 8) | ((bits & 0xFF00FF00U) >> 8);
    return static_cast<float>(bits) * 2.3283064365386963e-10F;
}

auto PrepareCubePrefilter(const CubeRadiance& source) -> Result<CubeMipChain> {
    CubeMipChain output;
    if (!std::has_single_bit(source.size))
        return Result<CubeMipChain>::Err(ErrorCode::InvalidData,
                                         "GGX cube requires a power-of-two size",
                                         ErrorSubsystem::Rendering);
    const auto pixels = static_cast<std::uint64_t>(source.size) * source.size;
    for (const auto& face : source.faces) {
        if (face.size() != pixels || std::ranges::any_of(face, [](auto pixel) {
                return !std::isfinite(pixel.x) || !std::isfinite(pixel.y) ||
                       !std::isfinite(pixel.z);
            }))
            return Result<CubeMipChain>::Err(ErrorCode::InvalidData,
                                             "GGX cube requires six complete, finite HDR faces",
                                             ErrorSubsystem::Rendering);
    }
    output.size = source.size;
    output.mipLevels = std::bit_width(source.size);
    std::size_t faceBytes = 0;
    for (auto size = source.size;; size >>= 1) {
        faceBytes += static_cast<std::size_t>(size) * size * 8;
        if (size == 1)
            break;
    }
    output.pixels.resize(faceBytes * 6);
    return Result<CubeMipChain>::Ok(std::move(output));
}

auto FilterCubeDirection(const CubeRadiance& source, math::float3 normal, float roughness,
                         std::uint32_t sampleCount, const std::atomic_bool& cancelled,
                         const RadianceSampling& sampling) -> Result<math::float4> {
    DUCT_ASSERT(sampleCount > 0, "GGX directional filter requires samples");
    if (roughness == 0)
        return Result<math::float4>::Ok(sampling.radiance ? sampling.radiance(normal)
                                                          : Sample(source, normal));
    const float alpha = roughness * roughness;
    math::float4 color{};
    const auto up = std::abs(math::Dot(normal, sampling.tangentAxis)) < 0.999F
                        ? sampling.tangentAxis
                        : math::float3{1, 0, 0};
    const auto tangent = math::Normalize(math::Cross(up, normal));
    const auto bitangent = math::Cross(normal, tangent);
    float weight = 0;
    for (std::uint32_t sample = 0; sample < sampleCount; ++sample) {
        if ((sample & 63U) == 0 && cancelled.load(std::memory_order_relaxed))
            return Result<math::float4>::Err(ErrorCode::OperationCancelled,
                                             "GGX directional filter cancelled",
                                             ErrorSubsystem::Rendering);
        const float u = static_cast<float>(sample) / sampleCount, v = RadicalInverse(sample);
        const float phi = 2 * math::kPi * u;
        const float cosine = std::sqrt((1 - v) / (1 + (alpha * alpha - 1) * v));
        const float sine = std::sqrt(std::max(0.0F, 1 - cosine * cosine));
        const auto half =
            tangent * (std::cos(phi) * sine) + bitangent * (std::sin(phi) * sine) + normal * cosine;
        const auto light = half * (2 * math::Dot(normal, half)) - normal;
        const auto nDotL = std::max(0.0F, math::Dot(normal, light));
        if (nDotL > 0) {
            color += (sampling.radiance ? sampling.radiance(light) : Sample(source, light)) * nDotL;
            weight += nDotL;
        }
    }
    // Hammersley sample zero has H=N and L=N, so every texel has positive
    // weight.
    DUCT_ASSERT(weight > 0, "GGX normal sample must contribute");
    return Result<math::float4>::Ok(color / weight);
}

auto PrefilterCubeFace(const CubeRadiance& source, std::uint32_t face, std::span<std::byte> pixels,
                       std::uint32_t sampleCount, const std::atomic_bool& cancelled,
                       const RadianceSampling& sampling) -> Result<void> {
    DUCT_ASSERT(face < 6 && sampleCount > 0, "Prepared face requires a valid face and samples");
    const auto faceBytes = pixels.size() / 6;
    const auto mipLevels = static_cast<std::uint32_t>(std::bit_width(source.size));
    std::size_t offset = faceBytes * face;
    for (std::uint32_t mip = 0; mip < mipLevels; ++mip) {
        const auto size = std::max(1U, source.size >> mip);
        const float roughness = mipLevels > 1 ? static_cast<float>(mip) / (mipLevels - 1) : 0;
        for (std::uint32_t y = 0; y < size; ++y) {
            if (cancelled.load(std::memory_order_relaxed))
                return Cancelled();
            for (std::uint32_t x = 0; x < size; ++x) {
                math::float4 color{};
                if (mip == 0) {
                    color = source.faces[face][static_cast<std::size_t>(y) * size + x];
                } else {
                    const auto normal =
                        CubeDirection(face, 2 * (static_cast<float>(x) + 0.5F) / size - 1,
                                      2 * (static_cast<float>(y) + 0.5F) / size - 1);
                    DUCT_TRY_ASSIGN(color, FilterCubeDirection(source, normal, roughness,
                                                               sampleCount, cancelled, sampling));
                }
                Store(pixels.data() + offset + (static_cast<std::size_t>(y) * size + x) * 8, color);
            }
        }
        offset += static_cast<std::size_t>(size) * size * 8;
    }
    return Result<void>::Ok();
}

} // namespace duct::render_assets
