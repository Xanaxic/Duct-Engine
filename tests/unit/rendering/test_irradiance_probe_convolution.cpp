#include "engine/core/math/packing.h"
#include "engine/rendering/render_assets/environment/irradiance_probe_convolution.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

using namespace duct;
namespace {
auto Cube(math::float4 value, std::uint32_t size = 32) -> render_assets::CubeRadiance {
    render_assets::CubeRadiance cube{.size = size};
    for (auto& face : cube.faces)
        face.assign(std::size_t(size) * size, value);
    return cube;
}
const std::atomic_bool kRunning{false};

TEST(IrradianceProbeRelocation, BackfacingProbeEscapesTowardTheNearestBackHit) {
    auto cube = Cube({0, 0, 0, -10}, 1);
    cube.faces[0][0].w = -.1F;
    const auto moved = render_assets::RelocateIrradianceProbe(cube, {2, 4, 6}, {}, kRunning);
    ASSERT_TRUE(moved.IsOk()) << FormatError(moved.GetError());
    EXPECT_NEAR(moved.Unwrap().x, .35F, 1e-6F);
    EXPECT_FLOAT_EQ(moved.Unwrap().y, 0);
    EXPECT_FLOAT_EQ(moved.Unwrap().z, 0);
}
TEST(IrradianceProbeRelocation, FrontFacingProbeMovesAwayAndClampsToItsOwnCell) {
    auto cube = Cube({0, 0, 0, 65504}, 1);
    cube.faces[4][0].w = .1F;
    const auto moved =
        render_assets::RelocateIrradianceProbe(cube, {2, 4, 6}, {.2F, .4F, -2.6F}, kRunning);
    ASSERT_TRUE(moved.IsOk());
    EXPECT_FLOAT_EQ(moved.Unwrap().x, .2F);
    EXPECT_FLOAT_EQ(moved.Unwrap().y, .4F);
    EXPECT_NEAR(moved.Unwrap().z, -2.7F, 1e-6F);
}
TEST(IrradianceProbeRelocation, EmptySpaceRetainsTheOffsetFromThePreviousIteration) {
    const auto unchanged = render_assets::RelocateIrradianceProbe(
        Cube({0, 0, 0, 65504}, 1), {2, 4, 6}, {.2F, -.4F, .6F}, kRunning);
    ASSERT_TRUE(unchanged.IsOk());
    EXPECT_FLOAT_EQ(unchanged.Unwrap().x, .2F);
    EXPECT_FLOAT_EQ(unchanged.Unwrap().y, -.4F);
    EXPECT_FLOAT_EQ(unchanged.Unwrap().z, .6F);
}
TEST(IrradianceProbeRelocation, CancellationReturnsNoPartialOffset) {
    const std::atomic_bool cancelled{true};
    const auto moved =
        render_assets::RelocateIrradianceProbe(Cube({0, 0, 0, -1}, 1), {2, 2, 2}, {}, cancelled);
    ASSERT_TRUE(moved.IsErr());
    EXPECT_EQ(moved.GetError().Code(), ErrorCode::OperationCancelled);
}

TEST(IrradianceProbeConvolution, UniformRadianceProducesPiTimesRadianceAndValidBlackIsRetained) {
    for (auto [radiance, size] :
         {std::pair{0.0F, 32U}, std::pair{2.0F, 32U}, std::pair{0.0F, 64U}, std::pair{2.0F, 64U}}) {
        auto result = render_assets::ConvolveIrradianceProbe(
            Cube({radiance, radiance, radiance, 65504}, size), 8, true, kRunning);
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        EXPECT_TRUE(result.Unwrap().IsValid());
        for (std::size_t i = 0; i < result.Unwrap().irradiance.size(); i += 4) {
            EXPECT_NEAR(math::HalfBitsToFloat(result.Unwrap().irradiance[i]), radiance * math::kPi,
                        .01 * std::max(1.0F, radiance * math::kPi));
            EXPECT_FLOAT_EQ(math::HalfBitsToFloat(result.Unwrap().irradiance[i + 3]), 1);
        }
        for (auto channel : result.Unwrap().distance)
            EXPECT_FLOAT_EQ(math::HalfBitsToFloat(channel), 1);
    }
}
TEST(IrradianceProbeConvolution, ClosedSolidCubeInteriorIsEntirelyBackfacingAndInvalid) {
    auto cube = Cube({0, 0, 0, -1});
    for (std::uint32_t f = 0; f < 6; ++f)
        for (std::uint32_t y = 0; y < 32; ++y)
            for (std::uint32_t x = 0; x < 32; ++x) {
                const auto d =
                    render_assets::CubeDirection(f, 2 * (x + .5F) / 32 - 1, 2 * (y + .5F) / 32 - 1);
                cube.faces[f][y * 32 + x].w =
                    -1 / std::max({std::abs(d.x), std::abs(d.y), std::abs(d.z)});
            }
    auto result = render_assets::ConvolveIrradianceProbe(cube, 8, true, kRunning);
    ASSERT_TRUE(result.IsOk());
    EXPECT_FLOAT_EQ(result.Unwrap().backfaceFraction, 1);
    EXPECT_FALSE(result.Unwrap().IsValid());
    for (std::size_t i = 3; i < result.Unwrap().irradiance.size(); i += 4)
        EXPECT_FLOAT_EQ(math::HalfBitsToFloat(result.Unwrap().irradiance[i]), 1);
}
TEST(IrradianceProbeConvolution, ClassificationUsesSolidAngleAndStrictlyGreaterThanQuarter) {
    auto cube = Cube({1, 1, 1, 2});
    for (auto& p : cube.faces[0])
        p.w = -2;
    for (std::uint32_t y = 0; y < 16; ++y)
        for (std::uint32_t x = 0; x < 32; ++x)
            cube.faces[1][y * 32 + x].w = -2;
    auto exact = render_assets::ConvolveIrradianceProbe(cube, 8, false, kRunning);
    ASSERT_TRUE(exact.IsOk());
    EXPECT_NEAR(exact.Unwrap().backfaceFraction, .25F, 1e-6F);
    EXPECT_TRUE(exact.Unwrap().IsValid());
    cube.faces[1][16 * 32 + 16].w = -2;
    auto over = render_assets::ConvolveIrradianceProbe(cube, 8, false, kRunning);
    ASSERT_TRUE(over.IsOk());
    EXPECT_FALSE(over.Unwrap().IsValid());
}
TEST(IrradianceProbeConvolution, DistanceIsClampedAndSquaredBeforeAngularFiltering) {
    auto cube = Cube({0, 0, 0, 2});
    for (auto& p : cube.faces[0])
        p.w = 6;
    auto result = render_assets::ConvolveIrradianceProbe(cube, 4, true, kRunning);
    ASSERT_TRUE(result.IsOk());
    bool mixed = false;
    for (std::size_t i = 0; i < result.Unwrap().distance.size(); i += 2) {
        const float mean = math::HalfBitsToFloat(result.Unwrap().distance[i]);
        const float square = math::HalfBitsToFloat(result.Unwrap().distance[i + 1]);
        EXPECT_GE(mean, .5F);
        EXPECT_LE(mean, 1);
        EXPECT_GE(square + .001F, mean * mean);
        if (mean > .55F && mean < .95F) {
            mixed = true;
            EXPECT_GT(square, mean * mean + .01F);
        }
    }
    EXPECT_TRUE(mixed);
}
TEST(IrradianceProbeConvolution, OctahedralBordersAreFoldedCopiesIncludingCorners) {
    constexpr std::uint32_t n = 6;
    EXPECT_EQ(resource::IrradianceBorderSource(0, 0, n), (std::array<std::uint32_t, 2>{6, 6}));
    EXPECT_EQ(resource::IrradianceBorderSource(7, 0, n), (std::array<std::uint32_t, 2>{1, 6}));
    EXPECT_EQ(resource::IrradianceBorderSource(0, 3, n), (std::array<std::uint32_t, 2>{1, 4}));
    EXPECT_EQ(resource::IrradianceBorderSource(2, 0, n), (std::array<std::uint32_t, 2>{5, 1}));
    auto cube = Cube({0, 0, 0, 2});
    for (std::uint32_t f = 0; f < 6; ++f)
        for (auto& p : cube.faces[f])
            p.x = static_cast<float>(f);
    auto result = render_assets::ConvolveIrradianceProbe(cube, 8, true, kRunning);
    ASSERT_TRUE(result.IsOk());
    const auto& tile = result.Unwrap().irradiance;
    for (std::uint32_t x = 1; x <= n; ++x)
        for (std::uint32_t c = 0; c < 4; ++c) {
            EXPECT_EQ(tile[x * 4 + c], tile[(8 + 7 - x) * 4 + c]);
            EXPECT_EQ(tile[(7 * 8 + x) * 4 + c], tile[(6 * 8 + 7 - x) * 4 + c]);
        }
}
TEST(IrradianceProbeConvolution,
     SharedOctahedralDefinitionRoundTripsAxesSeamsAndOffAxisDirections) {
    for (auto p : {math::float3{1, 0, 0},
                   {-1, 0, 0},
                   {0, 1, 0},
                   {0, -1, 0},
                   {0, 0, 1},
                   {0, 0, -1},
                   {1, -2, 3},
                   {-3, 4, -5},
                   {0, -1, -2}}) {
        const auto result = math::UnpackNormalOctahedral(math::PackNormalOctahedral(p));
        const auto expected = math::Normalize(p);
        EXPECT_NEAR(result.x, expected.x, 1e-6F);
        EXPECT_NEAR(result.y, expected.y, 1e-6F);
        EXPECT_NEAR(result.z, expected.z, 1e-6F);
    }
}
TEST(IrradianceProbeConvolution,
     Fp16SignedDistanceAndStoredMomentsStayBelowOnePercentRelativeError) {
    float worstMean = 0, worstSquare = 0;
    for (unsigned h = math::FloatToHalfBits(.5F); h < math::FloatToHalfBits(30); ++h) {
        const float lo = math::HalfBitsToFloat(static_cast<std::uint16_t>(h));
        const float hi = math::HalfBitsToFloat(static_cast<std::uint16_t>(h + 1));
        const float mid = (lo + hi) * .5F;
        for (float s : {lo, std::nextafter(mid, lo), std::nextafter(mid, hi), hi})
            for (float sign : {-1.0F, 1.0F}) {
                const float quantized = math::HalfBitsToFloat(math::FloatToHalfBits(sign * s));
                const auto value = render_assets::IrradianceDistanceMoments(quantized, 30);
                const float first = math::HalfBitsToFloat(math::FloatToHalfBits(value.x));
                const float second = math::HalfBitsToFloat(math::FloatToHalfBits(value.y));
                const float reference = s / 30;
                worstMean = std::max(worstMean, std::abs(first - reference) / reference);
                worstSquare = std::max(worstSquare, std::abs(second - reference * reference) /
                                                        (reference * reference));
            }
    }
    std::printf("[GI_FP16] maxRelativeMean=%.9f maxRelativeSecondMoment=%.9f\n", worstMean,
                worstSquare);
    EXPECT_LT(worstMean, .01F);
    EXPECT_LT(worstSquare, .01F);
}
TEST(IrradianceProbeConvolution, LaterRoundsDoNotComputeDistance) {
    auto result = render_assets::ConvolveIrradianceProbe(Cube({1, 1, 1, 4}), 8, false, kRunning);
    ASSERT_TRUE(result.IsOk());
    for (auto bits : result.Unwrap().distance)
        EXPECT_EQ(bits, 0);
}
TEST(IrradianceProbeConvolution, CancellationReturnsNoPartialTile) {
    const std::atomic_bool cancelled{true};
    auto stopped = render_assets::ConvolveIrradianceProbe(Cube({1, 1, 1, 4}), 8, true, cancelled);
    ASSERT_TRUE(stopped.IsErr());
    EXPECT_EQ(stopped.GetError().Code(), ErrorCode::OperationCancelled);
}
} // namespace
