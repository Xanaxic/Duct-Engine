#include "environment_convolution.h"
#include "cube_prefilter.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/packing.h"
#include "engine/jobs/job_system.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace duct::render_assets {
namespace {

auto SampleEquirectangular(const EquirectangularRadiance& source, math::float3 direction)
    -> math::float4 {
    direction = math::Normalize(direction);
    const double u =
        std::atan2(double(direction.z), double(direction.x)) / (2 * double(math::kPi)) + .5;
    const double v = std::acos(std::clamp(double(direction.y), -1.0, 1.0)) / double(math::kPi);
    const double x = u * source.width - .5, y = v * source.height - .5;
    const auto ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    const auto tap = [&](int px, int py) {
        const auto width = static_cast<int>(source.width);
        px = (px % width + width) % width;
        py = std::clamp(py, 0, static_cast<int>(source.height) - 1);
        return source
            .pixels[static_cast<std::size_t>(py) * source.width + static_cast<unsigned>(px)];
    };
    const float tx = static_cast<float>(x - ix), ty = static_cast<float>(y - iy);
    return (tap(ix, iy) * (1 - tx) + tap(ix + 1, iy) * tx) * (1 - ty) +
           (tap(ix, iy + 1) * (1 - tx) + tap(ix + 1, iy + 1) * tx) * ty;
}

void Store(std::byte* destination, math::float4 color) {
    const std::array<std::uint16_t, 4> half{math::FloatToHalfBits(std::min(color.x, 65504.F)),
                                            math::FloatToHalfBits(std::min(color.y, 65504.F)),
                                            math::FloatToHalfBits(std::min(color.z, 65504.F)),
                                            math::FloatToHalfBits(1)};
    std::memcpy(destination, half.data(), sizeof(half));
}

auto Downsample(const std::vector<math::float4>& source, std::uint32_t size)
    -> std::vector<math::float4> {
    const auto next = std::max(1U, size / 2);
    std::vector<math::float4> result(static_cast<std::size_t>(next) * next);
    for (std::uint32_t y = 0; y < next; ++y)
        for (std::uint32_t x = 0; x < next; ++x) {
            const auto top = static_cast<std::size_t>(2 * y) * size + 2 * x;
            result[static_cast<std::size_t>(y) * next + x] =
                (source[top] + source[top + 1] + source[top + size] + source[top + size + 1]) *
                .25F;
        }
    return result;
}

auto Cancelled() -> Result<void> {
    return Result<void>::Err(ErrorCode::OperationCancelled, "Environment convolution cancelled",
                             ErrorSubsystem::Rendering);
}
} // namespace

auto ConvolveEnvironment(const EquirectangularRadiance& source,
                         const EnvironmentConvolutionParameters& p, jobs::JobSystem& jobs,
                         const std::atomic_bool& cancelled)
    -> Result<resource::EnvironmentResourceDesc> {
    if (source.width == 0 || source.height == 0 ||
        source.pixels.size() != static_cast<std::uint64_t>(source.width) * source.height ||
        std::ranges::any_of(source.pixels, [](auto pixel) { return !math::IsFinite(pixel); }) ||
        !std::has_single_bit(p.envSize) || !std::has_single_bit(p.irradianceSize) ||
        !std::has_single_bit(p.prefilterSize) || p.prefilterSize > p.envSize ||
        p.irradianceSamples == 0 || p.prefilterSamples == 0)
        return Result<resource::EnvironmentResourceDesc>::Err(
            ErrorCode::InvalidData,
            "Environment convolution requires complete finite HDR, power-of-two sizes and positive "
            "samples",
            ErrorSubsystem::Rendering);
    resource::EnvironmentResourceDesc output{
        .envCubemapSize = p.envSize,
        .envCubemapMipLevels = static_cast<std::uint32_t>(std::bit_width(p.envSize)),
        .irradianceSize = p.irradianceSize,
        .prefilterSize = p.prefilterSize,
        .prefilterMipLevels = static_cast<std::uint32_t>(std::bit_width(p.prefilterSize)),
        .maxPrefilterLod = static_cast<float>(std::bit_width(p.prefilterSize) - 1),
        .envCubemapPixels = {},
        .irradiancePixels = {},
        .prefilterPixels = {}};
    const auto faceBytes = [](std::uint32_t size) {
        std::size_t bytes = 0;
        for (; size > 0; size /= 2)
            bytes += static_cast<std::size_t>(size) * size * 8;
        return bytes;
    };
    const auto envFaceBytes = faceBytes(p.envSize);
    output.envCubemapPixels.resize(envFaceBytes * 6);
    output.irradiancePixels.resize(static_cast<std::size_t>(p.irradianceSize) * p.irradianceSize *
                                   8 * 6);
    CubeRadiance base{.size = p.prefilterSize};
    const auto run = [&](std::uint32_t count, const auto& body) -> Result<void> {
        std::vector<Result<void>> results(count, Result<void>::Ok());
        DUCT_TRY_ASSIGN(
            auto counter,
            jobs.ParallelFor({.count = count,
                              .body =
                                  [&](jobs::JobContext&, std::uint32_t begin, std::uint32_t end) {
                                      for (auto index = begin; index < end; ++index)
                                          results[index] = body(index);
                                  },
                              .grainSize = 1,
                              .debugName = "environment_convolution"}));
        DUCT_TRY(jobs.Wait(counter));
        for (auto& result : results)
            DUCT_TRY(std::move(result));
        return Result<void>::Ok();
    };
    DUCT_TRY(run(6, [&](std::uint32_t face) -> Result<void> {
        std::vector<math::float4> pixels(static_cast<std::size_t>(p.envSize) * p.envSize);
        for (std::uint32_t y = 0; y < p.envSize; ++y) {
            if (cancelled.load(std::memory_order_relaxed))
                return Cancelled();
            for (std::uint32_t x = 0; x < p.envSize; ++x)
                pixels[static_cast<std::size_t>(y) * p.envSize + x] = SampleEquirectangular(
                    source, CubeDirection(face, 2 * (static_cast<float>(x) + .5F) / p.envSize - 1,
                                          2 * (static_cast<float>(y) + .5F) / p.envSize - 1));
        }
        std::size_t offset = envFaceBytes * face;
        for (auto size = p.envSize; size > 0; size /= 2) {
            if (size == p.prefilterSize)
                base.faces[face] = pixels;
            for (std::size_t i = 0; i < pixels.size(); ++i)
                Store(output.envCubemapPixels.data() + offset + i * 8, pixels[i]);
            offset += pixels.size() * 8;
            if (size > 1)
                pixels = Downsample(pixels, size);
        }
        return Result<void>::Ok();
    }));
    DUCT_TRY_ASSIGN(auto filtered, PrepareCubePrefilter(base));
    const RadianceSampling sampling{
        .radiance =
            [&](math::float3 direction) { return SampleEquirectangular(source, direction); },
        .tangentAxis = {0, 1, 0}};
    DUCT_TRY(run(12, [&](std::uint32_t item) -> Result<void> {
        if (item >= 6)
            return PrefilterCubeFace(base, item - 6, filtered.pixels, p.prefilterSamples, cancelled,
                                     sampling);
        const auto size = p.irradianceSize;
        const auto face = item;
        for (std::uint32_t y = 0; y < size; ++y) {
            if (cancelled.load(std::memory_order_relaxed))
                return Cancelled();
            for (std::uint32_t x = 0; x < size; ++x) {
                const auto normal =
                    CubeDirection(face, 2 * (static_cast<float>(x) + .5F) / size - 1,
                                  2 * (static_cast<float>(y) + .5F) / size - 1);
                const auto up =
                    std::abs(normal.y) < .999F ? math::float3{0, 1, 0} : math::float3{1, 0, 0};
                const auto tangent = math::Normalize(math::Cross(up, normal));
                const auto bitangent = math::Cross(normal, tangent);
                math::float4 sum{};
                for (std::uint32_t sample = 0; sample < p.irradianceSamples; ++sample) {
                    const float v = RadicalInverse(sample);
                    const float phi =
                        2 * math::kPi * static_cast<float>(sample) / p.irradianceSamples;
                    const auto direction = tangent * (std::cos(phi) * std::sqrt(v)) +
                                           bitangent * (std::sin(phi) * std::sqrt(v)) +
                                           normal * std::sqrt(1 - v);
                    sum += SampleEquirectangular(source, direction);
                }
                Store(output.irradiancePixels.data() +
                          (static_cast<std::size_t>(face) * size * size +
                           static_cast<std::size_t>(y) * size + x) *
                              8,
                      sum * (math::kPi / p.irradianceSamples));
            }
        }
        return Result<void>::Ok();
    }));
    output.prefilterPixels = std::move(filtered.pixels);
    DUCT_TRY(resource::ValidateEnvironmentResourceDesc(output));
    return Result<resource::EnvironmentResourceDesc>::Ok(std::move(output));
}
} // namespace duct::render_assets
