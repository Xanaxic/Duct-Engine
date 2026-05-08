#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/scene/components/camera_view.h"
#include "engine/scene/components/viewport.h"

#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/systems/compute_world_transforms.h"

#include <cassert>
#include <cmath>

namespace {

using duct::math::float3;
using duct::math::float4x4;
using duct::math::kPi;
using duct::math::Quat;

// ===========================================================================
// Default CameraComponent values
// ===========================================================================

void TestDefaultCameraComponentValues() {
    duct::camera::CameraComponent cam;
    assert(cam.projection == duct::camera::ProjectionType::Perspective);
    assert(cam.fovY == kPi / 4.0F);
    assert(cam.nearPlane == 0.1F);
    assert(cam.farPlane == 1000.0F);
    assert(cam.orthoSize == 10.0F);
    assert(cam.priority == 0);
    assert(cam.active == true);
}

// ===========================================================================
// Active perspective camera writes valid SceneCameraView
// ===========================================================================

void TestActivePerspectiveCameraWritesValidView() {
    duct::ecs::World world;

    // Set SceneViewport singleton.
    world.SetSingleton<duct::scene::SceneViewport>(
        duct::scene::SceneViewport{16.0F / 9.0F});

    // Create camera entity.
    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(transformResult.IsOk());
    auto& transform = transformResult.Unwrap().get();
    transform.position = float3{0.0F, 0.0F, 5.0F};

    auto dirtyResult = world.AddComponent<duct::scene::TransformDirty>(entity);
    assert(dirtyResult.IsOk());

    auto camResult = world.AddComponent<duct::camera::CameraComponent>(entity);
    assert(camResult.IsOk());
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
    auto viewResult = world.GetSingleton<duct::scene::SceneCameraView>();
    assert(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();

    assert(view.hasActiveCamera == true);
    assert(!(view.viewMatrix == float4x4::Identity()));
    assert(!(view.projectionMatrix == float4x4::Identity()));
    assert(!(view.viewProjectionMatrix == float4x4::Identity()));
    assert(std::abs(view.cameraPosition.x - 0.0F) < 0.001F);
    assert(std::abs(view.cameraPosition.y - 0.0F) < 0.001F);
    assert(std::abs(view.cameraPosition.z - 5.0F) < 0.001F);
}

// ===========================================================================
// Inactive camera -> hasActiveCamera=false
// ===========================================================================

void TestInactiveCameraNoActiveCamera() {
    duct::ecs::World world;

    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(transformResult.IsOk());
    auto& transform = transformResult.Unwrap().get();
    transform.position = float3{0.0F, 0.0F, 5.0F};

    auto dirtyResult = world.AddComponent<duct::scene::TransformDirty>(entity);
    assert(dirtyResult.IsOk());

    auto camResult = world.AddComponent<duct::camera::CameraComponent>(entity);
    assert(camResult.IsOk());
    auto& cam = camResult.Unwrap().get();
    cam.active = false;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::SceneCameraView>();
    assert(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    assert(view.hasActiveCamera == false);
}

// ===========================================================================
// No camera entity -> hasActiveCamera=false
// ===========================================================================

void TestNoCameraEntityHasNoActiveCamera() {
    duct::ecs::World world;

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::SceneCameraView>();
    assert(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    assert(view.hasActiveCamera == false);
    assert(view.viewMatrix == float4x4::Identity());
    assert(view.projectionMatrix == float4x4::Identity());
    assert(view.viewProjectionMatrix == float4x4::Identity());
}

// ===========================================================================
// Invalid FOV (NaN, Inf, <=0) is skipped with warning
// ===========================================================================

void TestInvalidFovSkipsCamera() {
    duct::ecs::World world;

    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(transformResult.IsOk());
    auto& transform = transformResult.Unwrap().get();
    transform.position = float3{0.0F, 0.0F, 5.0F};

    auto dirtyResult = world.AddComponent<duct::scene::TransformDirty>(entity);
    assert(dirtyResult.IsOk());

    auto camResult = world.AddComponent<duct::camera::CameraComponent>(entity);
    assert(camResult.IsOk());
    auto& cam = camResult.Unwrap().get();
    cam.fovY = 0.0F; // Invalid: must be in (0, pi)
    cam.active = true;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::SceneCameraView>();
    assert(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    assert(view.hasActiveCamera == false);
}

// ===========================================================================
// Highest priority camera wins when multiple active
// ===========================================================================

void TestHighestPriorityWins() {
    duct::ecs::World world;

    // Camera 1: priority 0 at position (0, 0, 5)
    auto entity1 = world.CreateEntity();
    assert(!entity1.IsNull());
    {
        auto tResult = world.AddComponent<duct::scene::Transform>(entity1);
        assert(tResult.IsOk());
        tResult.Unwrap().get().position = float3{0.0F, 0.0F, 5.0F};
        auto dResult = world.AddComponent<duct::scene::TransformDirty>(entity1);
        assert(dResult.IsOk());
        auto cResult = world.AddComponent<duct::camera::CameraComponent>(entity1);
        assert(cResult.IsOk());
        auto& cam = cResult.Unwrap().get();
        cam.priority = 0;
        cam.active = true;
    }

    // Camera 2: priority 10 at position (10, 0, 5)
    auto entity2 = world.CreateEntity();
    assert(!entity2.IsNull());
    {
        auto tResult = world.AddComponent<duct::scene::Transform>(entity2);
        assert(tResult.IsOk());
        tResult.Unwrap().get().position = float3{10.0F, 0.0F, 5.0F};
        auto dResult = world.AddComponent<duct::scene::TransformDirty>(entity2);
        assert(dResult.IsOk());
        auto cResult = world.AddComponent<duct::camera::CameraComponent>(entity2);
        assert(cResult.IsOk());
        auto& cam = cResult.Unwrap().get();
        cam.priority = 10;
        cam.active = true;
    }

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::SceneCameraView>();
    assert(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    assert(view.hasActiveCamera == true);
    // Should be at entity2's position (higher priority)
    assert(std::abs(view.cameraPosition.x - 10.0F) < 0.001F);
}

// ===========================================================================
// Priority tie resolves by lower EntityHandle::index
// ===========================================================================

void TestPriorityTieResolvedByLowerIndex() {
    duct::ecs::World world;

    // Camera 1: priority 5 at position (1, 0, 5) — lower index
    auto entity1 = world.CreateEntity();
    {
        auto tResult = world.AddComponent<duct::scene::Transform>(entity1);
        assert(tResult.IsOk());
        tResult.Unwrap().get().position = float3{1.0F, 0.0F, 5.0F};
        auto dResult = world.AddComponent<duct::scene::TransformDirty>(entity1);
        assert(dResult.IsOk());
        auto cResult = world.AddComponent<duct::camera::CameraComponent>(entity1);
        assert(cResult.IsOk());
        auto& cam = cResult.Unwrap().get();
        cam.priority = 5;
        cam.active = true;
    }

    // Camera 2: priority 5 at position (2, 0, 5) — higher index
    auto entity2 = world.CreateEntity();
    {
        auto tResult = world.AddComponent<duct::scene::Transform>(entity2);
        assert(tResult.IsOk());
        tResult.Unwrap().get().position = float3{2.0F, 0.0F, 5.0F};
        auto dResult = world.AddComponent<duct::scene::TransformDirty>(entity2);
        assert(dResult.IsOk());
        auto cResult = world.AddComponent<duct::camera::CameraComponent>(entity2);
        assert(cResult.IsOk());
        auto& cam = cResult.Unwrap().get();
        cam.priority = 5;
        cam.active = true;
    }

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::SceneCameraView>();
    assert(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    assert(view.hasActiveCamera == true);
    // Lower index entity1 should win the tie
    assert(std::abs(view.cameraPosition.x - 1.0F) < 0.001F);
}

// ===========================================================================
// Orthographic projection succeeds
// ===========================================================================

void TestOrthographicProjectionSucceeds() {
    duct::ecs::World world;

    world.SetSingleton<duct::scene::SceneViewport>(
        duct::scene::SceneViewport{16.0F / 9.0F});

    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    auto tResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(tResult.IsOk());
    tResult.Unwrap().get().position = float3{0.0F, 0.0F, 5.0F};

    auto dResult = world.AddComponent<duct::scene::TransformDirty>(entity);
    assert(dResult.IsOk());

    auto cResult = world.AddComponent<duct::camera::CameraComponent>(entity);
    assert(cResult.IsOk());
    auto& cam = cResult.Unwrap().get();
    cam.projection = duct::camera::ProjectionType::Orthographic;
    cam.orthoSize = 10.0F;
    cam.nearPlane = 0.1F;
    cam.farPlane = 1000.0F;
    cam.active = true;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::SceneCameraView>();
    assert(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    assert(view.hasActiveCamera == true);
    assert(!(view.viewMatrix == float4x4::Identity()));
    assert(!(view.projectionMatrix == float4x4::Identity()));
    assert(!(view.viewProjectionMatrix == float4x4::Identity()));
    assert(std::abs(view.cameraPosition.z - 5.0F) < 0.001F);
}

// ===========================================================================
// SceneViewport aspect ratio change reflected in next update
// ===========================================================================

void TestViewportAspectChangeReflected() {
    duct::ecs::World world;

    // Use a non-default aspect ratio (4:3).
    world.SetSingleton<duct::scene::SceneViewport>(
        duct::scene::SceneViewport{4.0F / 3.0F});

    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    auto tResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(tResult.IsOk());
    tResult.Unwrap().get().position = float3{0.0F, 0.0F, 5.0F};

    auto dResult = world.AddComponent<duct::scene::TransformDirty>(entity);
    assert(dResult.IsOk());

    auto cResult = world.AddComponent<duct::camera::CameraComponent>(entity);
    assert(cResult.IsOk());
    auto& cam = cResult.Unwrap().get();
    cam.fovY = kPi / 4.0F;
    cam.active = true;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::SceneCameraView>();
    assert(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    assert(view.hasActiveCamera == true);
    assert(!(view.projectionMatrix == float4x4::Identity()));
    // The projection should be different from the 16:9 default.
    // We verify by checking that with different aspect, the matrix differs.
    auto projWithAspect = view.projectionMatrix;

    // Now change aspect ratio and re-run.
    world.SetSingleton<duct::scene::SceneViewport>(
        duct::scene::SceneViewport{16.0F / 9.0F});

    cs.OnUpdate();

    auto viewResult2 = world.GetSingleton<duct::scene::SceneCameraView>();
    assert(viewResult2.IsOk());
    const auto& view2 = viewResult2.Unwrap().get();
    assert(view2.hasActiveCamera == true);
    assert(!(view2.projectionMatrix == float4x4::Identity()));
    // The two projection matrices should differ (different aspect ratios).
    assert(!(view2.projectionMatrix == projWithAspect));
}

// ===========================================================================
// CameraSystem writes SceneCameraView every frame (no stale data from previous frame)
// ===========================================================================

void TestWritesEveryFrameNoStaleData() {
    duct::ecs::World world;

    // Frame 1: active camera exists.
    {
        auto entity = world.CreateEntity();
        auto tResult = world.AddComponent<duct::scene::Transform>(entity);
        assert(tResult.IsOk());
        tResult.Unwrap().get().position = float3{0.0F, 0.0F, 5.0F};
        auto dResult = world.AddComponent<duct::scene::TransformDirty>(entity);
        assert(dResult.IsOk());
        auto cResult = world.AddComponent<duct::camera::CameraComponent>(entity);
        assert(cResult.IsOk());
        auto& cam = cResult.Unwrap().get();
        cam.active = true;

        duct::scene::ComputeWorldTransforms cwt(world);
        cwt.OnUpdate();

        duct::camera::CameraSystem cs(world);
        cs.OnUpdate();

        auto viewResult = world.GetSingleton<duct::scene::SceneCameraView>();
        assert(viewResult.IsOk());
        assert(viewResult.Unwrap().get().hasActiveCamera == true);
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

        auto viewResult = world.GetSingleton<duct::scene::SceneCameraView>();
        assert(viewResult.IsOk());
        assert(viewResult.Unwrap().get().hasActiveCamera == false);
    }
}

// ===========================================================================
// Missing SceneViewport singleton defaults to 16:9 aspect
// ===========================================================================

void TestMissingViewportDefaultsTo16by9() {
    duct::ecs::World world;

    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    auto tResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(tResult.IsOk());
    tResult.Unwrap().get().position = float3{0.0F, 0.0F, 5.0F};

    auto dResult = world.AddComponent<duct::scene::TransformDirty>(entity);
    assert(dResult.IsOk());

    auto cResult = world.AddComponent<duct::camera::CameraComponent>(entity);
    assert(cResult.IsOk());
    auto& cam = cResult.Unwrap().get();
    cam.fovY = kPi / 4.0F;
    cam.active = true;

    // Deliberately do NOT set SceneViewport singleton.

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::SceneCameraView>();
    assert(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    assert(view.hasActiveCamera == true);
    assert(!(view.projectionMatrix == float4x4::Identity()));
    assert(std::abs(view.cameraPosition.z - 5.0F) < 0.001F);
}

// ===========================================================================
// Invalid SceneViewport aspect ratio writes invalid scene view
// ===========================================================================

void TestInvalidViewportAspectWritesInvalidView() {
    duct::ecs::World world;

    world.SetSingleton<duct::scene::SceneViewport>(duct::scene::SceneViewport{0.0F});

    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    auto tResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(tResult.IsOk());
    tResult.Unwrap().get().position = float3{0.0F, 0.0F, 5.0F};

    auto dResult = world.AddComponent<duct::scene::TransformDirty>(entity);
    assert(dResult.IsOk());

    auto cResult = world.AddComponent<duct::camera::CameraComponent>(entity);
    assert(cResult.IsOk());

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::SceneCameraView>();
    assert(viewResult.IsOk());
    const auto& view = viewResult.Unwrap().get();
    assert(view.hasActiveCamera == false);
    assert(view.viewProjectionMatrix == float4x4::Identity());
}

// ===========================================================================
// Camera without LocalToWorld is not iterated
// ===========================================================================

void TestCameraWithoutLocalToWorldNotIterated() {
    duct::ecs::World world;

    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    auto tResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(tResult.IsOk());
    tResult.Unwrap().get().position = float3{0.0F, 0.0F, 5.0F};

    auto cResult = world.AddComponent<duct::camera::CameraComponent>(entity);
    assert(cResult.IsOk());

    // Do NOT run ComputeWorldTransforms, so no LocalToWorld.

    duct::camera::CameraSystem cs(world);
    cs.OnUpdate();

    auto viewResult = world.GetSingleton<duct::scene::SceneCameraView>();
    assert(viewResult.IsOk());
    assert(viewResult.Unwrap().get().hasActiveCamera == false);
}

} // namespace

int main() {
    TestDefaultCameraComponentValues();
    TestActivePerspectiveCameraWritesValidView();
    TestInactiveCameraNoActiveCamera();
    TestNoCameraEntityHasNoActiveCamera();
    TestInvalidFovSkipsCamera();
    TestHighestPriorityWins();
    TestPriorityTieResolvedByLowerIndex();
    TestOrthographicProjectionSucceeds();
    TestViewportAspectChangeReflected();
    TestWritesEveryFrameNoStaleData();
    TestMissingViewportDefaultsTo16by9();
    TestInvalidViewportAspectWritesInvalidView();
    TestCameraWithoutLocalToWorldNotIterated();
    return 0;
}
