#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/io/vfs.h"
#include "engine/core/math/constants.h"
#include "engine/core/math/geometry.h"
#include "engine/core/math/quat.h"
#include "engine/ecs/world.h"
#include "engine/rendering/scene_renderer/render_camera_system.h"
#include "engine/rendering/scene_renderer/scene_renderer.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/load_plan.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/camera_view.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/scene_extract_test_support.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <algorithm>

#include <cmath>

#include <cstddef>

#include <filesystem>

#include <fstream>

#include <span>

#include <string>

#include <vector>

namespace {

using duct::resource::Handle;

using duct::resource::ManifestDependencyUsage;
using duct::resource::MaterialResource;
using duct::resource::MeshResource;
using duct::resource::TextureResource;
using duct::resource::Traits;

void WriteBinaryFile(const std::filesystem::path& path, std::span<const std::byte> bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    EXPECT_TRUE(file);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    EXPECT_TRUE(file.good());
}

[[nodiscard]] auto MakeTriangleMesh() -> MeshResource {
    return MeshResource(
        std::vector<duct::resource::StaticMeshVertex>{
            {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        },
        std::vector<std::uint32_t>{0, 1, 2}, std::vector<MeshResource::SubMesh>{{0, 3, 0}});
}

[[nodiscard]] auto MakeTexture() -> TextureResource {
    std::vector<std::byte> pixels(16);
    for (std::size_t i = 0; i < 4; ++i) {
        pixels[i * 4 + 0] = std::byte{0x80};
        pixels[i * 4 + 1] = std::byte{0x40};
        pixels[i * 4 + 2] = std::byte{0x20};
        pixels[i * 4 + 3] = std::byte{0xFF};
    }
    return TextureResource(2, 2, duct::resource::TextureFormat::R8G8B8A8_SRGB, std::move(pixels));
}

[[nodiscard]] auto MakeMaterial(duct::core::AssetId textureId) -> MaterialResource {
    duct::resource::MaterialTextureSlots slots;
    slots.baseColorMap.texture.assetId = textureId;
    return MaterialResource(duct::math::float4{0.8f, 0.2f, 0.1f, 1.0f}, 0.4f, 0.6f, 1.5f,
                            duct::math::float3{0.2f, 0.1f, 0.0f}, std::move(slots),
                            duct::resource::MaterialAlphaMode::Opaque, 0.5f, false);
}

void WriteResourceFiles(const duct::tests::TempDir& tempDir, const MeshResource& mesh,
                        const TextureResource& texture, const MaterialResource& material) {
    auto meshBytes = duct::resource::WriteMeshToBytes(mesh);
    ASSERT_TRUE(meshBytes.IsOk());
    auto meshData = std::move(meshBytes).Unwrap();
    WriteBinaryFile(tempDir.Subpath("model.ductmesh"), meshData);

    auto textureBytes = duct::resource::WriteTextureToBytes(texture);
    ASSERT_TRUE(textureBytes.IsOk());
    auto textureData = std::move(textureBytes).Unwrap();
    WriteBinaryFile(tempDir.Subpath("model_0.ducttex"), textureData);

    auto materialBytes = duct::resource::WriteMaterialToBytes(material);
    ASSERT_TRUE(materialBytes.IsOk());
    auto materialData = std::move(materialBytes).Unwrap();
    WriteBinaryFile(tempDir.Subpath("model_0.ductmat"), materialData);
}

[[nodiscard]] auto MakeManifest(duct::core::AssetId meshId, duct::core::AssetId textureId,
                                duct::core::AssetId materialId) -> duct::resource::AssetManifest {
    duct::resource::AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = meshId;

    manifest.assets.push_back(duct::resource::ManifestEntry{
        .assetId = meshId,
        .artifactId = duct::core::ArtifactId{0x4000000000000000ULL, 0x0000000000000001ULL},
        .typeName = std::string(Traits<MeshResource>::GetTypeName()),
        .path = "model.ductmesh",
        .kind = duct::resource::asset_kind_ids::kMesh,
        .slot = 0,
    });
    manifest.assets.push_back(duct::resource::ManifestEntry{
        .assetId = textureId,
        .artifactId = duct::core::ArtifactId{0x4000000000000000ULL, 0x0000000000000002ULL},
        .typeName = std::string(Traits<TextureResource>::GetTypeName()),
        .path = "model_0.ducttex",
        .kind = duct::resource::asset_kind_ids::kBaseColorTexture,
        .slot = 0,
    });
    manifest.assets.push_back(duct::resource::ManifestEntry{
        .assetId = materialId,
        .artifactId = duct::core::ArtifactId{0x4000000000000000ULL, 0x0000000000000003ULL},
        .typeName = std::string(Traits<MaterialResource>::GetTypeName()),
        .path = "model_0.ductmat",
        .kind = duct::resource::asset_kind_ids::kMaterial,
        .slot = 0,
    });
    manifest.dependencies.push_back(duct::resource::ManifestDependency{
        .fromAssetId = materialId,
        .toAssetId = textureId,
        .usage = ManifestDependencyUsage::BaseColor,
    });
    return manifest;
}

[[nodiscard]] auto FindNodeIndex(const duct::resource::LoadPlan& plan, duct::core::AssetId assetId)
    -> std::size_t {
    for (std::size_t i = 0; i < plan.nodes.size(); ++i) {
        if (plan.nodes[i].request.assetId == assetId) {
            return i;
        }
    }
    EXPECT_TRUE(false);
    return 0;
}

[[nodiscard]] auto FindBatchIndex(const duct::resource::LoadPlan& plan, std::size_t nodeIndex)
    -> std::size_t {
    for (std::size_t batch = 0; batch < plan.batches.size(); ++batch) {
        const auto& indices = plan.batches[batch].nodeIndices;
        if (std::find(indices.begin(), indices.end(), nodeIndex) != indices.end()) {
            return batch;
        }
    }
    EXPECT_TRUE(false);
    return 0;
}

struct LoadedSet {
    Handle<MeshResource> mesh;
    Handle<TextureResource> texture;
    Handle<MaterialResource> material;
};

[[nodiscard]] auto LoadInPlanOrder(duct::resource::Registry& resources,
                                   const duct::resource::AssetRegistry& assets,
                                   const duct::resource::LoadPlan& plan) -> LoadedSet {
    LoadedSet loaded;
    for (const auto& batch : plan.batches) {
        for (auto nodeIndex : batch.nodeIndices) {
            const auto& node = plan.nodes[nodeIndex];
            if (node.kind == duct::resource::asset_kind_ids::kMesh) {
                EXPECT_TRUE(node.request.expectedTypeHash == Traits<MeshResource>::GetTypeHash());
                auto result =
                    duct::resource::LoadResourceNow<MeshResource>(resources, assets, node.request);
                if (result.IsErr()) {
                    ADD_FAILURE() << result.GetError().Message();
                    return loaded;
                }
                loaded.mesh = std::move(result).Unwrap();
            } else if (node.kind == duct::resource::asset_kind_ids::kBaseColorTexture) {
                EXPECT_TRUE(node.request.expectedTypeHash ==
                            Traits<TextureResource>::GetTypeHash());
                auto result = duct::resource::LoadResourceNow<TextureResource>(resources, assets,
                                                                               node.request);
                if (result.IsErr()) {
                    ADD_FAILURE() << result.GetError().Message();
                    return loaded;
                }
                loaded.texture = std::move(result).Unwrap();
            } else if (node.kind == duct::resource::asset_kind_ids::kMaterial) {
                EXPECT_TRUE(node.request.expectedTypeHash ==
                            Traits<MaterialResource>::GetTypeHash());
                auto result = duct::resource::LoadResourceNow<MaterialResource>(resources, assets,
                                                                                node.request);
                if (result.IsErr()) {
                    ADD_FAILURE() << result.GetError().Message();
                    return loaded;
                }
                loaded.material = std::move(result).Unwrap();
            }
        }
    }
    EXPECT_TRUE(!loaded.mesh.IsNull());
    EXPECT_TRUE(!loaded.texture.IsNull());
    EXPECT_TRUE(!loaded.material.IsNull());
    return loaded;
}

[[nodiscard]] auto AllFinite(const duct::math::float4x4& matrix) -> bool {
    const float* values = &matrix.m[0][0];
    for (std::size_t i = 0; i < 16; ++i) {
        if (!std::isfinite(values[i])) {
            return false;
        }
    }
    return true;
}

void TestAssetToFrameCpuE2E() {
    auto tempDirResult = duct::tests::TempDir::Create("a2f");
    ASSERT_TRUE(tempDirResult.IsOk());
    auto tempDir = std::move(tempDirResult).Unwrap();

    const auto meshId = duct::core::GenerateAssetIdV4();
    const auto textureId = duct::core::GenerateAssetIdV4();
    const auto materialId = duct::core::GenerateAssetIdV4();

    auto mesh = MakeTriangleMesh();
    auto texture = MakeTexture();
    auto material = MakeMaterial(textureId);
    const duct::math::float4 expectedBaseColor = material.GetBaseColorFactor();
    WriteResourceFiles(tempDir, mesh, texture, material);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/asset_to_frame";
    mountDesc.physicalRoot = tempDir.Path();
    EXPECT_TRUE(vfs.Mount(mountDesc).IsOk());

    duct::resource::AssetRegistry assets;
    duct::resource::Registry resources(vfs);
    auto manifest = MakeManifest(meshId, textureId, materialId);

    auto validateResult = duct::resource::ValidateAssetManifest(manifest);
    EXPECT_TRUE(validateResult.IsOk());
    auto mountResult = duct::resource::MountAssetManifest(
        manifest, assets, duct::resource::ManifestMountDesc{.virtualRoot = "/asset_to_frame"});
    ASSERT_TRUE(mountResult.IsOk());
    auto mountInfo = std::move(mountResult).Unwrap();
    EXPECT_TRUE(mountInfo.registeredCount == 3);
    EXPECT_TRUE(mountInfo.rootMeshAssetId == meshId);

    auto planResult = duct::resource::BuildLoadPlan(mountInfo);
    ASSERT_TRUE(planResult.IsOk());
    auto plan = std::move(planResult).Unwrap();
    EXPECT_TRUE(plan.nodes.size() == 3);
    EXPECT_TRUE(plan.batches.size() >= 2);
    EXPECT_TRUE(FindBatchIndex(plan, FindNodeIndex(plan, textureId)) <
                FindBatchIndex(plan, FindNodeIndex(plan, materialId)));

    auto loaded = LoadInPlanOrder(resources, assets, plan);

    auto loadedMaterial = resources.Get<MaterialResource>(loaded.material);
    ASSERT_TRUE(loadedMaterial.IsOk());
    const auto& loadedMaterialResource = loadedMaterial.Unwrap().get();
    EXPECT_TRUE(loadedMaterialResource.GetBaseColorMap().assetId == textureId);

    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms computeTransforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::scene_renderer::RenderCameraSystem renderCameraSystem(world);

    auto meshEntity = sceneWorld.CreateEntity().Unwrap();
    world.GetComponent<duct::scene::Transform>(meshEntity).Unwrap().get().position =
        duct::math::float3{0.0f, 0.0f, 0.0f};
    auto& meshRenderer = world.AddComponent<duct::scene::MeshRenderer>(meshEntity).Unwrap().get();
    meshRenderer.meshRef.assetId = meshId;
    meshRenderer.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    meshRenderer.materials.back().assetId = materialId;
    meshRenderer.visible = true;

    auto cameraEntity = sceneWorld.CreateEntity().Unwrap();
    auto& cameraTransform = world.GetComponent<duct::scene::Transform>(cameraEntity).Unwrap().get();
    cameraTransform.position = duct::math::float3{0.0f, 0.0f, 5.0f};
    cameraTransform.rotation = duct::math::TryLookRotation(duct::math::float3{0.0f, 0.0f, -1.0f},
                                                           duct::math::float3{0.0f, 1.0f, 0.0f})
                                   .Unwrap();
    auto& camera = world.AddComponent<duct::camera::CameraComponent>(cameraEntity).Unwrap().get();
    camera.active = true;
    camera.projection = duct::camera::ProjectionType::Perspective;
    camera.fovY = duct::math::kPi / 4.0f;
    camera.nearPlane = 0.1f;
    camera.farPlane = 1000.0f;

    world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{16.0f / 9.0f});
    computeTransforms.OnUpdate();
    cameraSystem.OnUpdate();
    auto cameraView = world.GetSingleton<duct::scene::CameraView>();
    ASSERT_TRUE(cameraView.IsOk());
    EXPECT_TRUE(cameraView.Unwrap().get().hasActiveCamera);
    EXPECT_TRUE(AllFinite(cameraView.Unwrap().get().viewProjectionMatrix));
    renderCameraSystem.OnUpdate();

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets);

    auto renderResult = renderer.OnUpdate(duct::tests::rendering::ViewFromWorld(world),
                                          duct::tests::rendering::EmptyCulling());
    EXPECT_TRUE(renderResult.IsOk());
    const auto& renderItems = renderer.GetRenderItemBatch().GetItems();
    EXPECT_TRUE(renderItems.size() == 1);
    auto loadedMesh = resources.Get<MeshResource>(loaded.mesh);
    ASSERT_TRUE(loadedMesh.IsOk());
    EXPECT_TRUE(renderItems[0].indexCount == loadedMesh.Unwrap().get().GetIndexCount());
    EXPECT_TRUE(renderItems[0].materialAssetId == materialId);
    EXPECT_TRUE(renderItems[0].resolvedMaterial == loaded.material);
    EXPECT_TRUE((loadedMaterialResource.GetBaseColorFactor() == expectedBaseColor));

    camera.active = false;
    computeTransforms.OnUpdate();
    cameraSystem.OnUpdate();
    auto inactiveView = world.GetSingleton<duct::scene::CameraView>();
    ASSERT_TRUE(inactiveView.IsOk());
    EXPECT_TRUE(!inactiveView.Unwrap().get().hasActiveCamera);
    renderCameraSystem.OnUpdate();
    auto noCameraRenderResult = renderer.OnUpdate(duct::tests::rendering::ViewFromWorld(world),
                                                  duct::tests::rendering::EmptyCulling());
    EXPECT_TRUE(noCameraRenderResult.IsOk());
    EXPECT_TRUE(renderer.GetRenderItemBatch().GetItems().empty());

    auto remountResult = duct::resource::MountAssetManifest(
        manifest, assets, duct::resource::ManifestMountDesc{.virtualRoot = "/asset_to_frame"});
    ASSERT_TRUE(remountResult.IsOk());
    auto remountInfo = std::move(remountResult).Unwrap();
    EXPECT_TRUE(remountInfo.registeredCount == 0);
    EXPECT_TRUE(remountInfo.alreadyPresentCount == 3);

    auto secondMesh = duct::resource::LoadResourceNow<MeshResource>(
        resources, assets, duct::resource::LoadRequest::For<MeshResource>(meshId));
    ASSERT_TRUE(secondMesh.IsOk());
    EXPECT_TRUE(secondMesh.Unwrap() == loaded.mesh);
    auto meshAfterSecondLoad = resources.Get<MeshResource>(loaded.mesh);
    ASSERT_TRUE(meshAfterSecondLoad.IsOk());
    EXPECT_TRUE(meshAfterSecondLoad.Unwrap().get().GetIndexCount() == mesh.GetIndexCount());
}

} // namespace

TEST(AssetToFrameIntegration, CpuPipelineE2E) {
    TestAssetToFrameCpuE2E();
}
