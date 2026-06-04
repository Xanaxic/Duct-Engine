#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_camera_system.h"
#include "engine/scene/components/camera_view.h"

#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/ecs/world.h"

#include <cmath>
#include <gtest/gtest.h>

namespace {

using duct::math::float3;
using duct::math::float4x4;

// ===========================================================================
// SceneCameraView with hasActiveCamera=true converts to RenderViewData
// ===========================================================================

TEST(RenderCameraSystem, ActiveCameraConvertsToRenderViewData) {
    duct::ecs::World world;

    // Set SceneCameraView with active camera data.
    duct::scene::SceneCameraView sceneView;
    sceneView.hasActiveCamera = true;
    sceneView.cameraPosition = float3{1.0F, 2.0F, 3.0F};
    world.SetSingleton<duct::scene::SceneCameraView>(sceneView);

    // Run RenderCameraSystem.
    duct::scene_renderer::RenderCameraSystem rcs(world);
    rcs.OnUpdate();

    // Check RenderViewData.
    auto vdResult = world.GetSingleton<duct::scene_renderer::RenderViewData>();
    EXPECT_TRUE(vdResult.IsOk());
    const auto& vd = vdResult.Unwrap().get();

    EXPECT_TRUE(vd.hasActiveCamera == true);
    EXPECT_TRUE(std::abs(vd.cameraPosition.x - 1.0F) < 0.001F);
    EXPECT_TRUE(std::abs(vd.cameraPosition.y - 2.0F) < 0.001F);
    EXPECT_TRUE(std::abs(vd.cameraPosition.z - 3.0F) < 0.001F);
}

// ===========================================================================
// SceneCameraView with hasActiveCamera=false propagates to RenderViewData
// ===========================================================================

TEST(RenderCameraSystem, InactiveCameraPropagatesToRenderViewData) {
    duct::ecs::World world;

    // Set SceneCameraView with no active camera.
    duct::scene::SceneCameraView sceneView;
    sceneView.hasActiveCamera = false;
    world.SetSingleton<duct::scene::SceneCameraView>(sceneView);

    duct::scene_renderer::RenderCameraSystem rcs(world);
    rcs.OnUpdate();

    auto vdResult = world.GetSingleton<duct::scene_renderer::RenderViewData>();
    EXPECT_TRUE(vdResult.IsOk());
    const auto& vd = vdResult.Unwrap().get();
    EXPECT_TRUE(vd.hasActiveCamera == false);
}

// ===========================================================================
// Missing SceneCameraView singleton -> default identity RenderViewData
// ===========================================================================

TEST(RenderCameraSystem, MissingSceneCameraViewDefaultRenderViewData) {
    duct::ecs::World world;

    duct::scene_renderer::RenderCameraSystem rcs(world);
    rcs.OnUpdate();

    auto vdResult = world.GetSingleton<duct::scene_renderer::RenderViewData>();
    EXPECT_TRUE(vdResult.IsOk());
    const auto& vd = vdResult.Unwrap().get();

    EXPECT_TRUE(vd.hasActiveCamera == false);
    EXPECT_TRUE(vd.viewMatrix == float4x4::Identity());
    EXPECT_TRUE(vd.projectionMatrix == float4x4::Identity());
    EXPECT_TRUE(vd.viewProjectionMatrix == float4x4::Identity());
}

// ===========================================================================
// SceneCameraView matrices are copied correctly to RenderViewData
// ===========================================================================

TEST(RenderCameraSystem, SceneCameraViewMatricesCopiedToRenderViewData) {
    duct::ecs::World world;

    // Create non-identity matrices via a simple camera transform.
    auto viewResult = float4x4::TryLookAt(float3{0.0F, 0.0F, 5.0F}, float3{0.0F, 0.0F, 0.0F},
                                          float3{0.0F, 1.0F, 0.0F});
    EXPECT_TRUE(viewResult.IsOk());
    auto viewMatrix = std::move(viewResult).Unwrap();

    auto projResult = float4x4::TryPerspective(duct::math::kPi / 4.0F, 16.0F / 9.0F, 0.1F, 1000.0F);
    EXPECT_TRUE(projResult.IsOk());
    auto projMatrix = std::move(projResult).Unwrap();

    duct::scene::SceneCameraView sceneView;
    sceneView.hasActiveCamera = true;
    sceneView.viewMatrix = viewMatrix;
    sceneView.projectionMatrix = projMatrix;
    sceneView.viewProjectionMatrix = projMatrix * viewMatrix;
    sceneView.cameraPosition = float3{0.0F, 0.0F, 5.0F};
    world.SetSingleton<duct::scene::SceneCameraView>(sceneView);

    duct::scene_renderer::RenderCameraSystem rcs(world);
    rcs.OnUpdate();

    auto vdResult = world.GetSingleton<duct::scene_renderer::RenderViewData>();
    EXPECT_TRUE(vdResult.IsOk());
    const auto& vd = vdResult.Unwrap().get();

    EXPECT_TRUE(vd.hasActiveCamera == true);
    EXPECT_TRUE(vd.viewMatrix == viewMatrix);
    EXPECT_TRUE(vd.projectionMatrix == projMatrix);
    EXPECT_TRUE(vd.viewProjectionMatrix == (projMatrix * viewMatrix));
    EXPECT_TRUE(std::abs(vd.cameraPosition.z - 5.0F) < 0.001F);
}

} // namespace
