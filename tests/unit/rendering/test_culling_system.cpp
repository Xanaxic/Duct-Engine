#include "engine/rendering/scene_renderer/culling_system.h"

#include "engine/core/io/vfs.h"
#include "engine/core/math/culling.h"
#include "engine/core/math/geometry.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/scene_renderer/loaded_mesh_resolver.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/render_visibility.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/scene/transform_dirty_test_helpers.h"

#include <cstdint>
#include <gtest/gtest.h>
#include <random>
#include <vector>

namespace {

using duct::math::float3;
using duct::math::float4x4;
using duct::resource::MeshResource;
using duct::resource::ResourceTraits;
using duct::resource::StaticMeshVertex;
using duct::tests::scene::AddTransformDirty;

[[nodiscard]] auto MakeMeshAt(float3 center, float half) -> MeshResource {
    return MeshResource(
        std::vector<StaticMeshVertex>{
            {{center.x - half, center.y - half, center.z - half}, {0, 0, 1}, {0, 0}, {1, 0, 0, 1}},
            {{center.x + half, center.y - half, center.z + half}, {0, 0, 1}, {1, 0}, {1, 0, 0, 1}},
            {{center.x, center.y + half, center.z}, {0, 0, 1}, {0.5F, 1}, {1, 0, 0, 1}},
        },
        std::vector<std::uint32_t>{0, 1, 2}, std::vector<MeshResource::SubMesh>{{0, 3, 0}});
}

void SetForwardCamera(duct::ecs::World& world) {
    auto view = float4x4::TryLookAt(float3{0, 0, 0}, float3{0, 0, -1}, float3{0, 1, 0}).Unwrap();
    auto proj =
        float4x4::TryPerspective(duct::math::kPi / 4.0F, 16.0F / 9.0F, 0.1F, 1000.0F).Unwrap();
    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true,
                                             .viewMatrix = view,
                                             .projectionMatrix = proj,
                                             .viewProjectionMatrix = proj * view,
                                             .cameraPosition = float3{0, 0, 0}});
}

[[nodiscard]] auto SpawnMeshEntity(duct::ecs::World& world, duct::resource::ResourceRegistry& res,
                                   duct::resource::AssetRegistry& assets, const std::string& path,
                                   duct::core::AssetId assetId, float3 position, float half)
    -> duct::ecs::EntityHandle {
    (void)res.RegisterLoaded<MeshResource>(path, MakeMeshAt(float3{0, 0, 0}, half));
    (void)assets.RegisterAsset(assetId, path, ResourceTraits<MeshResource>::GetTypeHash());
    auto e = world.CreateEntity();
    world.AddComponent<duct::scene::Transform>(e).Unwrap().get().position = position;
    (void)world.AddComponent<duct::scene::LocalToWorld>(e);
    (void)AddTransformDirty(world, e);
    auto& mr = world.AddComponent<duct::scene::MeshRenderer>(e).Unwrap().get();
    mr.visible = true;
    mr.meshRef.assetId = assetId;
    return e;
}

void UpdateTransforms(duct::ecs::World& world) {
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();
}

[[nodiscard]] auto VisibilityOf(duct::ecs::World& world, duct::ecs::EntityHandle e) -> bool {
    auto* vis = world.TryGetComponent<duct::scene::RenderVisibility>(e);
    return vis != nullptr && vis->visibleThisFrame;
}

// ---------------------------------------------------------------------------

TEST(CullingSystem, FrontObjectVisible) {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry res(vfs);
    duct::resource::AssetRegistry assets;

    auto e = SpawnMeshEntity(world, res, assets, "/m/front", {1, 0}, float3{0, 0, -10}, 1.0F);
    UpdateTransforms(world);
    SetForwardCamera(world);

    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());
    duct::scene_renderer::CullingSystem culling(world, assets, res, jobs);
    EXPECT_TRUE(culling.Run().IsOk());
    EXPECT_TRUE(VisibilityOf(world, e));
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(CullingSystem, BehindObjectCulled) {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry res(vfs);
    duct::resource::AssetRegistry assets;

    // Camera looks toward -Z, so +Z is behind.
    auto e = SpawnMeshEntity(world, res, assets, "/m/back", {1, 0}, float3{0, 0, 10}, 1.0F);
    UpdateTransforms(world);
    SetForwardCamera(world);

    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());
    duct::scene_renderer::CullingSystem culling(world, assets, res, jobs);
    EXPECT_TRUE(culling.Run().IsOk());
    EXPECT_FALSE(VisibilityOf(world, e));
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(CullingSystem, NoActiveCameraKeepsAllVisible) {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry res(vfs);
    duct::resource::AssetRegistry assets;

    auto e = SpawnMeshEntity(world, res, assets, "/m/x", {1, 0}, float3{0, 0, 10}, 1.0F);
    UpdateTransforms(world);
    // No camera set: all entities remain visible (conservative).

    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());
    duct::scene_renderer::CullingSystem culling(world, assets, res, jobs);
    EXPECT_TRUE(culling.Run().IsOk());
    EXPECT_TRUE(VisibilityOf(world, e));
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(CullingSystem, NullMeshRefKeepsVisible) {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry res(vfs);
    duct::resource::AssetRegistry assets;

    SetForwardCamera(world);
    auto e = world.CreateEntity();
    world.AddComponent<duct::scene::Transform>(e).Unwrap().get().position = float3{0, 0, 10};
    (void)world.AddComponent<duct::scene::LocalToWorld>(e);
    (void)AddTransformDirty(world, e);
    (void)world.AddComponent<duct::scene::MeshRenderer>(e);
    UpdateTransforms(world);

    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());
    duct::scene_renderer::CullingSystem culling(world, assets, res, jobs);
    EXPECT_TRUE(culling.Run().IsOk());
    EXPECT_TRUE(VisibilityOf(world, e));
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(CullingSystem, UnloadedMeshKeepsVisible) {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry res(vfs);
    duct::resource::AssetRegistry assets;

    SetForwardCamera(world);
    duct::core::AssetId id{1, 0};
    (void)assets.RegisterAsset(id, "/m/unloaded", ResourceTraits<MeshResource>::GetTypeHash());
    auto e = world.CreateEntity();
    world.AddComponent<duct::scene::Transform>(e).Unwrap().get().position = float3{0, 0, 10};
    (void)world.AddComponent<duct::scene::LocalToWorld>(e);
    (void)AddTransformDirty(world, e);
    auto& mr = world.AddComponent<duct::scene::MeshRenderer>(e).Unwrap().get();
    mr.visible = true;
    mr.meshRef.assetId = id;
    UpdateTransforms(world);

    duct::jobs::JobSystem jobs2;
    ASSERT_TRUE(jobs2.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());
    duct::scene_renderer::CullingSystem culling2(world, assets, res, jobs2);
    EXPECT_TRUE(culling2.Run().IsOk());
    EXPECT_TRUE(VisibilityOf(world, e));
    EXPECT_TRUE(jobs2.Shutdown().IsOk());
}

// Stale-false regression: entity culled in one frame must be reset to visible when
// camera goes off.
TEST(CullingSystem, StaleFalseIsResetEachFrame) {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry res(vfs);
    duct::resource::AssetRegistry assets;

    auto e = SpawnMeshEntity(world, res, assets, "/m/behind", {1, 0}, float3{0, 0, 10}, 1.0F);
    UpdateTransforms(world);
    SetForwardCamera(world);

    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());
    duct::scene_renderer::CullingSystem culling(world, assets, res, jobs);

    EXPECT_TRUE(culling.Run().IsOk());
    EXPECT_FALSE(VisibilityOf(world, e)); // Culled: behind camera.

    // Phase0 reset must fire even when there is no active camera.
    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = false});
    EXPECT_TRUE(culling.Run().IsOk());
    EXPECT_TRUE(VisibilityOf(world, e)); // Reset to true by phase0.

    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

// Parallel cull output must match the scalar TryCullAABBs oracle bit-for-bit.
TEST(CullingSystem, ParallelMatchesOracle) {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry res(vfs);
    duct::resource::AssetRegistry assets;

    SetForwardCamera(world);
    auto viewResult = world.GetSingleton<duct::scene_renderer::RenderViewData>();
    ASSERT_TRUE(viewResult.IsOk());
    const auto frustum = duct::math::BuildFrustumFromViewProjection(
        viewResult.Unwrap().get().viewProjectionMatrix);

    constexpr int kN = 1000;
    std::mt19937 rng(12345);
    std::uniform_real_distribution<float> dist(-50.0F, 50.0F);
    std::vector<duct::ecs::EntityHandle> entities;
    for (int i = 0; i < kN; ++i) {
        const float3 pos{dist(rng), dist(rng), dist(rng)};
        auto e = SpawnMeshEntity(world, res, assets, "/m/n" + std::to_string(i),
                                 {static_cast<std::uint32_t>(i + 1), 0}, pos, 0.5F);
        entities.push_back(e);
    }
    UpdateTransforms(world);

    std::vector<duct::math::AABB> oracleBounds;
    for (auto e : entities) {
        auto ltwResult = world.GetComponent<duct::scene::LocalToWorld>(e);
        ASSERT_TRUE(ltwResult.IsOk()) << ltwResult.GetError().Message();
        const auto& ltw = ltwResult.Unwrap().get();

        auto meshRendererResult = world.GetComponent<duct::scene::MeshRenderer>(e);
        ASSERT_TRUE(meshRendererResult.IsOk()) << meshRendererResult.GetError().Message();
        const auto& mr = meshRendererResult.Unwrap().get();

        auto handleResult =
            duct::scene_renderer::FindLoadedMeshResource<duct::resource::MeshResource>(
                mr.meshRef, assets, res);
        ASSERT_TRUE(handleResult.IsOk()) << handleResult.GetError().Message();
        const auto handle = handleResult.Unwrap();

        auto meshResult = res.Get<duct::resource::MeshResource>(handle);
        ASSERT_TRUE(meshResult.IsOk()) << meshResult.GetError().Message();
        const auto& mesh = meshResult.Unwrap().get();
        oracleBounds.push_back(duct::math::TransformAABB(ltw.matrix, mesh.GetBoundingBox()));
    }
    std::vector<std::uint8_t> oracleMask(oracleBounds.size(), 0);
    duct::math::CullAABBs(oracleBounds, frustum, oracleMask);

    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.workerCount = 4}).IsOk());
    duct::scene_renderer::CullingSystem culling(world, assets, res, jobs);
    EXPECT_TRUE(culling.Run().IsOk());

    for (std::size_t i = 0; i < entities.size(); ++i) {
        EXPECT_EQ(VisibilityOf(world, entities[i]), oracleMask[i] != 0)
            << "mismatch at entity index " << i;
    }
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

// Single-thread and multi-thread paths must produce identical visibility results.
TEST(CullingSystem, SingleThreadMatchesMultiThread) {
    constexpr int kN = 200;
    std::mt19937 rng(99);
    std::uniform_real_distribution<float> dist(-30.0F, 30.0F);

    auto buildScene = [&](duct::ecs::World& world, duct::resource::ResourceRegistry& res,
                          duct::resource::AssetRegistry& assets,
                          std::vector<duct::ecs::EntityHandle>& out) {
        SetForwardCamera(world);
        for (int i = 0; i < kN; ++i) {
            const float3 pos{dist(rng), dist(rng), dist(rng)};
            auto e = SpawnMeshEntity(world, res, assets, "/m/st" + std::to_string(i),
                                     {static_cast<std::uint32_t>(i + 1), 0}, pos, 0.5F);
            out.push_back(e);
        }
        UpdateTransforms(world);
    };

    duct::ecs::World worldST;
    duct::io::VFS vfsST;
    duct::resource::ResourceRegistry resST(vfsST);
    duct::resource::AssetRegistry assetsST;
    std::vector<duct::ecs::EntityHandle> entitiesST;
    buildScene(worldST, resST, assetsST, entitiesST);

    duct::jobs::JobSystem jobsST;
    ASSERT_TRUE(jobsST.Initialize(duct::jobs::JobSystemDesc{.singleThread = true}).IsOk());
    duct::scene_renderer::CullingSystem cullingST(worldST, assetsST, resST, jobsST);
    EXPECT_TRUE(cullingST.Run().IsOk());
    EXPECT_TRUE(jobsST.Shutdown().IsOk());

    // Reset RNG to same seed so the second scene is identical.
    rng.seed(99);
    duct::ecs::World worldMT;
    duct::io::VFS vfsMT;
    duct::resource::ResourceRegistry resMT(vfsMT);
    duct::resource::AssetRegistry assetsMT;
    std::vector<duct::ecs::EntityHandle> entitiesMT;
    buildScene(worldMT, resMT, assetsMT, entitiesMT);

    duct::jobs::JobSystem jobsMT;
    ASSERT_TRUE(jobsMT.Initialize(duct::jobs::JobSystemDesc{.workerCount = 4}).IsOk());
    duct::scene_renderer::CullingSystem cullingMT(worldMT, assetsMT, resMT, jobsMT);
    EXPECT_TRUE(cullingMT.Run().IsOk());
    EXPECT_TRUE(jobsMT.Shutdown().IsOk());

    ASSERT_EQ(entitiesST.size(), entitiesMT.size());
    for (std::size_t i = 0; i < entitiesST.size(); ++i) {
        EXPECT_EQ(VisibilityOf(worldST, entitiesST[i]), VisibilityOf(worldMT, entitiesMT[i]))
            << "singleThread vs multiThread mismatch at index " << i;
    }
}

} // namespace
