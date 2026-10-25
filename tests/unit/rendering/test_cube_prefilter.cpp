#include "engine/core/error/result_macros.h"
#include "engine/core/math/packing.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/render_assets/environment/cube_prefilter.h"
#include "engine/rendering/render_assets/environment/environment_convolution.h"

#include <gtest/gtest.h>

#include <atomic>
#include <cstring>

namespace {
auto FilterStage(const duct::render_assets::CubeRadiance& source, std::uint32_t samples,
                 const std::atomic_bool& cancelled)
    -> duct::Result<duct::render_assets::CubeMipChain> {
    DUCT_TRY_ASSIGN(auto output, duct::render_assets::PrepareCubePrefilter(source));
    for (std::uint32_t face = 0; face < 6; ++face)
        DUCT_TRY(duct::render_assets::PrefilterCubeFace(source, face, output.pixels, samples,
                                                        cancelled));
    return duct::Result<duct::render_assets::CubeMipChain>::Ok(std::move(output));
}
auto Pixel(const std::vector<std::byte>& bytes, std::size_t offset) -> duct::math::float3 {
    std::uint16_t values[4];
    std::memcpy(values, bytes.data() + offset, 8);
    return {duct::math::HalfBitsToFloat(values[0]), duct::math::HalfBitsToFloat(values[1]),
            duct::math::HalfBitsToFloat(values[2])};
}

TEST(CubePrefilter, LowSampleStageContainsEveryFaceAndMipIncludingOneByOne) {
    duct::render_assets::CubeRadiance cube{.size = 4};
    for (auto& face : cube.faces)
        face.assign(16, {2, 3, 4, 1});
    const std::atomic_bool cancelled = false;
    auto filtered = FilterStage(cube, 8, cancelled);
    ASSERT_TRUE(filtered.IsOk()) << filtered.GetError().Message();
    const auto& output = filtered.Unwrap();
    EXPECT_EQ(output.size, 4U);
    EXPECT_EQ(output.mipLevels, 3U);
    ASSERT_EQ(output.pixels.size(), 6U * (16U + 4U + 1U) * 8U);
    for (std::size_t offset = 0; offset < output.pixels.size(); offset += 8) {
        const auto rgb = Pixel(output.pixels, offset);
        EXPECT_NEAR(rgb.x, 2, 0.002);
        EXPECT_NEAR(rgb.y, 3, 0.004);
        EXPECT_NEAR(rgb.z, 4, 0.004);
    }
}

TEST(CubePrefilter, RoughnessOneMatchesCosineIntegralOfKnownDirectionalRadiance) {
    duct::render_assets::CubeRadiance cube{.size = 16};
    for (std::uint32_t face = 0; face < 6; ++face) {
        for (std::uint32_t y = 0; y < cube.size; ++y)
            for (std::uint32_t x = 0; x < cube.size; ++x) {
                const auto direction = duct::render_assets::CubeDirection(
                    face, 2 * (static_cast<float>(x) + .5F) / cube.size - 1,
                    2 * (static_cast<float>(y) + .5F) / cube.size - 1);
                cube.faces[face].push_back({2 + direction.z, 2 + direction.z, 2 + direction.z, 1});
            }
    }
    const std::atomic_bool cancelled = false;
    auto result = FilterStage(cube, 1024, cancelled);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto faceBytes = result.Unwrap().pixels.size() / 6;
    // For roughness=1 GGX samples L uniformly over the hemisphere. N.L weighting gives
    // integral L(d)cos(theta)/pi = 2 + (2/3)N.z, independent of the implementation's selector.
    const float expected[]{2, 2, 2, 2, 2 + 2.0F / 3, 2 - 2.0F / 3};
    for (std::size_t face = 0; face < 6; ++face)
        EXPECT_NEAR(Pixel(result.Unwrap().pixels, (face + 1) * faceBytes - 8).x, expected[face],
                    .025F);
}

TEST(CubePrefilter, CancellationAndIncompleteInputReturnNoPublishableStage) {
    duct::render_assets::CubeRadiance cube{.size = 4};
    for (auto& face : cube.faces)
        face.assign(16, {2, 3, 4, 1});
    std::atomic_bool cancelled = true;
    auto stopped = FilterStage(cube, 8, cancelled);
    ASSERT_TRUE(stopped.IsErr());
    EXPECT_EQ(stopped.GetError().Code(), duct::ErrorCode::OperationCancelled);
    cancelled = false;
    cube.faces[5].clear();
    auto incomplete = FilterStage(cube, 8, cancelled);
    ASSERT_TRUE(incomplete.IsErr());
    EXPECT_EQ(incomplete.GetError().Code(), duct::ErrorCode::InvalidData);
}
} // namespace

TEST(EnvironmentConvolution, ConstantRadiancePreservesMipEnergyAndPiIrradiance) {
    using namespace duct;
    render_assets::EquirectangularRadiance source{.width = 4, .height = 2};
    source.pixels.assign(8, {1, 2, 3, 1});
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.workerCount = 2}).IsOk());
    const std::atomic_bool cancelled = false;
    auto result = render_assets::ConvolveEnvironment(source,
                                                     {.envSize = 4,
                                                      .irradianceSize = 2,
                                                      .irradianceSamples = 128,
                                                      .prefilterSize = 2,
                                                      .prefilterSamples = 64},
                                                     jobs, cancelled);
    ASSERT_TRUE(jobs.Shutdown().IsOk());
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto& output = result.Unwrap();
    EXPECT_EQ(output.envCubemapMipLevels, 3U);
    EXPECT_EQ(output.prefilterMipLevels, 2U);
    for (const auto& bytes : {output.envCubemapPixels, output.prefilterPixels})
        for (std::size_t offset = 0; offset < bytes.size(); offset += 8) {
            const auto pixel = Pixel(bytes, offset);
            EXPECT_NEAR(pixel.x, 1, .002F);
            EXPECT_NEAR(pixel.y, 2, .004F);
            EXPECT_NEAR(pixel.z, 3, .004F);
        }
    for (std::size_t offset = 0; offset < output.irradiancePixels.size(); offset += 8) {
        const auto pixel = Pixel(output.irradiancePixels, offset);
        EXPECT_NEAR(pixel.x, math::kPi, .002F);
        EXPECT_NEAR(pixel.y, 2 * math::kPi, .004F);
        EXPECT_NEAR(pixel.z, 3 * math::kPi, .008F);
    }
}

TEST(EnvironmentConvolution, PanoramaWrapsLongitudeAndClampsBothPoles) {
    using namespace duct;
    render_assets::EquirectangularRadiance source{.width = 4, .height = 2};
    constexpr std::array longitude{0.F, 2.F, 4.F, 8.F};
    for (unsigned y = 0; y < 2; ++y)
        for (unsigned x = 0; x < 4; ++x)
            source.pixels.push_back({longitude[x], 10.F * y, 0, 1});
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.workerCount = 2}).IsOk());
    const std::atomic_bool cancelled = false;
    auto result = render_assets::ConvolveEnvironment(source,
                                                     {.envSize = 1,
                                                      .irradianceSize = 1,
                                                      .irradianceSamples = 4,
                                                      .prefilterSize = 1,
                                                      .prefilterSamples = 4},
                                                     jobs, cancelled);
    ASSERT_TRUE(jobs.Shutdown().IsOk());
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    constexpr std::array red{3.F, 4.F, 3.F, 3.F, 6.F, 1.F};
    constexpr std::array green{5.F, 5.F, 0.F, 10.F, 5.F, 5.F};
    for (std::size_t face = 0; face < 6; ++face) {
        const auto pixel = Pixel(result.Unwrap().envCubemapPixels, face * 8);
        EXPECT_NEAR(pixel.x, red[face], .004F);
        EXPECT_NEAR(pixel.y, green[face], .008F);
    }
}

TEST(EnvironmentConvolution, CancelledWorkReturnsNoEnvironment) {
    using namespace duct;
    render_assets::EquirectangularRadiance source{.width = 2, .height = 1};
    source.pixels.assign(2, {1, 1, 1, 1});
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.workerCount = 2}).IsOk());
    const std::atomic_bool cancelled = true;
    auto result = render_assets::ConvolveEnvironment(source,
                                                     {.envSize = 2,
                                                      .irradianceSize = 1,
                                                      .irradianceSamples = 4,
                                                      .prefilterSize = 1,
                                                      .prefilterSamples = 4},
                                                     jobs, cancelled);
    ASSERT_TRUE(jobs.Shutdown().IsOk());
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::OperationCancelled);
}

TEST(EnvironmentConvolution, RoughnessBroadensDirectionalRadianceAndRepeatedJobsAreDeterministic) {
    using namespace duct;
    render_assets::EquirectangularRadiance source{.width = 16, .height = 8};
    for (unsigned y = 0; y < source.height; ++y)
        for (unsigned x = 0; x < source.width; ++x) {
            const float theta = (static_cast<float>(y) + .5F) / source.height * math::kPi;
            const float phi = ((static_cast<float>(x) + .5F) / source.width - .5F) * 2 * math::kPi;
            const float direction = std::sin(theta) * std::cos(phi);
            source.pixels.push_back({direction > .85F ? 8.F : .25F, 0, 0, 1});
        }
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.workerCount = 2}).IsOk());
    const std::atomic_bool cancelled = false;
    const render_assets::EnvironmentConvolutionParameters p{.envSize = 16,
                                                            .irradianceSize = 2,
                                                            .irradianceSamples = 16,
                                                            .prefilterSize = 8,
                                                            .prefilterSamples = 32};
    auto first = render_assets::ConvolveEnvironment(source, p, jobs, cancelled);
    auto repeated = render_assets::ConvolveEnvironment(source, p, jobs, cancelled);
    ASSERT_TRUE(jobs.Shutdown().IsOk());
    ASSERT_TRUE(first.IsOk());
    ASSERT_TRUE(repeated.IsOk());
    const auto& output = first.Unwrap();
    EXPECT_EQ(output.envCubemapPixels, repeated.Unwrap().envCubemapPixels);
    EXPECT_EQ(output.irradiancePixels, repeated.Unwrap().irradiancePixels);
    EXPECT_EQ(output.prefilterPixels, repeated.Unwrap().prefilterPixels);
    float peak = 0;
    for (std::size_t texel = 0; texel < 64; ++texel)
        peak = std::max(peak, Pixel(output.prefilterPixels, texel * 8).x);
    const auto rough = Pixel(output.prefilterPixels, (64 + 16 + 4) * 8).x;
    EXPECT_GT(peak, rough);
}

TEST(EnvironmentConvolution, HalfStorageSaturatesFiniteBrightRadianceAcrossEveryOutput) {
    using namespace duct;
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.workerCount = 2}).IsOk());
    const std::atomic_bool cancelled = false;
    for (const auto radiance : {65504.F, 65536.F, 70144.F}) {
        SCOPED_TRACE(radiance);
        render_assets::EquirectangularRadiance source{.width = 8, .height = 4};
        source.pixels.assign(32, {radiance, radiance, radiance, 1});
        auto result = render_assets::ConvolveEnvironment(source,
                                                         {.envSize = 4,
                                                          .irradianceSize = 2,
                                                          .irradianceSamples = 16,
                                                          .prefilterSize = 4,
                                                          .prefilterSamples = 16},
                                                         jobs, cancelled);
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        const auto& output = result.Unwrap();
        for (const auto* bytes :
             {&output.envCubemapPixels, &output.irradiancePixels, &output.prefilterPixels}) {
            for (std::size_t offset = 0; offset < bytes->size(); offset += 8) {
                SCOPED_TRACE(offset);
                const auto pixel = Pixel(*bytes, offset);
                EXPECT_TRUE(math::IsFinite(pixel));
                // At the endpoint, float accumulation can land just below 65504;
                // the existing half conversion truncates by at most one FP16 ULP (32).
                const float tolerance = radiance == 65504.F ? 32.F : 0.F;
                EXPECT_NEAR(pixel.x, 65504.F, tolerance);
                EXPECT_NEAR(pixel.y, 65504.F, tolerance);
                EXPECT_NEAR(pixel.z, 65504.F, tolerance);
            }
        }
    }
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

TEST(EnvironmentConvolution, LocalHighlightRemainsUnclippedUntilHalfStorage) {
    using namespace duct;
    render_assets::EquirectangularRadiance source{.width = 8, .height = 4};
    source.pixels.assign(32, {0, 0, 0, 1});
    source.pixels[12] = {70144, 70144, 70144, 1};
    auto clipped = source;
    clipped.pixels[12] = {65504, 65504, 65504, 1};
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.workerCount = 2}).IsOk());
    const std::atomic_bool cancelled = false;
    const render_assets::EnvironmentConvolutionParameters parameters{.envSize = 8,
                                                                     .irradianceSize = 2,
                                                                     .irradianceSamples = 64,
                                                                     .prefilterSize = 8,
                                                                     .prefilterSamples = 64};
    auto result = render_assets::ConvolveEnvironment(source, parameters, jobs, cancelled);
    auto earlyClipped = render_assets::ConvolveEnvironment(clipped, parameters, jobs, cancelled);
    ASSERT_TRUE(jobs.Shutdown().IsOk());
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    ASSERT_TRUE(earlyClipped.IsOk()) << FormatError(earlyClipped.GetError());
    const auto& output = result.Unwrap();
    for (const auto* bytes :
         {&output.envCubemapPixels, &output.irradiancePixels, &output.prefilterPixels})
        for (std::size_t offset = 0; offset < bytes->size(); offset += 8) {
            SCOPED_TRACE(offset);
            const auto pixel = Pixel(*bytes, offset);
            EXPECT_TRUE(math::IsFinite(pixel));
            EXPECT_GE(pixel.x, 0);
            EXPECT_LE(pixel.x, 65504);
        }
    EXPECT_NE(output.irradiancePixels, earlyClipped.Unwrap().irradiancePixels);
    EXPECT_NE(output.prefilterPixels, earlyClipped.Unwrap().prefilterPixels);
}

TEST(CubePrefilter, NonFiniteIntermediateReturnsNoPublishableStage) {
    duct::render_assets::CubeRadiance cube{.size = 2};
    for (auto& face : cube.faces)
        face.assign(4, {1e38F, 1e38F, 1e38F, 1});
    const std::atomic_bool cancelled = false;
    auto result = FilterStage(cube, 64, cancelled);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}
