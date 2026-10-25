#include "irradiance_probe_convolution.h"

#include "cube_prefilter.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/packing.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace duct::render_assets {
namespace {
constexpr std::uint32_t kEnergyInner = resource::kIrradianceTileSize - 2;
constexpr std::uint32_t kGeometrySide = resource::kIrradianceDistanceTileSize;
constexpr std::uint32_t kDistanceInner = kGeometrySide - 2;
constexpr std::uint32_t kSkySide = resource::kIrradianceSkyTileSize;
constexpr std::uint32_t kSkyInner = kSkySide - 2;
constexpr std::uint32_t kSkyFilterSamples = 256;
auto SolidAngle(std::uint32_t x, std::uint32_t y, std::uint32_t size) -> double {
    const auto area = [](double u, double v) {
        return std::atan2(u * v, std::sqrt(u * u + v * v + 1));
    };
    const double u0 = 2.0 * x / size - 1, v0 = 2.0 * y / size - 1;
    const double u1 = 2.0 * (x + 1) / size - 1, v1 = 2.0 * (y + 1) / size - 1;
    return area(u0, v0) - area(u0, v1) - area(u1, v0) + area(u1, v1);
}
void CopyBorder(std::span<std::uint16_t> tile, std::uint32_t inner, std::uint32_t channels) {
    const auto side = inner + 2;
    for (std::uint32_t y = 0; y < side; ++y)
        for (std::uint32_t x = 0; x < side; ++x) {
            if (x > 0 && x <= inner && y > 0 && y <= inner)
                continue;
            const auto from = resource::IrradianceBorderSource(x, y, inner);
            std::copy_n(tile.begin() + (from[1] * side + from[0]) * channels, channels,
                        tile.begin() + (y * side + x) * channels);
        }
}
} // namespace

auto RelocateIrradianceProbe(const CubeRadiance& cube, math::float3 spacing, math::float3 offset,
                             const std::atomic_bool& cancelled) -> Result<math::float3> {
    if (!std::has_single_bit(cube.size) || !math::IsFinite(spacing) || !math::IsFinite(offset) ||
        std::min({spacing.x, spacing.y, spacing.z}) <= 0 ||
        std::ranges::any_of(cube.faces, [&](const auto& face) {
            return face.size() != std::uint64_t(cube.size) * cube.size ||
                   std::ranges::any_of(face, [](auto p) { return !std::isfinite(p.w); });
        }))
        return Result<math::float3>::Err(
            ErrorCode::InvalidData,
            "Probe relocation requires six finite distance faces, positive spacing and offset",
            ErrorSubsystem::Rendering);
    double totalAngle = 0, backAngle = 0;
    float nearestBack = std::numeric_limits<float>::max(), nearestFront = nearestBack;
    math::float3 backDirection{}, frontDirection{};
    for (std::uint32_t face = 0; face < 6; ++face)
        for (std::uint32_t y = 0; y < cube.size; ++y) {
            if (cancelled.load(std::memory_order_relaxed))
                return Result<math::float3>::Err(ErrorCode::OperationCancelled,
                                                 "Irradiance probe relocation cancelled",
                                                 ErrorSubsystem::Rendering);
            for (std::uint32_t x = 0; x < cube.size; ++x) {
                const float distance = cube.faces[face][std::size_t(y) * cube.size + x].w;
                const double omega = SolidAngle(x, y, cube.size);
                totalAngle += omega;
                if (distance < 0) {
                    backAngle += omega;
                    if (-distance < nearestBack) {
                        nearestBack = -distance;
                        backDirection = CubeDirection(face, 2 * (x + .5F) / cube.size - 1,
                                                      2 * (y + .5F) / cube.size - 1);
                    }
                } else if (distance < nearestFront) {
                    nearestFront = distance;
                    frontDirection = CubeDirection(face, 2 * (x + .5F) / cube.size - 1,
                                                   2 * (y + .5F) / cube.size - 1);
                }
            }
        }
    return Result<math::float3>::Ok(RelocateIrradianceProbe(
        IrradianceProbeStatistics{.backfaceFraction = static_cast<float>(backAngle / totalAngle),
                                  .nearestFront = nearestFront,
                                  .nearestBack = nearestBack,
                                  .frontDirection = frontDirection,
                                  .backDirection = backDirection},
        spacing, offset));
}

auto RelocateIrradianceProbe(const IrradianceProbeStatistics& statistics, math::float3 spacing,
                             math::float3 offset) noexcept -> math::float3 {
    const float minFront = .25F * std::min({spacing.x, spacing.y, spacing.z});
    if (statistics.backfaceFraction > .25F)
        offset += statistics.backDirection * (statistics.nearestBack + .5F * minFront);
    else if (statistics.nearestFront < minFront)
        offset -= statistics.frontDirection * (minFront - statistics.nearestFront);
    offset.x = std::clamp(offset.x, -.45F * spacing.x, .45F * spacing.x);
    offset.y = std::clamp(offset.y, -.45F * spacing.y, .45F * spacing.y);
    offset.z = std::clamp(offset.z, -.45F * spacing.z, .45F * spacing.z);
    return offset;
}

auto IrradianceDistanceMoments(float signedDistance, float maxDistance) noexcept -> math::float2 {
    const float d = std::min(std::abs(signedDistance) / maxDistance, 1.0F);
    return {d, d * d};
}
namespace {
auto ConvolveProbe(const CubeRadiance& cube, float maxDistance, bool includeEnergy,
                   bool includeGeometry, const std::atomic_bool& cancelled)
    -> Result<IrradianceProbeTile> {
    if (!std::has_single_bit(cube.size) || !std::isfinite(maxDistance) || maxDistance <= 0 ||
        std::ranges::any_of(cube.faces, [&](const auto& face) {
            return face.size() != std::uint64_t(cube.size) * cube.size ||
                   std::ranges::any_of(face, [](auto p) { return !math::IsFinite(p); });
        }))
        return Result<IrradianceProbeTile>::Err(
            ErrorCode::InvalidData,
            "GI convolution requires six finite HDR/signed-distance faces and positive Dmax",
            ErrorSubsystem::Rendering);
    std::array<math::float3, kEnergyInner * kEnergyInner> normals;
    std::array<std::array<double, 3>, kEnergyInner * kEnergyInner> energy{};
    struct Moment {
        double weight = 0, first = 0, second = 0;
    };
    std::array<Moment, kGeometrySide * kGeometrySide> moments{};
    for (std::uint32_t y = 0; y < kEnergyInner; ++y)
        for (std::uint32_t x = 0; x < kEnergyInner; ++x)
            normals[y * kEnergyInner + x] =
                math::UnpackNormalOctahedral({(x + .5F) / kEnergyInner, (y + .5F) / kEnergyInner});
    double totalAngle = 0, backAngle = 0;
    for (std::uint32_t face = 0; face < 6; ++face)
        for (std::uint32_t y = 0; y < cube.size; ++y) {
            if (cancelled.load(std::memory_order_relaxed))
                return Result<IrradianceProbeTile>::Err(ErrorCode::OperationCancelled,
                                                        "Irradiance probe convolution cancelled",
                                                        ErrorSubsystem::Rendering);
            for (std::uint32_t x = 0; x < cube.size; ++x) {
                const auto p = cube.faces[face][std::size_t(y) * cube.size + x];
                const auto direction = CubeDirection(face, 2 * (x + .5F) / cube.size - 1,
                                                     2 * (y + .5F) / cube.size - 1);
                const double omega = SolidAngle(x, y, cube.size);
                totalAngle += omega;
                if (p.w < 0)
                    backAngle += omega;
                for (std::size_t n = 0; includeEnergy && n < normals.size(); ++n) {
                    const double w = omega * std::max(0.0F, math::Dot(normals[n], direction));
                    energy[n][0] += p.x * w;
                    energy[n][1] += p.y * w;
                    energy[n][2] += p.z * w;
                }
                if (!includeGeometry)
                    continue;
                const auto uv = math::PackNormalOctahedral(direction);
                const float px = uv.x * kDistanceInner + .5F, py = uv.y * kDistanceInner + .5F;
                const auto ix = static_cast<std::uint32_t>(px), iy = static_cast<std::uint32_t>(py);
                const auto d = IrradianceDistanceMoments(p.w, maxDistance);
                for (std::uint32_t dy = 0; dy < 2; ++dy)
                    for (std::uint32_t dx = 0; dx < 2; ++dx) {
                        const auto dest =
                            resource::IrradianceBorderSource(ix + dx, iy + dy, kDistanceInner);
                        const double weight =
                            omega * (dx ? px - ix : 1 - (px - ix)) * (dy ? py - iy : 1 - (py - iy));
                        auto& m = moments[dest[1] * kGeometrySide + dest[0]];
                        m.weight += weight;
                        m.first += weight * d.x;
                        m.second += weight * d.y;
                    }
            }
        }
    IrradianceProbeTile output;
    output.backfaceFraction = static_cast<float>(backAngle / totalAngle);
    for (std::uint32_t y = 0; includeEnergy && y < kEnergyInner; ++y)
        for (std::uint32_t x = 0; x < kEnergyInner; ++x) {
            const auto offset = ((y + 1) * resource::kIrradianceTileSize + x + 1) * 4;
            for (std::uint32_t c = 0; c < 3; ++c) {
                const auto value = static_cast<float>(energy[y * kEnergyInner + x][c]);
                if (std::abs(value) > 65504)
                    return Result<IrradianceProbeTile>::Err(ErrorCode::InvalidData,
                                                            "Irradiance exceeds finite FP16 range",
                                                            ErrorSubsystem::Rendering);
                output.irradiance[offset + c] = math::FloatToHalfBits(value);
            }
            output.irradiance[offset + 3] = math::FloatToHalfBits(1.0F);
        }
    if (includeGeometry)
        for (std::uint32_t y = 1; y <= kDistanceInner; ++y)
            for (std::uint32_t x = 1; x <= kDistanceInner; ++x) {
                const auto index = y * kGeometrySide + x;
                const auto& m = moments[index];
                math::float2 value;
                if (m.weight > 0)
                    value = {static_cast<float>(m.first / m.weight),
                             static_cast<float>(m.second / m.weight)};
                else
                    return Result<IrradianceProbeTile>::Err(
                        ErrorCode::InvalidData,
                        "GI distance atlas texel has no captured directions",
                        ErrorSubsystem::Rendering);
                output.geometry[index * 2] = math::FloatToHalfBits(value.x);
                output.geometry[index * 2 + 1] = math::FloatToHalfBits(value.y);
            }
    CopyBorder(output.irradiance, kEnergyInner, 4);
    if (includeGeometry) {
        // Test the original signed distance before its Dmax clamp: distant walls are not sky.
        CubeRadiance sky{.size = cube.size};
        for (std::size_t face = 0; face < sky.faces.size(); ++face) {
            sky.faces[face].reserve(cube.faces[face].size());
            for (const auto pixel : cube.faces[face]) {
                const float visible = pixel.w == 65504.0F ? 1.0F : 0.0F;
                sky.faces[face].push_back({visible, visible, visible, 1});
            }
        }
        std::array<std::array<std::uint16_t, kSkySide * kSkySide * 2>, 2> visibility{};
        for (std::uint32_t y = 1; y <= kSkyInner; ++y) {
            if (cancelled.load(std::memory_order_relaxed))
                return Result<IrradianceProbeTile>::Err(ErrorCode::OperationCancelled,
                                                        "GI sky visibility convolution cancelled",
                                                        ErrorSubsystem::Rendering);
            for (std::uint32_t x = 1; x <= kSkyInner; ++x) {
                const auto direction =
                    math::UnpackNormalOctahedral({(x - .5F) / kSkyInner, (y - .5F) / kSkyInner});
                for (std::uint32_t level = 0; level < resource::kIrradianceSkyRoughnessLevels;
                     ++level) {
                    const float roughness =
                        float(level) / (resource::kIrradianceSkyRoughnessLevels - 1);
                    DUCT_TRY_ASSIGN(const auto filtered,
                                    FilterCubeDirection(sky, direction, roughness,
                                                        kSkyFilterSamples, cancelled));
                    visibility[level / 2][(y * kSkySide + x) * 2 + level % 2] =
                        math::FloatToHalfBits(std::clamp(filtered.x, 0.0F, 1.0F));
                }
            }
        }
        CopyBorder(std::span(output.geometry).first(kGeometrySide * kGeometrySide * 2),
                   kDistanceInner, 2);
        for (std::uint32_t pair = 0; pair < visibility.size(); ++pair) {
            CopyBorder(visibility[pair], kSkyInner, 2);
            for (std::uint32_t y = 0; y < kSkySide; ++y)
                std::copy_n(visibility[pair].begin() + y * kSkySide * 2, kSkySide * 2,
                            output.geometry.begin() +
                                ((kGeometrySide + y) * kGeometrySide + pair * kSkySide) * 2);
        }
    }
    return Result<IrradianceProbeTile>::Ok(std::move(output));
}
} // namespace

auto ConvolveIrradianceProbe(const CubeRadiance& cube, float maxDistance, bool includeGeometry,
                             const std::atomic_bool& cancelled) -> Result<IrradianceProbeTile> {
    return ConvolveProbe(cube, maxDistance, true, includeGeometry, cancelled);
}

auto ConvolveSkyVisibility(const CubeRadiance& cube, float maxDistance,
                           const std::atomic_bool& cancelled) -> Result<IrradianceProbeTile> {
    return ConvolveProbe(cube, maxDistance, false, true, cancelled);
}
} // namespace duct::render_assets
