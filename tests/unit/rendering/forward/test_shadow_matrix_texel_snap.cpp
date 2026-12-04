#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/pipelines/forward/cascaded_shadow_manager.h"
#include "engine/rendering/pipelines/forward/forward_geometry_pass.h"

#include <array>
#include <cmath>
#include <gtest/gtest.h>

using namespace duct;
using render_pipeline_forward::CascadedShadowManager;

namespace {

auto CameraWithPose(bool orthographic, math::float3 eye, math::float3 forward)
    -> scene_renderer::RenderViewData {
    scene_renderer::RenderViewData camera;
    camera.hasActiveCamera = true;
    camera.cameraPosition = eye;
    camera.viewMatrix = math::float4x4::TryLookAt(eye, eye + forward, {0, 1, 0}).Unwrap();
    camera.projectionMatrix =
        orthographic
            ? math::float4x4::Ortho(-20, 20, -10, 10, -100, 100)
            : math::float4x4::TryPerspective(math::kPi / 3, 16.0F / 9, 0.1F, 1000).Unwrap();
    return camera;
}

void ExpectSameWorldTexelPhase(const CascadedShadowManager& first,
                               const CascadedShadowManager& second) {
    constexpr math::float4 worldPoint{2.13F, -1.7F, -3.23F, 1};
    for (std::size_t i = 0; i < first.Cascades().size(); ++i) {
        SCOPED_TRACE(i);
        const auto& a = first.Cascades()[i];
        const auto& b = second.Cascades()[i];
        EXPECT_FLOAT_EQ(a.texelWorld, b.texelWorld);
        for (std::size_t axis = 0; axis < 2; ++axis)
            for (std::size_t column = 0; column < 3; ++column)
                EXPECT_FLOAT_EQ(a.shadowMatrix.m[column][axis], b.shadowMatrix.m[column][axis]);
        const auto delta = (b.shadowMatrix * worldPoint - a.shadowMatrix * worldPoint) *
                           (0.5F * render_pipeline_forward::kShadowMapSize);
        // Integer motion in texture space preserves the fractional coordinate, including wrap.
        EXPECT_NEAR(delta.x, std::round(delta.x), 0.001F);
        EXPECT_NEAR(delta.y, std::round(delta.y), 0.001F);
    }
}

class ShadowProjectionStability : public ::testing::TestWithParam<bool> {};

TEST_P(ShadowProjectionStability, RotationPreservesScaleAndWorldTexelPhase) {
    const math::float3 eye{4, 3, -2};
    CascadedShadowManager first;
    ASSERT_TRUE(first.Update(CameraWithPose(GetParam(), eye, {0, 0, -1}), {0.35F, 0.8F, 0.45F}, 100)
                    .IsOk());
    for (const auto forward : std::array{math::float3{1, 0, 0}, math::float3{-0.3F, 0.8F, 0.6F},
                                         math::float3{0.3F, -0.5F, -0.9F}}) {
        CascadedShadowManager rotated;
        ASSERT_TRUE(
            rotated.Update(CameraWithPose(GetParam(), eye, forward), {0.35F, 0.8F, 0.45F}, 100)
                .IsOk());
        ExpectSameWorldTexelPhase(first, rotated);
    }
}

TEST_P(ShadowProjectionStability, TranslationPreservesScaleAndWorldTexelPhase) {
    CascadedShadowManager first;
    ASSERT_TRUE(
        first.Update(CameraWithPose(GetParam(), {0, 0, 0}, {0, 0, -1}), {0.35F, 0.8F, 0.45F}, 100)
            .IsOk());
    for (const auto eye : std::array{math::float3{0.013F, 0, 0}, math::float3{0, -7.91F, 0},
                                     math::float3{0, 0, 9.23F}, math::float3{1000.25F, 37, -45}}) {
        CascadedShadowManager translated;
        ASSERT_TRUE(
            translated
                .Update(CameraWithPose(GetParam(), eye, {0, 0, -1}), {0.35F, 0.8F, 0.45F}, 100)
                .IsOk());
        ExpectSameWorldTexelPhase(first, translated);
    }
}

TEST_P(ShadowProjectionStability, AllSplitAndBlendCornersAreCoveredAfterSnapping) {
    const auto camera = CameraWithPose(GetParam(), {11.23F, -4.7F, 3.91F}, {0.6F, 0.2F, -0.8F});
    const auto inverseView = camera.viewMatrix.TryInverse().Unwrap();
    CascadedShadowManager manager;
    ASSERT_TRUE(manager.Update(camera, {0.35F, 0.8F, 0.45F}, 100).IsOk());
    for (std::size_t i = 0; i < manager.Cascades().size(); ++i) {
        SCOPED_TRACE(i);
        const auto& cascade = manager.Cascades()[i];
        float start = i == 0 ? manager.NearDepth() : manager.Cascades()[i - 1].splitDepth;
        if (i > 0) {
            const float previous =
                i == 1 ? manager.NearDepth() : manager.Cascades()[i - 2].splitDepth;
            start -= (start - previous) * render_pipeline_forward::kShadowBlendFraction;
        }
        for (const float depth : {start, cascade.splitDepth}) {
            const float halfHeight = GetParam() ? 10 : depth * std::tan(math::kPi / 6);
            const float halfWidth = GetParam() ? 20 : halfHeight * 16.0F / 9;
            for (const float x : {-1.0F, 1.0F})
                for (const float y : {-1.0F, 1.0F}) {
                    const auto world =
                        inverseView * math::float4{x * halfWidth, y * halfHeight, -depth, 1};
                    const auto clip = cascade.shadowMatrix * world;
                    EXPECT_LE(std::abs(clip.x), 1.00001F);
                    EXPECT_LE(std::abs(clip.y), 1.00001F);
                    EXPECT_GE(clip.z, -0.00001F);
                    EXPECT_LE(clip.z, 1.00001F);
                }
        }
    }
}

INSTANTIATE_TEST_SUITE_P(CameraKinds, ShadowProjectionStability, ::testing::Bool());

TEST(CascadedShadows, OrthographicSplitsPreserveTheFullSignedClipRange) {
    CascadedShadowManager manager;
    ASSERT_TRUE(manager.Update(CameraWithPose(true, {0, 0, 0}, {0, 0, -1}), {0, 1, 0}, 100).IsOk());
    EXPECT_FLOAT_EQ(manager.NearDepth(), -100);
    const std::array expected{-50.0F, 0.0F, 50.0F, 100.0F};
    for (std::size_t i = 0; i < expected.size(); ++i)
        EXPECT_FLOAT_EQ(manager.Cascades()[i].splitDepth, expected[i]);
}

TEST(CascadedShadows, DistanceLimitsCoverageAndNearCascadeResolution) {
    const auto camera = CameraWithPose(false, {0, 0, 0}, {0, 0, -1});
    CascadedShadowManager manager;
    ASSERT_TRUE(manager.Update(camera, {0, 1, 0}, 100).Unwrap());
    EXPECT_LE(manager.Cascades()[0].splitDepth, 10.0F);
    EXPECT_FLOAT_EQ(manager.Cascades().back().splitDepth, 100);
    const auto nearTexel = manager.Cascades()[0].texelWorld;
    ASSERT_TRUE(manager.Update(camera, {0, 1, 0}, 2000).Unwrap());
    // Inverting a float perspective matrix incurs finite far-plane reconstruction error.
    EXPECT_NEAR(manager.Cascades().back().splitDepth, 1000, 0.6F);
    EXPECT_GT(manager.Cascades()[0].texelWorld, nearTexel * 8);
    EXPECT_FALSE(manager.Update(camera, {0, 1, 0}, 0.05F).Unwrap());
}

TEST(CascadedShadows, EachDrawListExcludesCastersOutsideItsOrthographicBox) {
    render_pipeline_forward::GeometryDraws draws;
    const std::array bounds{math::AABB{{-0.5F, -0.5F, 0.2F}, {0.5F, 0.5F, 0.8F}},
                            math::AABB{{9.5F, -0.5F, 0.2F}, {10.5F, 0.5F, 0.8F}},
                            math::AABB{{-0.5F, -0.5F, -2}, {0.5F, 0.5F, -1}}};
    std::array<render_pipeline_forward::CascadeData, 4> cascades;
    cascades[1].shadowMatrix.m[3][0] = -10;
    cascades[2].shadowMatrix.m[3][2] = 2;
    cascades[3].shadowMatrix.m[3][1] = -10;
    render_pipeline_forward::CullShadowCasters(draws, bounds, cascades);
    EXPECT_EQ(draws.visibleShadowCasterIndices, (std::vector<std::size_t>{0, 1, 2}));
    EXPECT_EQ(draws.cascadeCasters[0], (std::vector<std::size_t>{0}));
    EXPECT_EQ(draws.cascadeCasters[1], (std::vector<std::size_t>{1}));
    EXPECT_EQ(draws.cascadeCasters[2], (std::vector<std::size_t>{2}));
    EXPECT_TRUE(draws.cascadeCasters[3].empty());
    // A subsequent frame does not retain indices from the previous view.
    render_pipeline_forward::CullShadowCasters(draws, {}, cascades);
    EXPECT_TRUE(draws.visibleShadowCasterIndices.empty());
    for (const auto& list : draws.cascadeCasters)
        EXPECT_TRUE(list.empty());
}

TEST(CascadedShadows, PreparedCasterUnionKeepsIndicesAfterDiscardingSourceEntries) {
    render_pipeline_forward::GeometryDraws draws;
    const std::array bounds{math::AABB{{99, 99, 0}, {100, 100, 1}},
                            math::AABB{{-0.5F, -0.5F, 0.2F}, {0.5F, 0.5F, 0.8F}},
                            math::AABB{{99, 99, 0}, {100, 100, 1}},
                            math::AABB{{4.5F, -0.5F, 0.2F}, {5.5F, 0.5F, 0.8F}}};
    std::array<render_pipeline_forward::CascadeData, 4> cascades;
    cascades[1].shadowMatrix.m[3][0] = -5;
    render_pipeline_forward::CullShadowCasters(draws, bounds, cascades);
    EXPECT_EQ(draws.visibleShadowCasterIndices, (std::vector<std::size_t>{1, 3}));
    EXPECT_EQ(draws.cascadeCasters[0], (std::vector<std::size_t>{0}));
    EXPECT_EQ(draws.cascadeCasters[1], (std::vector<std::size_t>{1}));
    EXPECT_EQ(draws.cascadeCasters[2], (std::vector<std::size_t>{0}));
    EXPECT_EQ(draws.cascadeCasters[3], (std::vector<std::size_t>{0}));
}

TEST(CascadedShadows, UpstreamCasterBoundsExtendOnlyDepthCoverage) {
    const auto camera = CameraWithPose(true, {0, 0, 0}, {0, 0, -1});
    const std::array bounds{math::AABB{{-1, 1000, -1}, {1, 1002, 1}}};
    CascadedShadowManager withoutCaster;
    CascadedShadowManager withCaster;
    ASSERT_TRUE(withoutCaster.Update(camera, {0, 1, 0}, 100).IsOk());
    ASSERT_TRUE(withCaster.Update(camera, {0, 1, 0}, 100, bounds).IsOk());
    for (std::size_t i = 0; i < withCaster.Cascades().size(); ++i) {
        const auto& cascade = withCaster.Cascades()[i];
        EXPECT_FLOAT_EQ(cascade.texelWorld, withoutCaster.Cascades()[i].texelWorld);
        EXPECT_GT(cascade.depthRange, withoutCaster.Cascades()[i].depthRange);
        const auto nearClip = cascade.shadowMatrix * math::float4{0, 1002, 0, 1};
        EXPECT_NEAR(nearClip.z, 0, 0.000001F);
    }
}

TEST(CascadedShadows, TexelDepthConversionTracksWorldSizeAcrossCascadesAndDepthRanges) {
    const auto camera = CameraWithPose(false, {0, 0, 0}, {0, 0, -1});
    const std::array bounds{math::AABB{{-1, 10000, -1}, {1, 10001, 1}}};
    for (const bool distantCaster : {false, true}) {
        CascadedShadowManager manager;
        ASSERT_TRUE(manager
                        .Update(camera, {0, 1, 0}, 100,
                                distantCaster ? std::span<const math::AABB>{bounds}
                                              : std::span<const math::AABB>{})
                        .IsOk());
        for (const auto& cascade : manager.Cascades()) {
            const float worldOffset = 1.75F * cascade.texelWorld;
            const auto original = cascade.shadowMatrix * math::float4{0, 0, 0, 1};
            const auto offset = cascade.shadowMatrix * math::float4{0, worldOffset, 0, 1};
            const float converted = worldOffset / cascade.depthRange;
            EXPECT_NEAR(original.z - offset.z, converted, 0.0000002F);
            EXPECT_NEAR(converted * cascade.depthRange, worldOffset, 0.00001F);
        }
    }
}

TEST(RefractedShadow, MapsTheSunlitPathBelowStillWaterToItsEntryPoint) {
    using render_pipeline_forward::BuildRefractedShadow;
    constexpr float sea = 1.5F;
    const math::float3 eye{100.3F, 6, -40.7F};
    EXPECT_FALSE(BuildRefractedShadow(eye, sea, {0.3F, -0.2F, 0.4F}).has_value());
    EXPECT_FALSE(BuildRefractedShadow(eye, sea, {0.6F, 0.0F, 0.8F}).has_value());

    const math::float3 towardSun{0.5F, 0.6F, -0.4F};
    const auto built = BuildRefractedShadow(eye, sea, towardSun);
    ASSERT_TRUE(built.has_value());
    math::float3 ray;
    ASSERT_TRUE(math::Refract(-math::Normalize(towardSun), {0, 1, 0}, 1.0F / 1.333F, ray));
    const math::float3 entry{97.0F, sea, -31.0F};
    for (std::size_t level = 0; level < render_pipeline_forward::kRefractedShadowLevels; ++level) {
        SCOPED_TRACE(level);
        const auto& clipFromWorld = built->clipFromWorld[level];
        const float extent = render_pipeline_forward::kRefractedShadowExtent[level];
        const float texel = extent / render_pipeline_forward::kRefractedShadowSize;
        // The level centres on the eye's column, snapped to whole texels.
        const auto centre = clipFromWorld * math::float4{eye.x, sea, eye.z, 1};
        EXPECT_LE(std::abs(centre.x) * 0.5F * extent, 0.5F * texel + 1e-4F);
        EXPECT_LE(std::abs(centre.y) * 0.5F * extent, 0.5F * texel + 1e-4F);
        const auto atEntry = clipFromWorld * math::float4{entry.x, entry.y, entry.z, 1};
        EXPECT_NEAR(atEntry.z, 0, 1e-6F);
        for (const float path : {0.5F, 7.0F, 40.0F}) {
            const auto p = entry + ray * path;
            const auto clip = clipFromWorld * math::float4{p.x, p.y, p.z, 1};
            EXPECT_NEAR(clip.x, atEntry.x, 1e-4F) << path;
            EXPECT_NEAR(clip.y, atEntry.y, 1e-4F) << path;
            EXPECT_NEAR(clip.z, path / render_pipeline_forward::kRefractedShadowPath, 1e-5F);
            EXPECT_NEAR(clip.w, 1, 1e-6F);
        }
        // Above the still water lies before the near plane.
        EXPECT_LT((clipFromWorld * math::float4{entry.x, sea + 0.5F, entry.z, 1}).z, 0);
    }

    // Casters above the water belong to the cascades alone.
    render_pipeline_forward::GeometryDraws draws;
    const std::array bounds{math::AABB{{96, sea + 1, -32}, {98, sea + 1.25F, -30}},
                            math::AABB{{96, sea - 3, -32}, {98, sea - 2, -30}},
                            math::AABB{{96, sea - 3, -32}, {98, sea + 1, -30}}};
    render_pipeline_forward::CullShadowCasters(draws, bounds, {}, nullptr, built->clipFromWorld);
    EXPECT_EQ(draws.visibleShadowCasterIndices, (std::vector<std::size_t>{1, 2}));
    for (const auto& level : draws.refractedShadowCasters)
        EXPECT_EQ(level, (std::vector<std::size_t>{0, 1}));
}

} // namespace
