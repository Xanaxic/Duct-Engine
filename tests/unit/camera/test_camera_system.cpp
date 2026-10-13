#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/scene/components/camera_view.h"
#include "engine/scene/components/viewport.h"

#include "engine/core/math/constants.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/scene/transform_dirty_test_helpers.h"

#include <cmath>
#include <gtest/gtest.h>
#include <utility>

namespace {

using duct::math::float3;
using duct::math::float4x4;
using duct::math::kPi;
using duct::math::Quat;
using duct::tests::scene::AddTransformDirty;

[[nodiscard]] auto AddLocalToWorld(duct::ecs::World& world, duct::ecs::EntityHandle entity)
    -> bool {
    return world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk();
}

[[nodiscard]] auto AddActiveCamera(duct::ecs::World& world, float3 position, std::int32_t priority,
                                   float nearPlane) -> duct::ecs::EntityHandle {
    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());
    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    EXPECT_TRUE(transformResult.IsOk());
    transformResult.Unwrap().get().position = position;
    EXPECT_TRUE(AddLocalToWorld(world, entity));
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto camResult = world.AddComponent<duct::camera::CameraComponent>(entity);
    EXPECT_TRUE(camResult.IsOk());
    auto& cam = camResult.Unwrap().get();
    cam.priority = priority;
    cam.nearPlane = nearPlane;
    cam.active = true;
    return entity;
}

// ===========================================================================
// Default CameraComponent values
// ===========================================================================

TEST(CameraSystem, DefaultCameraComponentValues) {
    duct::camera::CameraComponent cam;
    EXPECT_TRUE(cam.projection == duct::camera::ProjectionType::Perspective);
    EXPECT_TRUE(cam.fovY == kPi / 4.0F);
    EXPECT_TRUE(cam.nearPlane == 0.1F);
    EXPECT_TRUE(cam.farPlane == 1000.0F);
    EXPECT_TRUE(cam.orthoSize == 10.0F);
    EXPECT_TRUE(cam.priority == 0);
    EXPECT_TRUE(cam.active == true);
}

// ===========================================================================
// Active perspective camera writes valid SceneCameraView
// ===========================================================================

TEST(CameraSystem, ActivePerspectiveCameraWritesValidView) {
    duct::ecs::World world;

    // Set SceneViewport singleton.
    world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{16.0F / 9.0F});

    // Create camera entity.
    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());
    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(transformResult.IsOk());
    auto& transform = transformResult.Unwrap().get();
    transform.position = float3{0.0F, 0.0F, 5.0F};

    ASSERT_TRUE(AddLocalToWorld(world, entity));
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto camResult = world.AddComponent<duct::camera::CameraComponent>(entity);
    ASSERT_TRUE(camResult.IsOk());
    auto& cam = camResult.Unwrap().get();
    cam.fovY = kPi / 4.0F;
    cam.nearPlane = 0.1F;
    cam.farPlane = 1000.0F;
    cam.active = true;

    // Compute world transforms.
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    // Run camera system.
    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    // Check SceneCameraView was written.
    auto viewResult = world.GetSingleton<duct::scene::CameraView>();
    ASSERT_TRUE(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();

    EXPECT_TRUE(view.hasActiveCamera == true);
    EXPECT_TRUE(!(view.viewMatrix == float4x4::Identity()));
    EXPECT_TRUE(!(view.projectionMatrix == float4x4::Identity()));
    EXPECT_TRUE(!(view.viewProjectionMatrix == float4x4::Identity()));
    EXPECT_TRUE(std::abs(view.cameraPosition.x - 0.0F) < 0.001F);
    EXPECT_TRUE(std::abs(view.cameraPosition.y - 0.0F) < 0.001F);
    EXPECT_TRUE(std::abs(view.cameraPosition.z - 5.0F) < 0.001F);
}

// ===========================================================================
// Inactive camera -> hasActiveCamera=false
// ===========================================================================

TEST(CameraSystem, InactiveCameraNoActiveCamera) {
    duct::ecs::World world;

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());
    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(transformResult.IsOk());
    auto& transform = transformResult.Unwrap().get();
    transform.position = float3{0.0F, 0.0F, 5.0F};

    ASSERT_TRUE(AddLocalToWorld(world, entity));
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto camResult = world.AddComponent<duct::camera::CameraComponent>(entity);
    ASSERT_TRUE(camResult.IsOk());
    auto& cam = camResult.Unwrap().get();
    cam.active = false;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::CameraView>();
    ASSERT_TRUE(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    EXPECT_TRUE(view.hasActiveCamera == false);
}

// ===========================================================================
// No camera entity -> hasActiveCamera=false
// ===========================================================================

TEST(CameraSystem, NoCameraEntityHasNoActiveCamera) {
    duct::ecs::World world;

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::CameraView>();
    ASSERT_TRUE(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    EXPECT_TRUE(view.hasActiveCamera == false);
    EXPECT_TRUE(view.viewMatrix == float4x4::Identity());
    EXPECT_TRUE(view.projectionMatrix == float4x4::Identity());
    EXPECT_TRUE(view.viewProjectionMatrix == float4x4::Identity());
}

// ===========================================================================
// Invalid FOV (NaN, Inf, <=0) is skipped with warning
// ===========================================================================

TEST(CameraSystem, InvalidFovSkipsCamera) {
    duct::ecs::World world;

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());
    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(transformResult.IsOk());
    auto& transform = transformResult.Unwrap().get();
    transform.position = float3{0.0F, 0.0F, 5.0F};

    ASSERT_TRUE(AddLocalToWorld(world, entity));
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto camResult = world.AddComponent<duct::camera::CameraComponent>(entity);
    ASSERT_TRUE(camResult.IsOk());
    auto& cam = camResult.Unwrap().get();
    cam.fovY = 0.0F; // Invalid: must be in (0, pi)
    cam.active = true;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::CameraView>();
    ASSERT_TRUE(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    EXPECT_TRUE(view.hasActiveCamera == false);
}

// ===========================================================================
// nearPlane in (0, kEpsilon] is rejected at camera validation, matching the
// TryPerspective lower bound (kEpsilon < zNear); it must not pass validation
// and only fail later while building the projection matrix.
// ===========================================================================

TEST(CameraSystem, NearPlaneAtEpsilonBoundarySkipsCamera) {
    duct::ecs::World world;
    world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{16.0F / 9.0F});
    (void)AddActiveCamera(world, float3{0.0F, 0.0F, 5.0F}, 0, duct::math::kEpsilon);

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::CameraView>();
    ASSERT_TRUE(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    EXPECT_FALSE(view.hasActiveCamera);
    EXPECT_EQ(view.projectionMatrix, float4x4::Identity());
}

TEST(CameraSystem, InvalidNearPlaneFallsBackToNextCamera) {
    duct::ecs::World world;
    world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{16.0F / 9.0F});
    // Higher priority, but its nearPlane is inside (0, kEpsilon]. Rejecting it during
    // camera validation keeps the valid lower-priority camera; letting it through
    // would fail projection building and clear the whole view.
    (void)AddActiveCamera(world, float3{10.0F, 0.0F, 5.0F}, 10, 1.0e-7F);
    (void)AddActiveCamera(world, float3{1.0F, 0.0F, 5.0F}, 0, 0.1F);

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::CameraView>();
    ASSERT_TRUE(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    EXPECT_TRUE(view.hasActiveCamera);
    EXPECT_NEAR(view.cameraPosition.x, 1.0F, 0.001F);
}

// ===========================================================================
// Highest priority camera wins when multiple active
// ===========================================================================

TEST(CameraSystem, HighestPriorityWins) {
    duct::ecs::World world;

    // Camera 1: priority 0 at position (0, 0, 5)
    auto entity1 = world.CreateEntity();
    EXPECT_TRUE(!entity1.IsNull());
    {
        auto transformResult = world.AddComponent<duct::scene::Transform>(entity1);
        ASSERT_TRUE(transformResult.IsOk());
        transformResult.Unwrap().get().position = float3{0.0F, 0.0F, 5.0F};
        ASSERT_TRUE(AddLocalToWorld(world, entity1));
        EXPECT_TRUE(AddTransformDirty(world, entity1));
        auto camResult = world.AddComponent<duct::camera::CameraComponent>(entity1);
        ASSERT_TRUE(camResult.IsOk());
        auto& cam = camResult.Unwrap().get();
        cam.priority = 0;
        cam.active = true;
    }

    // Camera 2: priority 10 at position (10, 0, 5)
    auto entity2 = world.CreateEntity();
    EXPECT_TRUE(!entity2.IsNull());
    {
        auto transformResult = world.AddComponent<duct::scene::Transform>(entity2);
        ASSERT_TRUE(transformResult.IsOk());
        transformResult.Unwrap().get().position = float3{10.0F, 0.0F, 5.0F};
        ASSERT_TRUE(AddLocalToWorld(world, entity2));
        EXPECT_TRUE(AddTransformDirty(world, entity2));
        auto camResult = world.AddComponent<duct::camera::CameraComponent>(entity2);
        ASSERT_TRUE(camResult.IsOk());
        auto& cam = camResult.Unwrap().get();
        cam.priority = 10;
        cam.active = true;
    }

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::CameraView>();
    ASSERT_TRUE(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    EXPECT_TRUE(view.hasActiveCamera == true);
    // Should be at entity2's position (higher priority)
    EXPECT_TRUE(std::abs(view.cameraPosition.x - 10.0F) < 0.001F);
}

// ===========================================================================
// Priority tie resolves by lower EntityHandle::index
// ===========================================================================

TEST(CameraSystem, PriorityTieResolvedByLowerIndex) {
    duct::ecs::World world;

    // Camera 1: priority 5 at position (1, 0, 5) — lower index
    auto entity1 = world.CreateEntity();
    {
        auto transformResult = world.AddComponent<duct::scene::Transform>(entity1);
        ASSERT_TRUE(transformResult.IsOk());
        transformResult.Unwrap().get().position = float3{1.0F, 0.0F, 5.0F};
        ASSERT_TRUE(AddLocalToWorld(world, entity1));
        EXPECT_TRUE(AddTransformDirty(world, entity1));
        auto camResult = world.AddComponent<duct::camera::CameraComponent>(entity1);
        ASSERT_TRUE(camResult.IsOk());
        auto& cam = camResult.Unwrap().get();
        cam.priority = 5;
        cam.active = true;
    }

    // Camera 2: priority 5 at position (2, 0, 5) — higher index
    auto entity2 = world.CreateEntity();
    {
        auto transformResult = world.AddComponent<duct::scene::Transform>(entity2);
        ASSERT_TRUE(transformResult.IsOk());
        transformResult.Unwrap().get().position = float3{2.0F, 0.0F, 5.0F};
        ASSERT_TRUE(AddLocalToWorld(world, entity2));
        EXPECT_TRUE(AddTransformDirty(world, entity2));
        auto camResult = world.AddComponent<duct::camera::CameraComponent>(entity2);
        ASSERT_TRUE(camResult.IsOk());
        auto& cam = camResult.Unwrap().get();
        cam.priority = 5;
        cam.active = true;
    }

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::CameraView>();
    ASSERT_TRUE(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    EXPECT_TRUE(view.hasActiveCamera == true);
    // Lower index entity1 should win the tie
    EXPECT_TRUE(std::abs(view.cameraPosition.x - 1.0F) < 0.001F);
}

// ===========================================================================
// Orthographic projection succeeds
// ===========================================================================

TEST(CameraSystem, OrthographicProjectionSucceeds) {
    duct::ecs::World world;

    world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{16.0F / 9.0F});

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());
    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(transformResult.IsOk());
    transformResult.Unwrap().get().position = float3{0.0F, 0.0F, 5.0F};

    ASSERT_TRUE(AddLocalToWorld(world, entity));
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto camResult = world.AddComponent<duct::camera::CameraComponent>(entity);
    ASSERT_TRUE(camResult.IsOk());
    auto& cam = camResult.Unwrap().get();
    cam.projection = duct::camera::ProjectionType::Orthographic;
    cam.orthoSize = 10.0F;
    cam.nearPlane = 0.1F;
    cam.farPlane = 1000.0F;
    cam.active = true;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::CameraView>();
    ASSERT_TRUE(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    EXPECT_TRUE(view.hasActiveCamera == true);
    EXPECT_TRUE(!(view.viewMatrix == float4x4::Identity()));
    EXPECT_TRUE(!(view.projectionMatrix == float4x4::Identity()));
    EXPECT_TRUE(!(view.viewProjectionMatrix == float4x4::Identity()));
    EXPECT_TRUE(std::abs(view.cameraPosition.z - 5.0F) < 0.001F);
}

// ===========================================================================
// SceneViewport aspect ratio change reflected in next update
// ===========================================================================

TEST(CameraSystem, ViewportAspectChangeReflected) {
    duct::ecs::World world;

    // Use a non-default aspect ratio (4:3).
    world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{4.0F / 3.0F});

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());
    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(transformResult.IsOk());
    transformResult.Unwrap().get().position = float3{0.0F, 0.0F, 5.0F};

    ASSERT_TRUE(AddLocalToWorld(world, entity));
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto camResult = world.AddComponent<duct::camera::CameraComponent>(entity);
    ASSERT_TRUE(camResult.IsOk());
    auto& cam = camResult.Unwrap().get();
    cam.fovY = kPi / 4.0F;
    cam.active = true;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::CameraView>();
    ASSERT_TRUE(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    EXPECT_TRUE(view.hasActiveCamera == true);
    EXPECT_TRUE(!(view.projectionMatrix == float4x4::Identity()));
    // The projection should be different from the 16:9 default.
    // We verify by checking that with different aspect, the matrix differs.
    auto projWithAspect = view.projectionMatrix;

    // Now change aspect ratio and re-run.
    world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{16.0F / 9.0F});

    cs.OnUpdate();

    auto viewResult2 = world.GetSingleton<duct::scene::CameraView>();
    ASSERT_TRUE(viewResult2.IsOk());
    const auto& view2 = viewResult2.Unwrap().get();
    EXPECT_TRUE(view2.hasActiveCamera == true);
    EXPECT_TRUE(!(view2.projectionMatrix == float4x4::Identity()));
    // The two projection matrices should differ (different aspect ratios).
    EXPECT_TRUE(!(view2.projectionMatrix == projWithAspect));
}

// ===========================================================================
// CameraSystem writes SceneCameraView every frame (no stale data from previous frame)
// ===========================================================================

TEST(CameraSystem, WritesEveryFrameNoStaleData) {
    duct::ecs::World world;

    // Frame 1: active camera exists.
    {
        auto entity = world.CreateEntity();
        auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
        ASSERT_TRUE(transformResult.IsOk());
        transformResult.Unwrap().get().position = float3{0.0F, 0.0F, 5.0F};
        ASSERT_TRUE(AddLocalToWorld(world, entity));
        EXPECT_TRUE(AddTransformDirty(world, entity));
        auto camResult = world.AddComponent<duct::camera::CameraComponent>(entity);
        ASSERT_TRUE(camResult.IsOk());
        auto& cam = camResult.Unwrap().get();
        cam.active = true;

        duct::scene::ComputeWorldTransforms cwt(world);
        cwt.OnUpdate();

        duct::camera::CameraSystem cs(world);
        cs.OnUpdate();

        auto viewResult = world.GetSingleton<duct::scene::CameraView>();
        ASSERT_TRUE(viewResult.IsOk());
        EXPECT_TRUE(viewResult.Unwrap().get().hasActiveCamera == true);
    }

    // Frame 2: deactivate the camera.
    {
        // Find and deactivate the camera.
        world.ForEachEntityWith<duct::camera::CameraComponent>(
            [](duct::ecs::EntityHandle /*e*/, duct::camera::CameraComponent& cam) {
                cam.active = false;
            });

        duct::camera::CameraSystem cs(world);
        cs.OnUpdate();

        auto viewResult = world.GetSingleton<duct::scene::CameraView>();
        ASSERT_TRUE(viewResult.IsOk());
        EXPECT_TRUE(viewResult.Unwrap().get().hasActiveCamera == false);
    }
}

// ===========================================================================
// Missing SceneViewport singleton defaults to 16:9 aspect
// ===========================================================================

TEST(CameraSystem, MissingViewportDefaultsTo16by9) {
    duct::ecs::World world;

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());
    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(transformResult.IsOk());
    transformResult.Unwrap().get().position = float3{0.0F, 0.0F, 5.0F};

    ASSERT_TRUE(AddLocalToWorld(world, entity));
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto camResult = world.AddComponent<duct::camera::CameraComponent>(entity);
    ASSERT_TRUE(camResult.IsOk());
    auto& cam = camResult.Unwrap().get();
    cam.fovY = kPi / 4.0F;
    cam.active = true;

    // Deliberately do NOT set SceneViewport singleton.

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::CameraView>();
    ASSERT_TRUE(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    EXPECT_TRUE(view.hasActiveCamera == true);
    EXPECT_TRUE(!(view.projectionMatrix == float4x4::Identity()));
    EXPECT_TRUE(std::abs(view.cameraPosition.z - 5.0F) < 0.001F);
}

// ===========================================================================
// Invalid SceneViewport aspect ratio writes invalid scene view
// ===========================================================================

TEST(CameraSystem, InvalidViewportAspectWritesInvalidView) {
    duct::ecs::World world;

    world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{0.0F});

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());
    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(transformResult.IsOk());
    transformResult.Unwrap().get().position = float3{0.0F, 0.0F, 5.0F};

    ASSERT_TRUE(AddLocalToWorld(world, entity));
    EXPECT_TRUE(AddTransformDirty(world, entity));
    auto camResult = world.AddComponent<duct::camera::CameraComponent>(entity);
    EXPECT_TRUE(camResult.IsOk());
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::CameraView>();
    ASSERT_TRUE(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    EXPECT_TRUE(view.hasActiveCamera == false);
    EXPECT_TRUE(view.viewProjectionMatrix == float4x4::Identity());
}

// ===========================================================================
// Camera without LocalToWorld is not iterated
// ===========================================================================

TEST(CameraSystem, CameraWithoutLocalToWorldNotIterated) {
    duct::ecs::World world;

    auto entity = world.CreateEntity();
    EXPECT_TRUE(!entity.IsNull());
    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    ASSERT_TRUE(transformResult.IsOk());
    transformResult.Unwrap().get().position = float3{0.0F, 0.0F, 5.0F};

    auto camResult = world.AddComponent<duct::camera::CameraComponent>(entity);
    EXPECT_TRUE(camResult.IsOk());
    // Do NOT run ComputeWorldTransforms, so no LocalToWorld.

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::CameraView>();
    ASSERT_TRUE(viewResult.IsOk());
    EXPECT_TRUE(viewResult.Unwrap().get().hasActiveCamera == false);
}

TEST(ActiveCameraSelection, MissingOrInactiveCameraHasNoCandidate) {
    duct::ecs::World world;
    const auto& readOnly = world;
    EXPECT_FALSE(duct::camera::FindActiveCamera(readOnly));
    const auto camera = AddActiveCamera(world, {0, 0, 5}, 1, 0.1F);
    world.GetComponent<duct::camera::CameraComponent>(camera).Unwrap().get().active = false;
    EXPECT_FALSE(duct::camera::FindActiveCamera(readOnly));
}

TEST(ActiveCameraSelection, PriorityAndEntityIndexAgreeWithCameraSystem) {
    duct::ecs::World world;
    const auto lowerPriority = AddActiveCamera(world, {1, 0, 5}, 1, 0.1F);
    const auto winner = AddActiveCamera(world, {2, 0, 5}, 10, 0.1F);
    const auto samePriority = AddActiveCamera(world, {3, 0, 5}, 10, 0.1F);
    ASSERT_LT(lowerPriority.index, winner.index);
    ASSERT_GT(samePriority.index, winner.index);
    duct::scene::ComputeWorldTransforms transforms(world);
    transforms.OnUpdate();
    const auto selected = duct::camera::FindActiveCamera(std::as_const(world));
    ASSERT_TRUE(selected);
    EXPECT_EQ(*selected, winner);
    duct::camera::CameraSystem system(world);
    system.OnUpdate();
    const auto& view = world.GetSingleton<duct::scene::CameraView>().Unwrap().get();
    ASSERT_TRUE(view.hasActiveCamera);
    EXPECT_FLOAT_EQ(view.cameraPosition.x, 2.0F);
}

TEST(ActiveCameraSelection, InvalidHighestPriorityCameraDoesNotHideValidCamera) {
    duct::ecs::World world;
    const auto invalid = AddActiveCamera(world, {0, 0, 5}, 10, 0.1F);
    const auto valid = AddActiveCamera(world, {1, 0, 5}, 1, 0.1F);
    world.GetComponent<duct::camera::CameraComponent>(invalid).Unwrap().get().fovY = 0.0F;
    const auto selected = duct::camera::FindActiveCamera(std::as_const(world));
    ASSERT_TRUE(selected);
    EXPECT_EQ(*selected, valid);
}

TEST(ActiveCameraSelection, PersistentIdentitySurvivesIndexReuseAndPriorityStillWins) {
    duct::ecs::World world;
    const auto runtime = AddActiveCamera(world, {0, 0, 5}, 1, 0.1F);
    const auto laterId = AddActiveCamera(world, {1, 0, 5}, 1, 0.1F);
    const auto earlierId = AddActiveCamera(world, {2, 0, 5}, 1, 0.1F);
    ASSERT_TRUE(
        world.AddComponent<duct::scene::SceneId>(laterId, duct::scene::SceneId{{2, 1}}).IsOk());
    ASSERT_TRUE(
        world.AddComponent<duct::scene::SceneId>(earlierId, duct::scene::SceneId{{1, 1}}).IsOk());
    EXPECT_EQ(duct::camera::FindActiveCamera(world), earlierId);
    ASSERT_TRUE(world.DestroyEntity(laterId).IsOk());
    const auto reused = AddActiveCamera(world, {3, 0, 5}, 1, 0.1F);
    ASSERT_EQ(reused.index, laterId.index);
    ASSERT_TRUE(
        world.AddComponent<duct::scene::SceneId>(reused, duct::scene::SceneId{{3, 1}}).IsOk());
    EXPECT_EQ(duct::camera::FindActiveCamera(world), earlierId);
    world.GetComponent<duct::camera::CameraComponent>(runtime).Unwrap().get().priority = 2;
    EXPECT_EQ(duct::camera::FindActiveCamera(world), runtime);
    duct::scene::ComputeWorldTransforms transforms(world);
    transforms.OnUpdate();
    duct::camera::CameraSystem system(world);
    system.OnUpdate();
    EXPECT_EQ(world.GetSingleton<duct::scene::CameraView>().Unwrap().get().cameraPosition,
              (float3{0, 0, 5}));
}

} // namespace
