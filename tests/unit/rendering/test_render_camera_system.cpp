#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_camera_system.h"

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
// Active camera with LocalToWorld writes correct view/projection to RenderViewData singleton
// ===========================================================================

void TestActiveCameraWritesViewProjection() {
    duct::ecs::World world;

    // Set up RenderViewport singleton
    world.SetSingleton<duct::scene_renderer::RenderViewport>(
        duct::scene_renderer::RenderViewport{16.0F / 9.0F});

    // Create camera entity with Transform, TransformDirty, RenderCamera
    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(transformResult.IsOk());
    auto& transform = transformResult.Unwrap().get();
    transform.position = float3{0.0F, 0.0F, 5.0F};

    auto dirtyResult = world.AddComponent<duct::scene::TransformDirty>(entity);
    assert(dirtyResult.IsOk());

    auto cameraResult = world.AddComponent<duct::scene_renderer::RenderCamera>(entity);
    assert(cameraResult.IsOk());
    auto& camera = cameraResult.Unwrap().get();
    camera.fovY = kPi / 4.0F;
    camera.nearPlane = 0.1F;
    camera.farPlane = 1000.0F;
    camera.active = true;

    // Compute world transforms to get LocalToWorld
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    // Verify LocalToWorld now exists
    auto ltwResult = world.GetComponent<duct::scene::LocalToWorld>(entity);
    assert(ltwResult.IsOk());

    // Run render camera system
    duct::scene_renderer::RenderCameraSystem rcs(world);
    rcs.OnUpdate();

    // Check RenderViewData was written
    auto vdResult = world.GetSingleton<duct::scene_renderer::RenderViewData>();
    assert(vdResult.IsOk());
    const auto& vd = vdResult.Unwrap().get();

    // View matrix should not be identity (camera at (0,0,5) looking -Z = center at (0,0,4))
    assert(!(vd.viewMatrix == float4x4::Identity()));
    // Projection should not be identity
    assert(!(vd.projectionMatrix == float4x4::Identity()));
    // VP should not be identity
    assert(!(vd.viewProjectionMatrix == float4x4::Identity()));
    // Camera position should be (0, 0, 5)
    assert(std::abs(vd.cameraPosition.x - 0.0F) < 0.001F);
    assert(std::abs(vd.cameraPosition.y - 0.0F) < 0.001F);
    assert(std::abs(vd.cameraPosition.z - 5.0F) < 0.001F);
}

// ===========================================================================
// No camera entity -> identity RenderViewData written
// ===========================================================================

void TestNoCameraIdentityViewData() {
    duct::ecs::World world;

    duct::scene_renderer::RenderCameraSystem rcs(world);
    rcs.OnUpdate();

    // RenderViewData should be set to identity
    auto vdResult = world.GetSingleton<duct::scene_renderer::RenderViewData>();
    assert(vdResult.IsOk());
    const auto& vd = vdResult.Unwrap().get();
    assert(vd.viewMatrix == float4x4::Identity());
    assert(vd.projectionMatrix == float4x4::Identity());
    assert(vd.viewProjectionMatrix == float4x4::Identity());
}

// ===========================================================================
// Camera with active=false is ignored
// ===========================================================================

void TestInactiveCameraIsIgnored() {
    duct::ecs::World world;

    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(transformResult.IsOk());
    auto& transform = transformResult.Unwrap().get();
    transform.position = float3{0.0F, 0.0F, 5.0F};

    auto dirtyResult = world.AddComponent<duct::scene::TransformDirty>(entity);
    assert(dirtyResult.IsOk());

    auto cameraResult = world.AddComponent<duct::scene_renderer::RenderCamera>(entity);
    assert(cameraResult.IsOk());
    auto& camera = cameraResult.Unwrap().get();
    camera.active = false;

    // Compute transforms
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    // Run render camera system
    duct::scene_renderer::RenderCameraSystem rcs(world);
    rcs.OnUpdate();

    // Should have identity view data since camera is inactive
    auto vdResult = world.GetSingleton<duct::scene_renderer::RenderViewData>();
    assert(vdResult.IsOk());
    const auto& vd = vdResult.Unwrap().get();
    assert(vd.viewMatrix == float4x4::Identity());
    assert(vd.projectionMatrix == float4x4::Identity());
    assert(vd.viewProjectionMatrix == float4x4::Identity());
}

// ===========================================================================
// Camera without LocalToWorld is not found (ForEachEntityWith doesn't iterate it)
// ===========================================================================

void TestCameraWithoutLocalToWorldNotIterated() {
    duct::ecs::World world;

    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    // Add Transform and RenderCamera, but NOT TransformDirty (so no LocalToWorld)
    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(transformResult.IsOk());
    auto& transform = transformResult.Unwrap().get();
    transform.position = float3{0.0F, 0.0F, 5.0F};

    auto cameraResult = world.AddComponent<duct::scene_renderer::RenderCamera>(entity);
    assert(cameraResult.IsOk());

    // Do NOT run ComputeWorldTransforms, so no LocalToWorld

    // Run render camera system
    duct::scene_renderer::RenderCameraSystem rcs(world);
    rcs.OnUpdate();

    // Since no entity has both RenderCamera AND LocalToWorld, identity is written
    auto vdResult = world.GetSingleton<duct::scene_renderer::RenderViewData>();
    assert(vdResult.IsOk());
    const auto& vd = vdResult.Unwrap().get();
    assert(vd.viewMatrix == float4x4::Identity());
    assert(vd.viewProjectionMatrix == float4x4::Identity());
}

// ===========================================================================
// Invalid FOV (0 or >= pi) writes identity
// ===========================================================================

void TestInvalidFovWritesIdentity() {
    duct::ecs::World world;

    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(transformResult.IsOk());
    auto& transform = transformResult.Unwrap().get();
    transform.position = float3{0.0F, 0.0F, 5.0F};

    auto dirtyResult = world.AddComponent<duct::scene::TransformDirty>(entity);
    assert(dirtyResult.IsOk());

    auto cameraResult = world.AddComponent<duct::scene_renderer::RenderCamera>(entity);
    assert(cameraResult.IsOk());
    auto& camera = cameraResult.Unwrap().get();
    camera.fovY = 0.0F; // Invalid: must be in (0, pi)
    camera.active = true;

    // Compute transforms
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    // Run render camera system
    duct::scene_renderer::RenderCameraSystem rcs(world);
    rcs.OnUpdate();

    // TryPerspective fails for fovY=0, camera skipped, identity written
    auto vdResult = world.GetSingleton<duct::scene_renderer::RenderViewData>();
    assert(vdResult.IsOk());
    const auto& vd = vdResult.Unwrap().get();
    assert(vd.viewMatrix == float4x4::Identity());
    assert(vd.projectionMatrix == float4x4::Identity());
    assert(vd.viewProjectionMatrix == float4x4::Identity());
}

// ===========================================================================
// Missing RenderViewport singleton -> defaults to 16:9 aspect
// ===========================================================================

void TestMissingViewportDefaultsTo16by9() {
    duct::ecs::World world;

    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    auto transformResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(transformResult.IsOk());
    auto& transform = transformResult.Unwrap().get();
    transform.position = float3{0.0F, 0.0F, 5.0F};

    auto dirtyResult = world.AddComponent<duct::scene::TransformDirty>(entity);
    assert(dirtyResult.IsOk());

    auto cameraResult = world.AddComponent<duct::scene_renderer::RenderCamera>(entity);
    assert(cameraResult.IsOk());
    auto& camera = cameraResult.Unwrap().get();
    camera.fovY = kPi / 4.0F;
    camera.active = true;

    // Deliberately do NOT set RenderViewport singleton

    // Compute transforms
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    // Run render camera system
    duct::scene_renderer::RenderCameraSystem rcs(world);
    rcs.OnUpdate();

    // Should still produce valid non-identity view/projection using 16:9 default aspect
    auto vdResult = world.GetSingleton<duct::scene_renderer::RenderViewData>();
    assert(vdResult.IsOk());
    const auto& vd = vdResult.Unwrap().get();
    assert(!(vd.viewMatrix == float4x4::Identity()));
    assert(!(vd.projectionMatrix == float4x4::Identity()));
    assert(!(vd.viewProjectionMatrix == float4x4::Identity()));
    assert(std::abs(vd.cameraPosition.z - 5.0F) < 0.001F);
}

} // namespace

int main() {
    TestActiveCameraWritesViewProjection();
    TestNoCameraIdentityViewData();
    TestInactiveCameraIsIgnored();
    TestCameraWithoutLocalToWorldNotIterated();
    TestInvalidFovWritesIdentity();
    TestMissingViewportDefaultsTo16by9();
    return 0;
}
