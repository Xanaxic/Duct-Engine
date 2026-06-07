#include "engine/rendering/scene_renderer/gpu_material_cache.h"
#include "engine/rendering/scene_renderer/gpu_mesh_cache.h"
#include "engine/rendering/scene_renderer/gpu_texture_cache.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/scene_renderer.h"

#include "engine/core/io/vfs.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/ecs/world.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/render_visibility.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <cstdint>
#include <gtest/gtest.h>
#include <vector>

namespace {

using duct::math::float3;
using duct::resource::MeshResource;
using duct::resource::ResourceTraits;
using duct::resource::StaticMeshVertex;
using duct::tests::rendering::MockDevice;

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
    std::unique_ptr<duct::gpu::GPUResourceBridge> bridge =
        std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache meshCache{device, *bridge};
    duct::scene_renderer::GpuTextureCache textureCache{device, *bridge};
    duct::scene_renderer::GpuMaterialCache materialCache{device, *bridge,
                                                         duct::rhi::DescriptorLayoutHandle(1, 1)};

    duct::ecs::EntityHandle entity;

    SceneRendererVisFixture() {
        const std::string path = "/meshes/vis_test";
        (void)resources.RegisterLoaded<MeshResource>(path, MakeSingleSubmeshMesh());
        duct::core::AssetId id{42, 0};
        (void)assets.RegisterAsset(id, path, ResourceTraits<MeshResource>::GetTypeHash());

        entity = world.CreateEntity();
        world.AddComponent<duct::scene::Transform>(entity).Unwrap().get().position =
            float3{0.0F, 0.0F, 0.0F};
        (void)world.AddComponent<duct::scene::TransformDirty>(entity);
        auto& mr = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
        mr.visible = true;
        mr.meshRef.assetId = id;

        duct::scene::ComputeWorldTransforms cwt(world);
        cwt.OnUpdate();

        world.SetSingleton<duct::scene_renderer::RenderViewData>(
            duct::scene_renderer::RenderViewData{.hasActiveCamera = true});
    }
};

// ---------------------------------------------------------------------------

TEST(SceneRendererVisibility, RenderVisibilityFalseSkipsDrawCommand) {
    SceneRendererVisFixture f;
    f.world.AddComponent<duct::scene::RenderVisibility>(f.entity).Unwrap().get().visibleThisFrame =
        false;

    duct::scene_renderer::SceneRenderer renderer(f.world, f.resources, f.assets, f.meshCache,
                                                  f.textureCache, f.materialCache);
    EXPECT_TRUE(renderer.OnUpdate().IsOk());
    EXPECT_EQ(renderer.GetDrawCommands().size(), 0u);
}

TEST(SceneRendererVisibility, MissingRenderVisibilityRendersByDefault) {
    SceneRendererVisFixture f;
    // Do NOT add RenderVisibility — missing component means default visible.

    duct::scene_renderer::SceneRenderer renderer(f.world, f.resources, f.assets, f.meshCache,
                                                  f.textureCache, f.materialCache);
    EXPECT_TRUE(renderer.OnUpdate().IsOk());
    EXPECT_EQ(renderer.GetDrawCommands().size(), 1u);
}

TEST(SceneRendererVisibility, MeshRendererVisibleFalseStillSkips) {
    SceneRendererVisFixture f;
    // visible=false AND visibleThisFrame=true: author toggle wins.
    f.world.GetComponent<duct::scene::MeshRenderer>(f.entity).Unwrap().get().visible = false;
    f.world.AddComponent<duct::scene::RenderVisibility>(f.entity).Unwrap().get().visibleThisFrame =
        true;

    duct::scene_renderer::SceneRenderer renderer(f.world, f.resources, f.assets, f.meshCache,
                                                  f.textureCache, f.materialCache);
    EXPECT_TRUE(renderer.OnUpdate().IsOk());
    EXPECT_EQ(renderer.GetDrawCommands().size(), 0u);
}

} // namespace
