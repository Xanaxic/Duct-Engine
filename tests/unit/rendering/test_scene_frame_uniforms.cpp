#include "engine/core/math/epsilon.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_lighting.h"
#include "engine/rendering/scene_renderer/scene_frame_uniforms.h"

#include <cstddef>
#include <gtest/gtest.h>

using namespace duct;

TEST(SceneFrameUniforms, SceneFrameUniformLayout) {
    static_assert(sizeof(scene_renderer::SceneFrameUniforms) == 192);
    static_assert(alignof(scene_renderer::SceneFrameUniforms) == 16);
    static_assert(offsetof(scene_renderer::SceneFrameUniforms, viewProjection) == 0);
    static_assert(offsetof(scene_renderer::SceneFrameUniforms, inverseViewProjection) == 64);
    static_assert(offsetof(scene_renderer::SceneFrameUniforms, cameraPosition) == 128);
    static_assert(offsetof(scene_renderer::SceneFrameUniforms, lightDirectionIntensity) == 144);
    static_assert(offsetof(scene_renderer::SceneFrameUniforms, lightColorAmbient) == 160);
    static_assert(offsetof(scene_renderer::SceneFrameUniforms, environmentFlags) == 176);
}

TEST(SceneFrameUniforms, BuildFrameUniformsDisablesDirectionalLight) {
    scene_renderer::RenderViewData view;
    view.viewProjectionMatrix.m[0][0] = 2.0F;
    view.cameraPosition = duct::math::float3{1.0F, 2.0F, 3.0F};

    scene_renderer::RenderLightingData lighting;
    lighting.hasDirectionalLight = false;
    lighting.directionTowardLight = duct::math::float3{0.0F, -1.0F, 0.0F};
    lighting.intensity = 9.0F;

    auto uniformsResult = scene_renderer::BuildSceneFrameUniforms(view, lighting);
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

TEST(SceneFrameUniforms, BuildFrameUniformsCopiesValidLighting) {
    scene_renderer::RenderViewData view;
    view.cameraPosition = duct::math::float3{-1.0F, 4.0F, 8.0F};

    scene_renderer::RenderLightingData lighting;
    lighting.hasDirectionalLight = true;
    lighting.status = scene_renderer::RenderLightingStatus::Valid;
    lighting.directionTowardLight = duct::math::float3{0.0F, -1.0F, 0.0F};
    lighting.color = duct::math::float3{0.7F, 0.8F, 1.0F};
    lighting.intensity = 3.0F;
    lighting.ambientStrength = 0.05F;

    auto uniformsResult = scene_renderer::BuildSceneFrameUniforms(view, lighting);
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

TEST(SceneFrameUniforms, BuildFrameUniformsMarksEnvironmentLighting) {
    scene_renderer::RenderViewData view;
    scene_renderer::RenderLightingData lighting;

    auto uniformsResult = scene_renderer::BuildSceneFrameUniforms(view, lighting, true);
    ASSERT_TRUE(uniformsResult.IsOk()) << uniformsResult.GetError().Message();
    const auto uniforms = uniformsResult.Unwrap();

    EXPECT_TRUE(uniforms.environmentFlags[0] == 1U);
    EXPECT_TRUE(uniforms.environmentFlags[1] == 0U);
    EXPECT_TRUE(uniforms.environmentFlags[2] == 0U);
    EXPECT_TRUE(uniforms.environmentFlags[3] == 0U);
}

TEST(SceneFrameUniforms, BuildFrameUniformsReturnsErrorForSingularViewProjection) {
    scene_renderer::RenderViewData view;
    view.viewProjectionMatrix = duct::math::float4x4{};
    scene_renderer::RenderLightingData lighting;

    auto result = scene_renderer::BuildSceneFrameUniforms(view, lighting);

    EXPECT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
}
