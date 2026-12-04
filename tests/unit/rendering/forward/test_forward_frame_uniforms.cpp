#include "engine/core/math/epsilon.h"
#include "engine/rendering/pipelines/forward/analytic_height_fog.inl"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_lighting.h"

#include <cstddef>
#include <gtest/gtest.h>

using namespace duct;

TEST(ForwardFrameUniforms, ForwardFrameUniformLayout) {
    static_assert(sizeof(render_pipeline_forward::FrameUniforms) == 368);
    static_assert(alignof(render_pipeline_forward::FrameUniforms) == 16);
    static_assert(offsetof(render_pipeline_forward::FrameUniforms, viewProjection) == 0);
    static_assert(offsetof(render_pipeline_forward::FrameUniforms, inverseViewProjection) == 64);
    static_assert(offsetof(render_pipeline_forward::FrameUniforms, cameraPosition) == 128);
    static_assert(offsetof(render_pipeline_forward::FrameUniforms, lightDirectionIntensity) == 144);
    static_assert(offsetof(render_pipeline_forward::FrameUniforms, lightColorAmbient) == 160);
    static_assert(offsetof(render_pipeline_forward::FrameUniforms, environmentFlags) == 176);
    static_assert(offsetof(render_pipeline_forward::FrameUniforms, lightGrid) == 192);
    static_assert(offsetof(render_pipeline_forward::FrameUniforms, lightViewDepth) == 240);
}

TEST(ForwardFrameUniforms, ShadowUniformLayoutMatchesTheShaderBlocks) {
    using S = render_pipeline_forward::ShadowUniforms;
    static_assert(sizeof(S) == 512);
    static_assert(offsetof(S, flags) == 336);
    static_assert(offsetof(S, pcssParams) == 352);
    static_assert(offsetof(S, refractedShadow) == 368);
    static_assert(offsetof(S, underwater) == 496);
}

TEST(ForwardFrameUniforms, BuildFrameUniformsDisablesDirectionalLight) {
    scene_renderer::RenderViewData view;
    view.viewProjectionMatrix.m[0][0] = 2.0F;
    view.cameraPosition = duct::math::float3{1.0F, 2.0F, 3.0F};

    scene_renderer::RenderLightingData lighting;
    lighting.hasDirectionalLight = false;
    lighting.directionTowardLight = duct::math::float3{0.0F, -1.0F, 0.0F};
    lighting.intensity = 9.0F;

    auto uniformsResult = render_pipeline_forward::BuildFrameUniforms(view, lighting);
    ASSERT_TRUE(uniformsResult.IsOk()) << uniformsResult.GetError().Message();
    const auto uniforms = uniformsResult.Unwrap();
    EXPECT_TRUE(uniforms.viewProjection.m[0][0] == 2.0F);
    EXPECT_TRUE(uniforms.inverseViewProjection.m[0][0] == 0.5F);
    const duct::math::float4 expectedCamera{1.0F, 2.0F, 3.0F, 1.0F};
    EXPECT_TRUE(uniforms.cameraPosition == expectedCamera);
    EXPECT_TRUE(uniforms.lightDirectionIntensity.x == 0.0F);
    EXPECT_TRUE(uniforms.lightDirectionIntensity.y == -1.0F);
    EXPECT_TRUE(uniforms.lightDirectionIntensity.z == 0.0F);
    EXPECT_TRUE(uniforms.lightDirectionIntensity.w == 0.0F);
    EXPECT_TRUE(uniforms.environmentFlags[0] == 0U);
    EXPECT_TRUE(uniforms.environmentFlags[1] == 0U);
    EXPECT_TRUE(uniforms.environmentFlags[2] == 0U);
    EXPECT_TRUE(uniforms.environmentFlags[3] == 0U);
}

TEST(ForwardFrameUniforms, BuildFrameUniformsCopiesValidLighting) {
    scene_renderer::RenderViewData view;
    view.cameraPosition = duct::math::float3{-1.0F, 4.0F, 8.0F};

    scene_renderer::RenderLightingData lighting;
    lighting.hasDirectionalLight = true;
    lighting.status = scene_renderer::RenderLightingStatus::Valid;
    lighting.directionTowardLight = duct::math::float3{0.0F, -1.0F, 0.0F};
    lighting.color = duct::math::float3{0.7F, 0.8F, 1.0F};
    lighting.intensity = 3.0F;
    lighting.ambientStrength = 0.05F;

    auto uniformsResult = render_pipeline_forward::BuildFrameUniforms(view, lighting);
    ASSERT_TRUE(uniformsResult.IsOk()) << uniformsResult.GetError().Message();
    const auto uniforms = uniformsResult.Unwrap();
    const duct::math::float4 expectedCamera{-1.0F, 4.0F, 8.0F, 1.0F};
    const duct::math::float4 expectedLightDirection{0.0F, -1.0F, 0.0F, 3.0F};
    const duct::math::float4 expectedLightColor{0.7F, 0.8F, 1.0F, 0.05F};
    EXPECT_TRUE(uniforms.cameraPosition == expectedCamera);
    EXPECT_TRUE(uniforms.lightDirectionIntensity == expectedLightDirection);
    EXPECT_TRUE(uniforms.lightColorAmbient == expectedLightColor);
    EXPECT_TRUE(uniforms.environmentFlags[0] == 0U);
}

TEST(ForwardFrameUniforms, BuildFrameUniformsMarksEnvironmentLighting) {
    scene_renderer::RenderViewData view;
    scene_renderer::RenderLightingData lighting;

    auto uniformsResult = render_pipeline_forward::BuildFrameUniforms(view, lighting, true);
    ASSERT_TRUE(uniformsResult.IsOk()) << uniformsResult.GetError().Message();
    const auto uniforms = uniformsResult.Unwrap();

    EXPECT_TRUE(uniforms.environmentFlags[0] == 1U);
    EXPECT_TRUE(uniforms.environmentFlags[1] == 0U);
    EXPECT_TRUE(uniforms.environmentFlags[2] == 0U);
    EXPECT_TRUE(uniforms.environmentFlags[3] == 0U);
}

TEST(ForwardFrameUniforms, BuildFrameUniformsReturnsErrorForSingularViewProjection) {
    scene_renderer::RenderViewData view;
    view.viewProjectionMatrix = duct::math::float4x4{};
    scene_renderer::RenderLightingData lighting;

    auto result = render_pipeline_forward::BuildFrameUniforms(view, lighting);

    EXPECT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
}

TEST(ForwardFrameUniforms, DebugViewKeepsEnvironmentCoverageAndLightingIndependent) {
    scene_renderer::RenderViewData view;
    scene_renderer::RenderLightingData lighting;
    lighting.hasDirectionalLight = true;
    lighting.intensity = 4;
    lighting.ambientStrength = .25F;
    const std::array modes{
        render::IndirectLightingView::Normal, render::IndirectLightingView::IndirectOff,
        render::IndirectLightingView::IndirectOnly, render::IndirectLightingView::AOOnly};
    for (std::uint32_t index = 0; index < modes.size(); ++index) {
        SCOPED_TRACE(index);
        auto result =
            render_pipeline_forward::BuildFrameUniforms(view, lighting, true, modes[index]);
        ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
        const auto& uniforms = result.Unwrap();
        EXPECT_EQ(uniforms.environmentFlags[0], 1U);
        EXPECT_EQ(uniforms.environmentFlags[1], index);
        EXPECT_EQ(uniforms.environmentFlags[2], 0U);
        EXPECT_EQ(uniforms.environmentFlags[3], 0U);
        EXPECT_FLOAT_EQ(uniforms.lightDirectionIntensity.w, 4);
        EXPECT_FLOAT_EQ(uniforms.lightColorAmbient.w, .25F);
    }
}

TEST(HeightFog, MatchesReferenceColumnAndNearHorizontalLimit) {
    using namespace duct::render_pipeline_forward;
    EXPECT_NEAR(HeightFogOpticalDepth(.005F, 0, .01F, 0, 0, 0, 100), .5F, 1.e-6F);
    EXPECT_NEAR(HeightFogOpacity(.5F, 1.F), .39346934F, 1.e-6F);
    // x = 0.0001; series should approach the horizontal analytic column smoothly.
    EXPECT_NEAR(HeightFogOpticalDepth(.005F, 0, .01F, 0, 0, .0001F, 100), .499975F, 1.e-6F);
    EXPECT_NEAR(HeightFogOpticalDepth(.005F, 0, 0, 20, -50, -1, 100), .4F, 1.e-6F);
    EXPECT_FLOAT_EQ(HeightFogOpticalDepth(.005F, 0, .01F, 100, 0, 0, 100), 0.F);
    EXPECT_FLOAT_EQ(HeightFogOpticalDepth(.005F, 0, .01F, 0, 0, 0, 0), 0.F);
}

TEST(HeightFog, DescendingRaySaturatesWithoutOverflowUsingTheLowerEndpoint) {
    using namespace duct::render_pipeline_forward;
    EXPECT_NEAR(HeightFogOpticalDepth(.005F, 0, .01F, 0, -100, 0, 100), .5F * 2.71828183F, 1.e-6F);
    EXPECT_FLOAT_EQ(HeightFogOpticalDepth(.005F, 0, 1, 0, 3000, -1, 9000), 80.F);
    EXPECT_FLOAT_EQ(HeightFogOpacity(80.F, .7F), .7F);
}
