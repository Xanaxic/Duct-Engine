#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/scene_renderer/culling_types.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/scene_renderer.h"

#include "engine/core/io/vfs.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/ecs/world.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/render_visibility.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/mock_rhi_device.h"
#include "tests/shared/scene/transform_dirty_test_helpers.h"

#include <cstdint>
#include <gtest/gtest.h>
#include <memory>
#include <utility>
#include <vector>

namespace {

using duct::math::float3;
using duct::resource::MeshResource;
using duct::resource::ResourceTraits;
using duct::resource::StaticMeshVertex;
using duct::tests::rendering::CreateMockMaterialBindGroupLayout;
using duct::tests::rendering::MockDevice;
using duct::tests::scene::AddTransformDirty;

[[nodiscard]] auto MakeSingleSubmeshMesh() -> MeshResource {
    return MeshResource(
        std::vector<StaticMeshVertex>{
            {{0.0F, 0.0F, 0.0F}, {0.0F, 0.0F, 1.0F}, {0.0F, 0.0F}, {1.0F, 0.0F, 0.0F, 1.0F}},
            {{1.0F, 0.0F, 0.0F}, {0.0F, 0.0F, 1.0F}, {1.0F, 0.0F}, {1.0F, 0.0F, 0.0F, 1.0F}},
            {{0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 1.0F}, {0.5F, 1.0F}, {1.0F, 0.0F, 0.0F, 1.0F}},
        },
        std::vector<std::uint32_t>{0, 1, 2}, std::vector<MeshResource::SubMesh>{{0, 3, 0}});
}

struct SceneRendererVisFixture {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources{vfs};
    duct::resource::AssetRegistry assets;
    MockDevice device;
    std::unique_ptr<duct::gpu_runtime::GpuRuntime> gpuRuntime;
    std::unique_ptr<duct::render_residency::RenderResidencyManager> residency;

    duct::ecs::EntityHandle entity;

    SceneRendererVisFixture() {
        device.SetPrimaryPresentationTarget(64, 64, duct::rhi::Format::R8G8B8A8_UNorm);
        auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
            duct::gpu_runtime::GpuRuntimeCreateDesc{.device = &device});
        EXPECT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
        gpuRuntime =
            std::make_unique<duct::gpu_runtime::GpuRuntime>(std::move(runtimeResult).Unwrap());
        auto materialLayout = CreateMockMaterialBindGroupLayout(device);
        auto environmentLayout =
            duct::render_residency::RenderResidencyManager::CreateEnvironmentBindGroupLayout(
                device);
        EXPECT_TRUE(environmentLayout.IsOk());
        residency = std::make_unique<duct::render_residency::RenderResidencyManager>(
            device, *gpuRuntime, materialLayout, environmentLayout.Unwrap());

        const std::string path = "/meshes/vis_test";
        (void)resources.RegisterLoaded<MeshResource>(path, MakeSingleSubmeshMesh());
        duct::core::AssetId id{42, 0};
        (void)assets.RegisterAsset(id, path, ResourceTraits<MeshResource>::GetTypeHash());
        const std::string materialPath = "/materials/vis_default";
        duct::core::AssetId materialId{43, 0};
        duct::resource::MaterialTextureSlots slots;
        duct::resource::MaterialResource material(duct::math::float4{1.0F, 1.0F, 1.0F, 1.0F}, 0.0F,
                                                  0.5F, 1.0F, duct::math::float3{0.0F, 0.0F, 0.0F},
                                                  slots);
        (void)resources.RegisterLoaded<duct::resource::MaterialResource>(materialPath,
                                                                         std::move(material));
        (void)assets.RegisterAsset(materialId, materialPath,
                                   ResourceTraits<duct::resource::MaterialResource>::GetTypeHash());

        entity = world.CreateEntity();
        world.AddComponent<duct::scene::Transform>(entity).Unwrap().get().position =
            float3{0.0F, 0.0F, 0.0F};
        (void)world.AddComponent<duct::scene::LocalToWorld>(entity);
        (void)AddTransformDirty(world, entity);
        auto& mr = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
        mr.visible = true;
        mr.meshRef.assetId = id;
        mr.materialRef.assetId = materialId;

        duct::scene::ComputeWorldTransforms cwt(world);
        cwt.OnUpdate();

        world.SetSingleton<duct::scene_renderer::RenderViewData>(
            duct::scene_renderer::RenderViewData{.hasActiveCamera = true});
    }
};

// Simulates what CullingSystem does: stamp a generation on the component and publish
// the matching CullingFrameState singleton so SceneRenderer trusts the result.
void StampCullingGeneration(duct::ecs::World& world, duct::ecs::EntityHandle entity,
                            bool visibleThisFrame, std::uint64_t generation = 1) {
    auto* vis = world.TryGetComponent<duct::scene::RenderVisibility>(entity);
    if (vis == nullptr) {
        vis = &world.AddComponent<duct::scene::RenderVisibility>(entity).Unwrap().get();
    }
    vis->visibleThisFrame = visibleThisFrame;
    vis->cullingGeneration = generation;
    world.SetSingleton<duct::scene_renderer::CullingFrameState>(
        duct::scene_renderer::CullingFrameState{.currentGeneration = generation});
}

// ---------------------------------------------------------------------------

TEST(SceneRendererVisibility, RenderVisibilityFalseSkipsRenderItem) {
    SceneRendererVisFixture f;
    // Simulate CullingSystem stamping entity as invisible with a fresh generation.
    StampCullingGeneration(f.world, f.entity, /*visibleThisFrame=*/false);

    duct::scene_renderer::SceneRenderer renderer(f.world, f.resources, f.assets, *f.residency);
    EXPECT_TRUE(renderer.OnUpdate().IsOk());
    EXPECT_EQ(renderer.GetRenderItemBatch().GetItems().size(), 0u);

    const auto& metrics = renderer.GetFrameMetrics();
    EXPECT_EQ(metrics.matchedEntityCount, 1U);
    EXPECT_EQ(metrics.visibleEntityCount, 0U);
    EXPECT_EQ(metrics.culledEntityCount, 1U);
    EXPECT_EQ(metrics.generatedRenderItemCount, 0U);
    EXPECT_EQ(renderer.GetVisibilitySet().GetCulledCount(), 1U);
}

TEST(SceneRendererVisibility, MissingRenderVisibilityRendersByDefault) {
    SceneRendererVisFixture f;
    // No RenderVisibility component at all: renderer must conservatively render the entity.

    duct::scene_renderer::SceneRenderer renderer(f.world, f.resources, f.assets, *f.residency);
    EXPECT_TRUE(renderer.OnUpdate().IsOk());
    EXPECT_EQ(renderer.GetRenderItemBatch().GetItems().size(), 1u);
    EXPECT_EQ(renderer.GetFrameMetrics().visibleEntityCount, 1U);
}

TEST(SceneRendererVisibility, StaleRenderVisibilityRendersByDefault) {
    SceneRendererVisFixture f;
    // Set visibleThisFrame=false with generation=1, but CullingFrameState has generation=2.
    // The mismatch means the component is stale and the renderer must conservatively render.
    f.world.AddComponent<duct::scene::RenderVisibility>(f.entity).Unwrap().get().visibleThisFrame =
        false;
    // cullingGeneration stays 0 (default), but we advance the world singleton to generation=2.
    f.world.SetSingleton<duct::scene_renderer::CullingFrameState>(
        duct::scene_renderer::CullingFrameState{.currentGeneration = 2});

    duct::scene_renderer::SceneRenderer renderer(f.world, f.resources, f.assets, *f.residency);
    EXPECT_TRUE(renderer.OnUpdate().IsOk());
    EXPECT_EQ(renderer.GetRenderItemBatch().GetItems().size(),
              1u); // Stale = conservative = render.
    EXPECT_EQ(renderer.GetFrameMetrics().visibleEntityCount, 1U);
}

TEST(SceneRendererVisibility, MeshRendererVisibleFalseStillSkips) {
    SceneRendererVisFixture f;
    // visible=false on MeshRenderer: author toggle wins regardless of culling result.
    f.world.GetComponent<duct::scene::MeshRenderer>(f.entity).Unwrap().get().visible = false;
    StampCullingGeneration(f.world, f.entity, /*visibleThisFrame=*/true);

    duct::scene_renderer::SceneRenderer renderer(f.world, f.resources, f.assets, *f.residency);
    EXPECT_TRUE(renderer.OnUpdate().IsOk());
    EXPECT_EQ(renderer.GetRenderItemBatch().GetItems().size(), 0u);
    EXPECT_EQ(renderer.GetFrameMetrics().hiddenEntityCount, 1U);
}

} // namespace
