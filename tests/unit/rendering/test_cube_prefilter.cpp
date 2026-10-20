#include "engine/core/error/result_macros.h"
#include "engine/core/math/packing.h"
#include "engine/rendering/render_assets/environment/cube_prefilter.h"

#include <gtest/gtest.h>

#include <atomic>
#include <cstring>

namespace {
auto FilterStage(const duct::render_assets::CubeRadiance& source,
                 duct::resource::ReflectionProbeResourceDesc metadata, std::uint32_t samples,
                 const std::atomic_bool& cancelled)
    -> duct::Result<duct::resource::ReflectionProbeResourceDesc> {
    DUCT_TRY_ASSIGN(auto output,
                    duct::render_assets::PrepareReflectionCube(source, std::move(metadata)));
    for (std::uint32_t face = 0; face < 6; ++face)
        DUCT_TRY(
            duct::render_assets::PrefilterReflectionFace(source, face, output, samples, cancelled));
    return duct::Result<duct::resource::ReflectionProbeResourceDesc>::Ok(std::move(output));
}
auto Metadata() -> duct::resource::ReflectionProbeResourceDesc {
    return {.probeId = {0x78, 1}};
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
    auto filtered = FilterStage(cube, Metadata(), 8, cancelled);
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
    auto result = FilterStage(cube, Metadata(), 1024, cancelled);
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
    auto stopped = FilterStage(cube, Metadata(), 8, cancelled);
    ASSERT_TRUE(stopped.IsErr());
    EXPECT_EQ(stopped.GetError().Code(), duct::ErrorCode::OperationCancelled);
    cancelled = false;
    cube.faces[5].clear();
    auto incomplete = FilterStage(cube, Metadata(), 8, cancelled);
    ASSERT_TRUE(incomplete.IsErr());
    EXPECT_EQ(incomplete.GetError().Code(), duct::ErrorCode::InvalidData);
}
} // namespace
