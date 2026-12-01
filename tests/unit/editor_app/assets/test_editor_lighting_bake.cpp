#include "editor-app/app/product/editor_lighting_bake_inputs.h"
#include "editor-app/app/product/editor_lightmap_bake.h"
#include "editor-app/app/product/editor_lightmap_scene.h"

#include "editor-app/app/product/composition/editor_command_menus.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/product/editor_lighting_bake_timing.h"
#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "editor-app/app/render/editor_lighting_bake_trace.h"
#include "editor-app/app/workbench/command/editor_command_router.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/document/editor_scene_document_controller.h"
#include "editor_box_resource_test_support.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/log/log.h"
#include "engine/core/log/recent_log.h"
#include "engine/core/math/packing.h"
#include "engine/core/profiler/profiler.h"
#include "engine/ecs/world.h"
#include "engine/platform/timer.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/render_assets/environment/cube_radiance.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/scene_renderer/render_reflection_probes.h"
#include "engine/rendering/scene_renderer/scene_lightmap_mount.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/ui/editor_documents/set_transform_command.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "tests/shared/irradiance_volume_fixture.h"
#include "tests/shared/rendering/mock_rhi_device.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_importer/mesh_import.h"
#include "tools/texture_codec/texture_codec.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <fstream>
#include <memory>
#include <ranges>
#include <type_traits>

namespace duct::editor {
namespace {

static_assert(!std::is_move_constructible_v<DomainSession>);
static_assert(!std::is_move_assignable_v<DomainSession>);

auto RasterReceiver(const PackedLightmapScene& packed, std::size_t index = 0)
    -> Result<LightmapRasterBlock> {
    const auto size = packed.receivers[index].size;
    return packed.rasters[index].Rasterize({0, 0, size, size}, std::atomic_bool{false});
}

class LightmapScenePacking : public ::testing::Test {
  protected:
    io::VFS vfs;
    resource::Registry resources{vfs};
    resource::AssetRegistry assets;
    ecs::World world;
    scene::World scene{world};
    std::optional<tests::TempDir> directory;
    static constexpr core::AssetId kMesh{0x6610, 1};
    static constexpr core::ArtifactId kArtifact{0x6610, 2};

    auto Install(resource::MeshResource mesh) -> Result<void> {
        DUCT_TRY(scene.InitializeSnapshotCodecs());
        DUCT_TRY_ASSIGN(auto dir, tests::TempDir::Create("packed_lightmap_scene"));
        directory.emplace(std::move(dir));
        DUCT_TRY(vfs.Mount({.virtualRoot = "/bake", .physicalRoot = directory->Path()}));
        DUCT_TRY_ASSIGN(const auto bytes, resource::WriteMeshToBytes(mesh));
        DUCT_TRY(io::WriteBinaryFileAtomic(directory->Subpath("receiver.ductmesh"), bytes));
        return assets.RegisterAsset(kMesh, "/bake/receiver.ductmesh",
                                    resource::Traits<resource::MeshResource>::GetTypeHash(),
                                    kArtifact);
    }

    auto Receiver(std::uint64_t id, math::float3 position, float scale = 1.F) -> Result<void> {
        DUCT_TRY_ASSIGN(const auto entity, scene.CreateEntityWithId({0x6610, id}));
        DUCT_TRY(
            scene.SetTransform(entity, {.position = position, .scale = {scale, scale, scale}}));
        scene::MeshRenderer renderer;
        renderer.meshRef.assetId = kMesh;
        renderer.mobility = scene::MeshMobility::Static;
        auto added = world.AddComponent<scene::MeshRenderer>(entity, std::move(renderer));
        if (added.IsErr())
            return Result<void>::Err(std::move(added).TakeError());
        return Result<void>::Ok();
    }

    auto InstallUvPair(std::optional<float> secondChartX) -> Result<void> {
        std::vector<resource::StaticMeshVertex> vertices;
        for (const float x : {0.F, 1.F}) {
            for (const auto p :
                 {math::float2{0, 0}, math::float2{.25F, 0}, math::float2{0, .25F}}) {
                const auto uv = x == 0         ? p
                                : secondChartX ? p + math::float2{*secondChartX, 0}
                                               : math::float2{};
                vertices.push_back(
                    {.position = {x + p.x, p.y, 0}, .normal = {0, 0, 1}, .texCoord1 = uv});
            }
        }
        DUCT_TRY(Install(resource::MeshResource{
            std::move(vertices),
            {0, 1, 2, 3, 4, 5},
            std::vector<resource::MeshResource::SubMesh>{{0, 3, 0}, {3, 3, 0}}}));
        DUCT_TRY(Receiver(1, {}));
        return scene.SetName(*scene.FindBySceneId({0x6610, 1}), "Two charts");
    }
};

TEST_F(LightmapScenePacking, RejectsMissingUvInOneSubmeshEvenWhenAnotherSubmeshHasUv) {
    const auto installed = InstallUvPair(std::nullopt);
    ASSERT_TRUE(installed.IsOk()) << FormatError(installed.GetError());
    const auto packed = PrepareLightmapBakeScene(scene, assets, resources);
    ASSERT_TRUE(packed.IsErr()) << "Opaque triangle without UV1 was dropped from bake geometry";
    EXPECT_EQ(packed.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(packed.GetError().Message().find("Two charts"), std::string::npos);
    EXPECT_NE(packed.GetError().Message().find("submesh 1"), std::string::npos);
}

TEST_F(LightmapScenePacking, MaskIsRayGeometryOnlyAndSharesLinearAlphaByContent) {
    using namespace resource;
    std::vector<StaticMeshVertex> vertices;
    for (int part = 0; part < 3; ++part) {
        const auto x = static_cast<float>(part);
        vertices.push_back({.position = {x, 0, 0}, .normal = {0, 0, 1}});
        vertices.push_back({.position = {x + 1, 0, 0}, .normal = {0, 0, 1}, .texCoord1 = {1, 0}});
        vertices.push_back({.position = {x, 1, 0}, .normal = {0, 0, 1}, .texCoord1 = {0, 1}});
    }
    ASSERT_TRUE(Install(MeshResource{std::move(vertices),
                                     {0, 1, 2, 3, 4, 5, 6, 7, 8},
                                     {{0, 3, 0}, {3, 3, 1}, {6, 3, 2}}})
                    .IsOk());
    const core::AssetId mask1{0x7221, 1}, mask2{0x7221, 2}, blend{0x7221, 3};
    const core::AssetId texture1{0x7222, 1}, texture2{0x7222, 2};
    const auto publish = [&]<typename T>(core::AssetId id, const char* path, T value) {
        EXPECT_TRUE(assets.RegisterAsset(id, path, Traits<T>::GetTypeHash()).IsOk());
        EXPECT_TRUE(resources.RegisterLoaded(path, std::move(value)).IsOk());
    };
    const auto assignment = [&](std::uint64_t entity, core::AssetId mask) {
        world.TryGetComponent<scene::MeshRenderer>(*scene.FindBySceneId({0x6610, entity}))
            ->materials = {{.assetId = mask}, {}, {.assetId = blend}};
    };
    const auto maskMaterial = [](core::AssetId texture, float cutoff) {
        MaterialTextureSlots slots;
        slots.baseColorMap.texture.assetId = texture;
        slots.baseColorMap.sampling = {
            .sampler = {.wrapU = TextureWrap::Mirror,
                        .wrapV = TextureWrap::Clamp,
                        .minFilter = TextureMinFilter::Nearest},
            .transform = {.offset = {.1F, .3F}, .rotation = .5F, .scale = {2, 3}},
            .texCoord = 1};
        return MaterialResource({1, 1, 1, .75F}, 0, .5F, 1, {}, slots, MaterialAlphaMode::Mask,
                                cutoff, true);
    };
    publish(mask1, "/bake/mask1", maskMaterial(texture1, .5F));
    publish(mask2, "/bake/mask2", maskMaterial(texture2, .5F));
    publish(blend, "/bake/blend",
            MaterialResource({1, 1, 1, 1}, 0, .5F, 1, {}, {}, MaterialAlphaMode::Blend));
    publish(texture1, "/bake/srgb",
            TextureResource{2,
                            1,
                            TextureFormat::R8G8B8A8_SRGB,
                            {std::byte{1}, {}, {}, std::byte{128}, {}, {}, {}, std::byte{64}}});
    ASSERT_TRUE(Receiver(1, {}).IsOk());
    ASSERT_TRUE(Receiver(2, {5, 0, 0}, -1).IsOk());
    assignment(1, mask1);
    assignment(2, mask2);
    const auto missing = FreezeRayBakeScene(scene, assets, resources);
    ASSERT_TRUE(missing.IsErr()) << "Referenced but missing alpha must not become Opaque";
    publish(texture2, "/bake/linear",
            TextureResource{2,
                            1,
                            TextureFormat::R8G8B8A8_UNorm,
                            {std::byte{9}, {}, {}, std::byte{128}, {}, {}, {}, std::byte{64}}});
    const auto frozen = FreezeRayBakeScene(scene, assets, resources);
    ASSERT_TRUE(frozen.IsOk()) << FormatError(frozen.GetError());
    using render_runtime::RayBakeBackend;
    const auto sw =
        PackLightmapBakeScene(frozen.Unwrap(), std::atomic_bool{false}, RayBakeBackend::Software);
    const auto hw =
        PackLightmapBakeScene(frozen.Unwrap(), std::atomic_bool{false}, RayBakeBackend::Hardware);
    ASSERT_TRUE(sw.IsOk()) << FormatError(sw.GetError());
    ASSERT_TRUE(hw.IsOk()) << FormatError(hw.GetError());
    for (const auto* product : {&sw.Unwrap(), &hw.Unwrap()}) {
        const auto& ray = product->ray;
        EXPECT_EQ(product->receivers.size(), 2U);
        EXPECT_EQ(ray.maskMaterials, 2U);
        EXPECT_EQ(ray.maskTriangles, 2U);
        EXPECT_EQ(ray.alphaSourcePlanes, 2U);
        EXPECT_EQ(ray.alphaUniquePlanes, 1U);
        EXPECT_EQ(ray.maskAlpha, std::vector<std::uint32_t>{0x4080U});
    }
    EXPECT_EQ(sw.Unwrap().ray.header.geometry[3], 4U);
    EXPECT_EQ(sw.Unwrap().ray.maskAuxBytes, 2U * 3U * 16U + 2U * 3U * 16U);
    EXPECT_EQ(hw.Unwrap().ray.maskAuxBytes, 2U * 3U * 16U + 3U * 16U);
    EXPECT_EQ(hw.Unwrap().ray.hardware.size(), 2U);
    for (const auto& instance : hw.Unwrap().ray.hardware)
        EXPECT_EQ(instance.ranges.size(), 2U);

    const auto revisionWithCutoff = [&](float cutoff) {
        Registry materialVersions{vfs};
        EXPECT_TRUE(
            materialVersions.RegisterLoaded("/bake/mask1", maskMaterial(texture1, cutoff)).IsOk());
        return scene_renderer::ComputeSceneLightmapInputRevision(scene, assets, materialVersions);
    };
    const auto original = revisionWithCutoff(.5F);
    EXPECT_NE(revisionWithCutoff(.25F), original);
    EXPECT_EQ(revisionWithCutoff(.5F), original);
    ASSERT_TRUE(assets.Unregister(texture1).IsOk());
    ASSERT_TRUE(assets
                    .RegisterAsset(texture1, "/bake/srgb", Traits<TextureResource>::GetTypeHash(),
                                   {0x7222, 10})
                    .IsOk());
    EXPECT_NE(revisionWithCutoff(.5F), original);

    const core::AssetId unreadable{0x7222, 3}, badMaterial{0x7221, 4};
    publish(unreadable, "/bake/uninitialized-alpha", TextureResource{});
    publish(badMaterial, "/bake/invalid-mask", maskMaterial(unreadable, .5F));
    assignment(1, badMaterial);
    const auto badInput = FreezeRayBakeScene(scene, assets, resources);
    ASSERT_TRUE(badInput.IsOk()) << FormatError(badInput.GetError());
    const auto decode = PackRayBakeScene(badInput.Unwrap(), std::atomic_bool{false});
    ASSERT_TRUE(decode.IsErr());
    EXPECT_NE(decode.GetError().Message().find("Invalid ray bake MASK texture"), std::string::npos);
}

TEST_F(LightmapScenePacking, UvlessGeometryRemainsInTheSharedRayScene) {
    const auto installed = InstallUvPair(std::nullopt);
    ASSERT_TRUE(installed.IsOk()) << FormatError(installed.GetError());
    const auto frozen = FreezeRayBakeScene(scene, assets, resources);
    ASSERT_TRUE(frozen.IsOk()) << FormatError(frozen.GetError());
    ASSERT_EQ(frozen.Unwrap().instances.size(), 1U);
    EXPECT_EQ(frozen.Unwrap().instances[0].instanceKey, (core::SceneEntityId{0x6610, 1}));
    EXPECT_EQ(frozen.Unwrap().instances[0].geometryKey, kArtifact);
    const auto ray = PackRayBakeScene(frozen.Unwrap(), std::atomic_bool{false});
    ASSERT_TRUE(ray.IsOk()) << FormatError(ray.GetError());
    EXPECT_EQ(sizeof(GpuBakeTriangle), 64U);
    EXPECT_EQ(ray.Unwrap().header.geometry[3], 2U);
}

TEST_F(LightmapScenePacking, MovableProbeGeometryDoesNotMoveStaticOriginOrChangeLightmapRoots) {
    ASSERT_TRUE(InstallUvPair(.5F).IsOk());
    ASSERT_TRUE(Receiver(2, {-650, 0, 0}).IsOk());
    const auto movable = scene.FindBySceneId({0x6610, 2}).value();
    world.TryGetComponent<scene::MeshRenderer>(movable)->mobility = scene::MeshMobility::Movable;
    const auto staticBake = PrepareLightmapBakeScene(scene, assets, resources);
    ASSERT_TRUE(staticBake.IsOk()) << FormatError(staticBake.GetError());

    // The caller owns the frozen world. Give the movable instance a different position and a
    // lower stable ID to check that the static primitive order still leads the shared pack.
    ASSERT_TRUE(Receiver(0, {700, 0, 0}).IsOk());
    world.TryGetComponent<scene::MeshRenderer>(scene.FindBySceneId({0x6610, 0}).value())->mobility =
        scene::MeshMobility::Movable;
    ecs::World frozenWorld;
    scene::World frozen(frozenWorld);
    ASSERT_TRUE(scene.CloneTo(frozen).IsOk());
    scene::ComputeWorldTransforms(frozenWorld).OnUpdate();
    using namespace render_runtime;
    auto shared = CollectRayBakeScene(frozen, assets, resources, kRayBakeProbe);
    ASSERT_TRUE(shared.IsOk()) << FormatError(shared.GetError());
    ASSERT_EQ(shared.Unwrap().instances.size(), 3U);
    EXPECT_EQ(shared.Unwrap().instances[0].instanceKey, (core::SceneEntityId{0x6610, 1}));

    const auto both = PackLightmapBakeScene(shared.Unwrap(), std::atomic_bool{false});
    ASSERT_TRUE(both.IsOk()) << FormatError(both.GetError());
    ASSERT_EQ(both.Unwrap().receivers.size(), 1U);
    EXPECT_EQ(both.Unwrap().ray.worldOrigin, staticBake.Unwrap().ray.worldOrigin);
    const auto currentWork = RasterReceiver(both.Unwrap());
    const auto staticWork = RasterReceiver(staticBake.Unwrap());
    ASSERT_TRUE(currentWork.IsOk()) << FormatError(currentWork.GetError());
    ASSERT_TRUE(staticWork.IsOk()) << FormatError(staticWork.GetError());
    EXPECT_TRUE(std::ranges::equal(std::as_bytes(std::span{currentWork.Unwrap().texels}),
                                   std::as_bytes(std::span{staticWork.Unwrap().texels})));
    const auto& ray = both.Unwrap().ray;
    const auto triOffset = ray.header.geometry[2], n = ray.header.geometry[3];
    ASSERT_EQ(n, 6U);
    std::array<unsigned, 4> masks{};
    for (std::uint32_t t = 0; t < n; ++t) {
        const auto word = triOffset + t * DUCT_RAY_BAKE_TRIANGLE_WORDS;
        ASSERT_LT(ray.scene[word + 2][3], masks.size());
        ++masks[ray.scene[word + 2][3]];
        EXPECT_EQ(ray.scene[word + 1][3] < 2U, ray.scene[word + 2][3] == 3U);
    }
    EXPECT_EQ(masks, (std::array<unsigned, 4>{0, 0, 4, 2}));

    const auto hardware =
        PackRayBakeScene(shared.Unwrap(), std::atomic_bool{false}, RayBakeBackend::Hardware);
    ASSERT_TRUE(hardware.IsOk()) << FormatError(hardware.GetError());
    ASSERT_EQ(hardware.Unwrap().hardware.size(), 3U);
    EXPECT_EQ(hardware.Unwrap().hardware[0].participation, kRayBakeLightmap | kRayBakeProbe);
    EXPECT_EQ(hardware.Unwrap().hardware[1].participation, kRayBakeProbe);
    EXPECT_EQ(hardware.Unwrap().hardware[0].ranges, hardware.Unwrap().hardware[1].ranges);
}

TEST_F(LightmapScenePacking, HardwareGeometrySharesObjectFacesWithoutChangingReceivers) {
    ASSERT_TRUE(InstallUvPair(.5F).IsOk());
    ASSERT_TRUE(Receiver(2, {3.F, 0, .45F}).IsOk());
    const auto entity = *scene.FindBySceneId({0x6610, 2});
    ASSERT_TRUE(
        scene.SetTransform(entity, {.position = {3.F, 0, .45F}, .scale = {-2.F, 3.F, 1.F}}).IsOk());
    const auto frozen = FreezeRayBakeScene(scene, assets, resources);
    ASSERT_TRUE(frozen.IsOk()) << FormatError(frozen.GetError());
    const std::atomic_bool cancel{false};
    const auto sw = PackLightmapBakeScene(frozen.Unwrap(), cancel, RayBakeBackend::Software);
    const auto hw = PackLightmapBakeScene(frozen.Unwrap(), cancel, RayBakeBackend::Hardware);
    ASSERT_TRUE(sw.IsOk()) << FormatError(sw.GetError());
    ASSERT_TRUE(hw.IsOk()) << FormatError(hw.GetError());
    const auto& a = hw.Unwrap();
    const auto& b = sw.Unwrap();
    EXPECT_DOUBLE_EQ(a.ray.bvhMs, 0.0);
    EXPECT_EQ(a.ray.worldOrigin, b.ray.worldOrigin);
    ASSERT_EQ(a.receivers.size(), b.receivers.size());
    for (std::size_t i = 0; i < a.receivers.size(); ++i) {
        const auto aa = RasterReceiver(a, i);
        const auto bb = RasterReceiver(b, i);
        ASSERT_TRUE(aa.IsOk()) << FormatError(aa.GetError());
        ASSERT_TRUE(bb.IsOk()) << FormatError(bb.GetError());
        EXPECT_TRUE(std::ranges::equal(std::as_bytes(std::span{aa.Unwrap().texels}),
                                       std::as_bytes(std::span{bb.Unwrap().texels})));
    }
    ASSERT_EQ(a.ray.hardware.size(), 2U);
    EXPECT_EQ(a.ray.header.geometry[2], 0U);
    EXPECT_EQ(a.ray.header.geometry[3], 0U);
    const auto base = a.ray.header.geometry[0];
    const auto& words = a.ray.scene;
    EXPECT_EQ(words[base][3], 0U);
    EXPECT_EQ(words[base + 3][3], 2U);
    EXPECT_EQ(words[base + 5][3], 1U);
    const auto first = words[base + 1][3], second = words[base + 4][3];
    ASSERT_NE(first, second);
    EXPECT_EQ(words[first][0], words[second][0]);
    EXPECT_EQ(words[first + 1][0], words[second + 1][0]);
}

TEST_F(LightmapScenePacking, EmptyGeometryRetainsAValidSkyWithoutReceivers) {
    ASSERT_TRUE(scene.InitializeSnapshotCodecs().IsOk());
    const auto entity = scene.CreateEntity().Unwrap();
    ASSERT_TRUE(world
                    .AddComponent<scene::EnvironmentComponent>(
                        entity, scene::EnvironmentComponent{.skyMode = scene::SkyMode::Physical})
                    .IsOk());
    const auto frozen = FreezeRayBakeScene(scene, assets, resources);
    ASSERT_TRUE(frozen.IsOk()) << FormatError(frozen.GetError());
    const auto ray = PackRayBakeScene(frozen.Unwrap(), std::atomic_bool{false});
    ASSERT_TRUE(ray.IsOk()) << FormatError(ray.GetError());
    EXPECT_EQ(ray.Unwrap().header.geometry[1], 0U);
    EXPECT_EQ(ray.Unwrap().header.geometry[3], 0U);
    const auto sky = std::span{ray.Unwrap().scene}.subspan(ray.Unwrap().header.lightsAndSky[2]);
    EXPECT_TRUE(std::ranges::any_of(sky, [](const auto& word) {
        return (word[0] | (word[1] & 0xffffU) | word[2] | (word[3] & 0xffffU)) != 0;
    }));
    const auto lightmap = PackLightmapBakeScene(frozen.Unwrap(), std::atomic_bool{false});
    ASSERT_TRUE(lightmap.IsErr());
    EXPECT_EQ(lightmap.GetError().Message(), "No visible static opaque UV1 receivers");
}

TEST_F(LightmapScenePacking, MirroringKeepsTheAuthoredFrontFaceAfterBvhReordering) {
    std::vector<resource::StaticMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    for (std::uint32_t primitive = 0; primitive < 16; ++primitive) {
        const auto x = float(primitive * 2);
        vertices.insert(vertices.end(), {{{x, 0, 0}}, {{x + 1, 0, 0}}, {{x, 1, 0}}});
        indices.insert(indices.end(), {3 * primitive, 3 * primitive + 1, 3 * primitive + 2});
    }
    auto installed = Install(resource::MeshResource{std::move(vertices), std::move(indices)});
    ASSERT_TRUE(installed.IsOk()) << FormatError(installed.GetError());
    ASSERT_TRUE(Receiver(1, {}).IsOk());
    const auto entity = *scene.FindBySceneId({0x6610, 1});
    ASSERT_TRUE(scene.SetTransform(entity, {.scale = {-1.F, 1.F, 1.F}}).IsOk());
    const auto frozen = FreezeRayBakeScene(scene, assets, resources);
    ASSERT_TRUE(frozen.IsOk()) << FormatError(frozen.GetError());
    const auto ray = PackRayBakeScene(frozen.Unwrap(), std::atomic_bool{false});
    ASSERT_TRUE(ray.IsOk()) << FormatError(ray.GetError());
    const auto& packed = ray.Unwrap();
    ASSERT_EQ(packed.header.geometry[3], 16U);
    ASSERT_GT(packed.header.geometry[1], 1U);
    std::array<std::uint32_t, 16> ids{};
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto start = packed.header.geometry[2] + DUCT_RAY_BAKE_TRIANGLE_WORDS * i;
        const auto p = [&](std::size_t vertex) {
            const auto& v = packed.scene[start + vertex];
            return math::float3{std::bit_cast<float>(v[0]), std::bit_cast<float>(v[1]),
                                std::bit_cast<float>(v[2])};
        };
        const auto id = packed.scene[start + 1][3];
        ids[i] = id;
        EXPECT_FLOAT_EQ(p(0).x + static_cast<float>(packed.worldOrigin.x), -2.F * float(id));
        EXPECT_FLOAT_EQ(math::Cross(p(1) - p(0), p(2) - p(0)).z, 1.F);
        EXPECT_FLOAT_EQ(std::bit_cast<float>(packed.scene[start + 3][2]), 1.F);
        EXPECT_EQ(packed.scene[start + 2][3], render_runtime::kRayBakeLightmap);
        EXPECT_EQ(packed.scene[start + 3][3], render_runtime::kRayBakeNoAux);
    }
    EXPECT_FALSE(std::ranges::is_sorted(ids));
    std::ranges::sort(ids);
    for (std::uint32_t i = 0; i < ids.size(); ++i)
        EXPECT_EQ(ids[i], i);
}

TEST_F(LightmapScenePacking, CancelledSharedGeometryDoesNotPublishAPartialScene) {
    const auto installed = InstallUvPair(.5F);
    ASSERT_TRUE(installed.IsOk()) << FormatError(installed.GetError());
    const auto before = resources.GetHeldRefCountTotal();
    {
        const auto frozen = FreezeRayBakeScene(scene, assets, resources);
        ASSERT_TRUE(frozen.IsOk()) << FormatError(frozen.GetError());
        const auto cancelled = PackRayBakeScene(frozen.Unwrap(), std::atomic_bool{true});
        ASSERT_TRUE(cancelled.IsErr());
        EXPECT_EQ(cancelled.GetError().Code(), ErrorCode::OperationCancelled);
        EXPECT_TRUE(PackRayBakeScene(frozen.Unwrap(), std::atomic_bool{false}).IsOk());
    }
    EXPECT_EQ(resources.GetHeldRefCountTotal(), before);
}

TEST_F(LightmapScenePacking, RejectsActualTexelOverlapBetweenCharts) {
    const auto installed = InstallUvPair(.125F);
    ASSERT_TRUE(installed.IsOk()) << FormatError(installed.GetError());
    const auto packed = PrepareLightmapBakeScene(scene, assets, resources);
    ASSERT_TRUE(packed.IsOk()) << FormatError(packed.GetError());
    const auto work = RasterReceiver(packed.Unwrap());
    ASSERT_TRUE(work.IsErr()) << "Two charts actually covered the same texel";
    EXPECT_EQ(work.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(work.GetError().Message().find("Two charts"), std::string::npos);
    EXPECT_NE(work.GetError().Message().find("charts 0 and 1"), std::string::npos);
}

TEST_F(LightmapScenePacking, GuardOverlapWarnsWithoutRejectingDisjointChartTexels) {
    const auto installed = InstallUvPair(.35F);
    ASSERT_TRUE(installed.IsOk()) << FormatError(installed.GetError());
    const auto packed = PrepareLightmapBakeScene(scene, assets, resources);
    ASSERT_TRUE(packed.IsOk()) << FormatError(packed.GetError());
    EXPECT_EQ(packed.Unwrap().ray.header.geometry[3], 2U);
    const auto work = RasterReceiver(packed.Unwrap());
    ASSERT_TRUE(work.IsOk()) << FormatError(work.GetError());
    EXPECT_TRUE(work.Unwrap().guardOverlap);
}

TEST_F(LightmapScenePacking, ImportedSharedEdgeMaterialPrimitivesReceiveDisjointBakeUvs) {
    auto source = tests::TempDir::Create("lightmap_gltf");
    ASSERT_TRUE(source.IsOk()) << FormatError(source.GetError());
    const std::array<float, 12> positions{0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 0};
    const std::array<std::uint16_t, 6> indices{0, 1, 2, 2, 1, 3};
    {
        std::ofstream bin(source.Unwrap().Subpath("surface.bin"), std::ios::binary);
        bin.write(reinterpret_cast<const char*>(positions.data()), sizeof(positions));
        bin.write(reinterpret_cast<const char*>(indices.data()), sizeof(indices));
        ASSERT_TRUE(bin.good());
        std::ofstream gltf(source.Unwrap().Subpath("surface.gltf"));
        gltf << R"({
            "asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
            "meshes":[{"primitives":[
              {"attributes":{"POSITION":0},"indices":1,"material":0},
              {"attributes":{"POSITION":0},"indices":2,"material":1}]}],
            "materials":[{"name":"Plaster"},{"name":"Tile"}],
            "buffers":[{"uri":"surface.bin","byteLength":60}],
            "bufferViews":[{"buffer":0,"byteLength":48},{"buffer":0,"byteOffset":48,"byteLength":6},
                           {"buffer":0,"byteOffset":54,"byteLength":6}],
            "accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3"},
                         {"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"},
                         {"bufferView":2,"componentType":5123,"count":3,"type":"SCALAR"}]})";
        ASSERT_TRUE(gltf.good());
    }
    auto imported = asset_importer::ImportMesh(source.Unwrap().Subpath("surface.gltf"));
    ASSERT_TRUE(imported.IsOk()) << FormatError(imported.GetError());
    auto& mesh = imported.Unwrap().mesh;
    ASSERT_EQ(mesh.GetSubMeshes().size(), 2U);
    std::array<std::array<math::float2, 3>, 2> uv{};
    for (std::uint32_t slot = 0; slot < uv.size(); ++slot) {
        const auto& submesh = mesh.GetSubMeshes()[slot];
        EXPECT_EQ(submesh.materialSlot, slot);
        ASSERT_EQ(submesh.indexCount, 3U);
        for (std::size_t i = 0; i < 3; ++i) {
            uv[slot][i] = mesh.GetVertices()[mesh.GetIndices()[submesh.indexOffset + i]].texCoord1;
            EXPECT_GE(uv[slot][i].x, 0.F);
            EXPECT_GE(uv[slot][i].y, 0.F);
            EXPECT_LE(uv[slot][i].x, 1.F);
            EXPECT_LE(uv[slot][i].y, 1.F);
        }
        const auto a = uv[slot][1] - uv[slot][0], b = uv[slot][2] - uv[slot][0];
        EXPECT_GT(std::abs(a.x * b.y - a.y * b.x), 0.F);
    }
    // Disjoint triangle interiors have a separating axis normal to an edge of either triangle.
    float separation = 0.F;
    for (const auto& triangle : uv) {
        for (std::size_t i = 0; i < triangle.size(); ++i) {
            const auto edge = triangle[(i + 1) % 3] - triangle[i];
            const auto project = [&](math::float2 p) { return edge.y * p.x - edge.x * p.y; };
            const auto a = std::ranges::minmax(uv[0] | std::views::transform(project));
            const auto b = std::ranges::minmax(uv[1] | std::views::transform(project));
            separation = std::max({separation, a.min - b.max, b.min - a.max});
        }
    }
    EXPECT_GT(separation, 0.F);
    const auto installed = Install(std::move(mesh));
    ASSERT_TRUE(installed.IsOk()) << FormatError(installed.GetError());
    ASSERT_TRUE(Receiver(1, {}).IsOk());
    // Imported charts are disjoint in UV; request a density that also separates their texels.
    // Production no longer rounds author density up to a power-of-two receiver size.
    ASSERT_TRUE(scene.SetLightmapBakeSettings({64.F, 2048}).IsOk());
    const auto packed = PrepareLightmapBakeScene(scene, assets, resources);
    ASSERT_TRUE(packed.IsOk()) << FormatError(packed.GetError());
    EXPECT_EQ(packed.Unwrap().ray.header.geometry[3], 2U);
    const auto work = RasterReceiver(packed.Unwrap());
    ASSERT_TRUE(work.IsOk()) << FormatError(work.GetError());
    EXPECT_GT(work.Unwrap().covered, 0U);
}

TEST_F(LightmapScenePacking, MissingUvNamesTheReceiver) {
    std::vector<resource::StaticMeshVertex> vertices{
        {.position = {0, 0, 0}, .normal = {0, 0, 1}},
        {.position = {1, 0, 0}, .normal = {0, 0, 1}},
        {.position = {0, 1, 0}, .normal = {0, 0, 1}},
    };
    ASSERT_TRUE(Install(resource::MeshResource{std::move(vertices), {0, 1, 2}}).IsOk());
    ASSERT_TRUE(Receiver(1, {}).IsOk());
    const core::SceneEntityId id{0x6610, 1};
    auto result = PrepareLightmapBakeScene(scene, assets, resources);
    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find(core::FormatGuid(id)), std::string::npos);
    ASSERT_TRUE(scene.SetName(*scene.FindBySceneId(id), "Sponza").IsOk());
    result = PrepareLightmapBakeScene(scene, assets, resources);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Message(),
              "Lightmap receiver 'Sponza' has a nondegenerate triangle with zero UV1 area in "
              "submesh 0");
}

TEST_F(LightmapScenePacking, ThinClosedWallStaysWeldedInPackedBvh) {
    std::vector<resource::StaticMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    const auto scale = [](math::float3 v) { return math::float3{v.x * 2, v.y, v.z * .0005F}; };
    for (std::uint32_t face = 0; face < 6; ++face) {
        const auto n = render_assets::kCubeForward[face];
        const auto u = render_assets::kCubeRight[face], v = render_assets::kCubeUp[face];
        const auto base = static_cast<std::uint32_t>(vertices.size());
        const auto ox = static_cast<float>(face % 3) / 3.F + .02F;
        const auto oy = static_cast<float>(face / 3) / 2.F + .02F;
        const std::array corners{n - u - v, n + u - v, n + u + v, n - u + v};
        const std::array coords{math::float2{ox, oy}, math::float2{ox + .27F, oy},
                                math::float2{ox + .27F, oy + .43F}, math::float2{ox, oy + .43F}};
        for (std::size_t i = 0; i < corners.size(); ++i)
            vertices.push_back({.position = scale(corners[i]),
                                .normal = n,
                                .texCoord0 = coords[i],
                                .tangent = {u.x, u.y, u.z, 1},
                                .texCoord1 = coords[i]});
        indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
    const auto install = Install(resource::MeshResource{std::move(vertices), std::move(indices)});
    ASSERT_TRUE(install.IsOk()) << FormatError(install.GetError());
    ASSERT_TRUE(Receiver(1, {10000, -5000, 20000}).IsOk());
    const auto result = PrepareLightmapBakeScene(scene, assets, resources);
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto& packed = result.Unwrap();
    EXPECT_EQ(packed.ray.worldOrigin, (math::double3{10000, -5000, 20000}));
    const auto [nodeOffset, nodeCount, triangleOffset, triangleCount] = packed.ray.header.geometry;
    EXPECT_EQ(triangleCount, 12U);
    ASSERT_GT(nodeCount, 1U);
    const auto& low = packed.ray.scene[nodeOffset];
    const auto& high = packed.ray.scene[nodeOffset + 1];
    EXPECT_LT(std::bit_cast<float>(low[2]), -.0005F);
    EXPECT_GT(std::bit_cast<float>(high[2]), .0005F);
    std::uint32_t total = 0;
    const auto visit = [&](auto&& self, std::uint32_t node, std::uint32_t depth) -> void {
        ASSERT_LT(node, nodeCount);
        ASSERT_LE(depth, 48U);
        const auto a = packed.ray.scene[nodeOffset + 2 * node][3];
        const auto b = packed.ray.scene[nodeOffset + 2 * node + 1][3];
        if ((b & 0x80000000U) != 0) {
            const auto count = b & 0x7fffffffU;
            EXPECT_LE(count, 8U);
            EXPECT_GT(count, 0U);
            EXPECT_LE(a + count, triangleCount);
            total += count;
        } else {
            ASSERT_GT(a, node);
            ASSERT_GT(b, node);
            self(self, a, depth + 1);
            self(self, b, depth + 1);
        }
    };
    visit(visit, 0, 0);
    EXPECT_EQ(total, triangleCount);
    for (std::uint32_t t = 0; t < triangleCount; ++t)
        for (std::uint32_t i = 0; i < 3; ++i) {
            const auto& point =
                packed.ray.scene[triangleOffset + DUCT_RAY_BAKE_TRIANGLE_WORDS * t + i];
            EXPECT_FLOAT_EQ(std::abs(std::bit_cast<float>(point[0])), 2.F);
            EXPECT_FLOAT_EQ(std::abs(std::bit_cast<float>(point[1])), 1.F);
            EXPECT_FLOAT_EQ(std::abs(std::bit_cast<float>(point[2])), .0005F);
        }
}

TEST_F(LightmapScenePacking, ShelfKeepsStableTilesAndRasterizesPositiveAreaOutsideCenter) {
    std::vector<resource::StaticMeshVertex> vertices;
    for (const auto uv : {math::float2{0, 0}, math::float2{.02F, 0}, math::float2{0, .02F}})
        vertices.push_back({.position = {uv.x, uv.y, 0},
                            .normal = {0, 0, 1},
                            .texCoord0 = uv,
                            .tangent = {1, 0, 0, 1},
                            .texCoord1 = uv});
    const auto install = Install(resource::MeshResource{std::move(vertices), {0, 1, 2}});
    ASSERT_TRUE(install.IsOk()) << FormatError(install.GetError());
    ASSERT_TRUE(Receiver(3, {1, 0, 0}).IsOk());
    ASSERT_TRUE(Receiver(1, {0, 0, 0}).IsOk());
    ASSERT_TRUE(Receiver(2, {0, 1, 0}, 5).IsOk());
    ASSERT_TRUE(scene.SetLightmapBakeSettings({27.F, 256}).IsOk());
    const auto result = PrepareLightmapBakeScene(scene, assets, resources);
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto& packed = result.Unwrap();
    ASSERT_EQ(packed.receivers.size(), 3U);
    EXPECT_EQ(packed.width, 256U);
    EXPECT_EQ(packed.height, 256U);
    EXPECT_EQ(packed.pageCount, 1U);
    const auto& small = packed.receivers[0];
    EXPECT_EQ(small.size, 32U);
    EXPECT_EQ(small.x, 140U);
    EXPECT_EQ(small.y, 0U);
    EXPECT_FLOAT_EQ(small.surface.uvScaleBias.x, 27.F / 256);
    EXPECT_FLOAT_EQ(small.surface.uvScaleBias.w, 2.5F / 256);
    EXPECT_EQ(packed.receivers[1].size, 140U);
    EXPECT_EQ(packed.receivers[1].x, 0U);
    EXPECT_EQ(packed.receivers[2].x, 172U);
    const auto raster = RasterReceiver(packed, 0);
    ASSERT_TRUE(raster.IsOk()) << FormatError(raster.GetError());
    const auto index = 2 * small.size + 3;
    const auto& work = raster.Unwrap().texels[index];
    EXPECT_EQ(work.sample[1], 1U);
    EXPECT_EQ(work.geometric[3], 0U);
    EXPECT_NEAR(std::bit_cast<float>(work.sample[2]), .9506173F, 1e-6F);
    EXPECT_NEAR(std::bit_cast<float>(work.sample[3]), .02469136F, 1e-6F);
    EXPECT_FLOAT_EQ(std::bit_cast<float>(work.sample[0]), 1.F / 27);
    EXPECT_EQ(raster.Unwrap().texels[index + 1].sample[1], 0U);
}

TEST(LightmapAtlasPlan, MoreThan64ReceiversAndLargeReceiverKeepDensityAndStablePageOrder) {
    auto receivers = std::vector<PackedLightmapReceiver>(67);
    for (std::uint32_t i = 0; i < receivers.size(); ++i) {
        receivers[i].entity = {1, i + 1};
        receivers[i].size = i == 66 ? 1221 : 33;
    }
    const scene::LightmapBakeSettings settings{16.F, 64};
    auto full = PlanLightmapAtlas(receivers, settings, {16384, 2048});
    ASSERT_TRUE(full.IsOk()) << FormatError(full.GetError());
    EXPECT_EQ(full.Unwrap(), 466U);
    EXPECT_EQ(receivers.back().size, 1221U);
    EXPECT_EQ(receivers.back().surface.tilesX, 20U);
    EXPECT_EQ(receivers.back().surface.pageIndex, 0U);
    EXPECT_EQ(receivers.front().surface.pageIndex, 400U);
    auto reversed = receivers;
    std::ranges::reverse(reversed);
    const auto again = PlanLightmapAtlas(reversed, settings, {16384, 2048});
    ASSERT_TRUE(again.IsOk()) << FormatError(again.GetError());
    EXPECT_EQ(again.Unwrap(), full.Unwrap());
    for (std::size_t i = 0; i < receivers.size(); ++i)
        EXPECT_EQ(receivers[i].surface.pageIndex,
                  reversed[receivers.size() - 1 - i].surface.pageIndex);
    const auto denied = PlanLightmapAtlas(reversed, settings, {16384, 799});
    ASSERT_TRUE(denied.IsErr());
    EXPECT_NE(denied.GetError().Message().find("400 pages / 800 layers"), std::string::npos);
}

TEST_F(LightmapScenePacking, PackedInputsUseLinearMaterialAndSkyWithUnculledLights) {
    using resource::TextureFormat;
    const std::vector<resource::StaticMeshVertex> vertices{
        {.position = {0, 0, 0}, .normal = {0, 0, 1}, .tangent = {1, 0, 0, 1}},
        {.position = {1, 0, 0}, .normal = {0, 0, 1}, .tangent = {1, 0, 0, 1}, .texCoord1 = {1, 0}},
        {.position = {0, 1, 0}, .normal = {0, 0, 1}, .tangent = {1, 0, 0, 1}, .texCoord1 = {0, 1}}};
    ASSERT_TRUE(Install(resource::MeshResource{vertices, {0, 1, 2}}).IsOk());
    ASSERT_TRUE(Receiver(1, {}).IsOk());
    const core::AssetId baseId{0x6611, 1}, emissionId{0x6611, 2}, materialId{0x6611, 3},
        skyId{0x6611, 4};
    const auto registerAsset = [&]<typename T>(core::AssetId id, const char* path, T value) {
        EXPECT_TRUE(assets.RegisterAsset(id, path, resource::Traits<T>::GetTypeHash()).IsOk());
        return resources.RegisterLoaded<T>(path, std::move(value));
    };
    std::vector<std::byte> rgba(4 * 4 * 4, std::byte{128});
    const std::vector<std::byte> black(4 * 4 * 4);
    auto bc = texture_codec::EncodeImage({4, 4, TextureFormat::R8G8B8A8_SRGB, black},
                                         TextureFormat::BC7_SRGB);
    auto small = texture_codec::EncodeImage(
        {2, 2, TextureFormat::R8G8B8A8_SRGB, std::span{rgba}.first(16)}, TextureFormat::BC7_SRGB);
    ASSERT_TRUE(bc.IsOk()) << FormatError(bc.GetError());
    ASSERT_TRUE(small.IsOk()) << FormatError(small.GetError());
    auto chain = std::move(bc).Unwrap();
    chain.insert(chain.end(), small.Unwrap().begin(), small.Unwrap().end());
    ASSERT_TRUE(
        registerAsset(baseId, "/bake/base",
                      resource::TextureResource{4, 4, TextureFormat::BC7_SRGB, std::move(chain), 2})
            .IsOk());
    ASSERT_TRUE(
        registerAsset(emissionId, "/bake/le",
                      resource::TextureResource{
                          1, 1, TextureFormat::R8G8B8A8_SRGB, {rgba.begin(), rgba.begin() + 4}})
            .IsOk());
    resource::MaterialTextureSlots slots;
    slots.baseColorMap.texture.assetId = baseId;
    slots.emissiveMap.texture.assetId = emissionId;
    ASSERT_TRUE(
        registerAsset(materialId, "/bake/material",
                      resource::MaterialResource({1, .5F, 1, 1}, .25F, .5F, 1, {2, 0, 0}, slots,
                                                 resource::MaterialAlphaMode::Opaque, .5F, true))
            .IsOk());
    const auto receiver = scene.FindBySceneId({0x6610, 1}).value();
    world.TryGetComponent<scene::MeshRenderer>(receiver)->materials = {{.assetId = materialId}};

    std::vector<std::uint16_t> faces(6 * 4);
    for (std::size_t face = 0; face < 6; ++face) {
        faces[face * 4] = math::FloatToHalfBits(static_cast<float>(face + 1));
        faces[face * 4 + 3] = math::FloatToHalfBits(1);
    }
    const auto data = std::as_bytes(std::span{faces});
    std::vector<std::byte> skyMips;
    for (std::size_t face = 0; face < 6; ++face) {
        skyMips.resize(skyMips.size() + 64 * 64 * 8);
        const auto pixel = data.subspan(face * 8, 8);
        for (int texel = 0; texel < 32 * 32; ++texel)
            skyMips.insert(skyMips.end(), pixel.begin(), pixel.end());
        skyMips.resize(skyMips.size() + 16 * 16 * 8);
    }
    auto env = resource::CreateEnvironmentResource({.envCubemapSize = 64,
                                                    .envCubemapMipLevels = 3,
                                                    .irradianceSize = 1,
                                                    .prefilterSize = 1,
                                                    .prefilterMipLevels = 1,
                                                    .envCubemapPixels = std::move(skyMips),
                                                    .irradiancePixels = {data.begin(), data.end()},
                                                    .prefilterPixels = {data.begin(), data.end()}});
    ASSERT_TRUE(env.IsOk()) << FormatError(env.GetError());
    ASSERT_TRUE(registerAsset(skyId, "/bake/sky", std::move(env).Unwrap()).IsOk());
    const auto lamp = scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.SetTransform(lamp, {.position = {100, 10, 3}}).IsOk());
    ASSERT_TRUE(
        world.AddComponent<scene::RectangleLight>(lamp, scene::RectangleLight{.baked = true})
            .IsOk());

    const auto result = PrepareLightmapBakeScene(scene, assets, resources, skyId);
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto& packed = result.Unwrap();
    const auto [material, materialCount, directional, directionalCount] =
        packed.ray.header.materials;
    EXPECT_EQ(materialCount, 1U);
    EXPECT_EQ(directionalCount, 1U);
    EXPECT_EQ(packed.ray.scene[directional + 1][3], 0U);
    EXPECT_NEAR(std::bit_cast<float>(packed.ray.scene[material][0]), .21586F * .96F * .75F, .012F);
    EXPECT_NEAR(std::bit_cast<float>(packed.ray.scene[material][1]), .21586F * .96F * .75F * .5F,
                .006F);
    EXPECT_EQ(packed.ray.scene[material][3], 1U);
    EXPECT_NEAR(std::bit_cast<float>(packed.ray.scene[material + 1][0]), .21586F * 2, 1e-5F);

    const auto [local, localCount, sky, skyTexels] = packed.ray.header.lightsAndSky;
    EXPECT_EQ(localCount, 1U);
    EXPECT_FLOAT_EQ(std::bit_cast<float>(packed.ray.scene[local][0]), 99.5F);
    EXPECT_EQ(packed.ray.scene[local + 3][1], 0x80000002U);
    EXPECT_EQ(skyTexels, 6144U);
    EXPECT_EQ((packed.ray.scene.size() - sky) * sizeof(BakeUint4), 49152U);
    for (std::uint32_t face = 0; face < 6; ++face)
        EXPECT_EQ(packed.ray.scene[sky + face * 512][0],
                  math::FloatToHalfBits(static_cast<float>(face + 1)));
}

TEST(LightingBakeTiming, StageChangesDoNotSplitACompleteMainFrameOrCountItTwice) {
    LightingBakeTiming timing;
    timing.RecordFrame(app::FrameTiming{.frameSerial = 1, .startNs = 0, .intervalNs = 10'000'000});
    timing.Begin(20'000'000);
    timing.Stage("Irradiance preview", 20'000'000);
    timing.Stage("Irradiance preview", 25'000'000);
    timing.Stage("Irradiance final", 40'000'000);
    timing.Finish(70'000'000);
    EXPECT_TRUE(timing.TakeReports().empty()) << "The last main frame is not complete yet";
    const app::FrameTiming frame{.frameSerial = 2, .startNs = 10'000'000, .intervalNs = 60'000'000};
    timing.RecordFrame(frame);
    timing.RecordFrame(frame);
    const auto reports = timing.TakeReports();
    ASSERT_EQ(reports.size(), 3U);
    EXPECT_EQ(reports.back().stage, "Total");
    for (const auto& report : reports) {
        SCOPED_TRACE(report.stage);
        ASSERT_TRUE(report.frames.has_value());
        EXPECT_EQ(report.frames->count, 1U);
        EXPECT_DOUBLE_EQ(report.frames->meanMs, 60);
        EXPECT_DOUBLE_EQ(report.frames->p99Ms, 60);
        EXPECT_DOUBLE_EQ(report.frames->maxMs, 60);
    }
    EXPECT_EQ(reports.back().endNs - reports.back().startNs, 50'000'000U);
    timing.RecordFrame(frame);
    EXPECT_TRUE(timing.TakeReports().empty());
}

TEST(LightingBakeTiming, IncludesWholeIntersectingFirstAndLastFramesWithoutExtendingBakeDuration) {
    LightingBakeTiming timing;
    timing.RecordFrame(app::FrameTiming{.frameSerial = 1, .startNs = 0, .intervalNs = 10'000'000});
    timing.Begin(15'000'000);
    timing.RecordFrame(
        app::FrameTiming{.frameSerial = 2, .startNs = 10'000'000, .intervalNs = 60'000'000});
    timing.Finish(85'000'000);
    EXPECT_FALSE(timing.Active()) << "Publication does not wait for the last frame sample";
    EXPECT_TRUE(timing.TakeReports().empty());
    timing.RecordFrame(
        app::FrameTiming{.frameSerial = 3, .startNs = 70'000'000, .intervalNs = 40'000'000});
    const auto reports = timing.TakeReports();
    ASSERT_EQ(reports.size(), 1U);
    ASSERT_TRUE(reports[0].frames.has_value());
    EXPECT_EQ(reports[0].frames->count, 2U);
    EXPECT_DOUBLE_EQ(reports[0].frames->meanMs, 50);
    EXPECT_DOUBLE_EQ(reports[0].frames->p99Ms, 60);
    EXPECT_EQ(reports[0].endNs - reports[0].startNs, 70'000'000U);
    timing.RecordFrame(
        app::FrameTiming{.frameSerial = 4, .startNs = 110'000'000, .intervalNs = 500'000'000});
    EXPECT_TRUE(timing.TakeReports().empty()) << "A frame after publication is not part of Bake";
}

TEST(LightingBakeTiming, CancelledOrFailedRunDoesNotContributeSamplesToTheNextBake) {
    LightingBakeTiming timing;
    timing.RecordFrame(app::FrameTiming{.frameSerial = 1, .startNs = 0, .intervalNs = 10'000'000});
    timing.Begin(15'000'000);
    timing.Stage("Irradiance preview", 15'000'000);
    timing.RecordFrame(
        app::FrameTiming{.frameSerial = 2, .startNs = 10'000'000, .intervalNs = 200'000'000});
    // Both product Cancel and Fail discard their active timing run through Stop.
    timing.Cancel();
    EXPECT_FALSE(timing.Active());
    timing.Begin(215'000'000);
    timing.Finish(225'000'000);
    timing.RecordFrame(
        app::FrameTiming{.frameSerial = 3, .startNs = 210'000'000, .intervalNs = 20'000'000});
    const auto reports = timing.TakeReports();
    ASSERT_EQ(reports.size(), 1U);
    ASSERT_TRUE(reports[0].frames.has_value());
    EXPECT_EQ(reports[0].frames->count, 1U);
    EXPECT_DOUBLE_EQ(reports[0].frames->p99Ms, 20);
}

TEST(LightingBakeTiming, FinishingAndNewBakeCanShareAFrameWithoutSharingTheirIntervals) {
    LightingBakeTiming timing;
    timing.RecordFrame(app::FrameTiming{.frameSerial = 1, .startNs = 0, .intervalNs = 10'000'000});
    timing.Begin(15'000'000);
    timing.Finish(25'000'000);
    timing.Begin(30'000'000);
    timing.Finish(45'000'000);
    timing.RecordFrame(
        app::FrameTiming{.frameSerial = 2, .startNs = 10'000'000, .intervalNs = 50'000'000});
    const auto reports = timing.TakeReports();
    ASSERT_EQ(reports.size(), 2U);
    EXPECT_EQ(reports[0].endNs - reports[0].startNs, 10'000'000U);
    EXPECT_EQ(reports[1].endNs - reports[1].startNs, 15'000'000U);
    for (const auto& report : reports) {
        ASSERT_TRUE(report.frames.has_value());
        EXPECT_EQ(report.frames->count, 1U);
        EXPECT_DOUBLE_EQ(report.frames->p99Ms, 50);
    }
}

TEST(LightingBakeTiming, MissingOfficialFramesReportUnavailableWithoutBlockingCompletion) {
    LightingBakeTiming timing;
    timing.Begin(10);
    timing.Stage("Reflections", 10);
    timing.Finish(20);
    const auto reports = timing.TakeReports();
    ASSERT_EQ(reports.size(), 2U);
    EXPECT_FALSE(timing.Active());
    EXPECT_FALSE(reports[0].frames.has_value());
    EXPECT_FALSE(reports[1].frames.has_value());
    EXPECT_EQ(reports[1].endNs, 20U);

    timing.RecordFrame(app::FrameTiming{.frameSerial = 1, .startNs = 20, .intervalNs = 10});
    timing.Begin(35);
    timing.Finish(45);
    timing.RecordFrame(std::nullopt);
    const auto missingTail = timing.TakeReports();
    ASSERT_EQ(missingTail.size(), 1U);
    EXPECT_FALSE(missingTail[0].frames.has_value());
}

TEST(LightingBakeTiming, MissingFirstFrameDoesNotProducePartialFrameAcceptanceStatistics) {
    LightingBakeTiming timing;
    timing.RecordFrame(app::FrameTiming{.frameSerial = 1, .startNs = 0, .intervalNs = 10});
    timing.Begin(15);
    timing.Finish(35);
    timing.RecordFrame(app::FrameTiming{.frameSerial = 3, .startNs = 25, .intervalNs = 15});
    const auto reports = timing.TakeReports();
    ASSERT_EQ(reports.size(), 1U);
    EXPECT_FALSE(reports[0].frames.has_value());
}

TEST(LightingBakeTrace, SamplesBoundedExcerptsIncludingBatchWaitsWithoutChangingCaptureBudget) {
    LightingBakeTrace trace(true);
    LightingBakeTraceFrame frame{.stage = 1, .size = 32, .faces = 36, .totalProbes = 1836};
    const auto previous = log::SnapshotRecentEntries().nextSequence;
    for (const auto completed : {0U, 612U, 1224U}) {
        frame.completedProbes = completed;
        std::uint32_t requested = 0;
        for (std::uint32_t index = 0; index < 40; ++index) {
            frame.waitingForBatch = index % 2 == 0;
            frame.faces = frame.waitingForBatch ? 0 : 36;
            const auto recordScopes = trace.PrepareFrame(1, frame, 10);
            if (index == 3)
                EXPECT_TRUE(recordScopes) << "Arm the recorder before the first selected frame";
            requested += recordScopes ? 1U : 0U;
            trace.SubmitFrame(50000 + completed * 40 + index);
        }
        EXPECT_EQ(requested, 9U) << completed;
    }
    EXPECT_EQ(log::SnapshotRecentEntries().nextSequence, previous)
        << "Detailed logging must not run inside Bake";
    EXPECT_FALSE(trace.PrepareFrame(std::nullopt, std::nullopt, 100));
    ASSERT_TRUE(
        trace
            .Observe(
                app::FrameTiming{.frameSerial = 200000, .startNs = 100, .intervalNs = 10},
                app::GpuFrameTiming{.status = app::GpuTimingStatus::Ready, .frameSerial = 200000},
                std::nullopt)
            .IsOk());
    const auto entries = log::SnapshotRecentEntries();
    EXPECT_EQ(std::ranges::count_if(entries.entries,
                                    [&](const auto& entry) {
                                        return entry.sequence >= previous &&
                                               entry.entry.message.starts_with("submit frame=");
                                    }),
              24);
    frame.completedProbes = 0;
    for (std::uint32_t index = 0; index < 3; ++index)
        EXPECT_FALSE(trace.PrepareFrame(2, frame, 120));
    EXPECT_TRUE(trace.PrepareFrame(2, frame, 120)) << "A new Bake arms a fresh sampling window";
    LightingBakeTrace disabled;
    for (std::uint32_t index = 0; index < 20; ++index)
        EXPECT_FALSE(disabled.PrepareFrame(1, frame, 10));
}

TEST(LightingBakeTrace, DelayedGpuUsesItsOwnSerialAndExportsOnlyAfterThePublicationFrame) {
    LightingBakeTrace trace(true);
    const auto previous = log::SnapshotRecentEntries().nextSequence;
    for (std::uint32_t index = 0; index < 5; ++index)
        (void)trace.PrepareFrame(1, LightingBakeTraceFrame{.size = 64, .faces = 12}, 10);
    trace.SubmitFrame(91317);
    const app::GpuFrameTiming gpu{.status = app::GpuTimingStatus::Ready,
                                  .frameSerial = 91317,
                                  .frameGpuNs = 30'000'000,
                                  .truncated = true};
    ASSERT_TRUE(trace.Observe(app::FrameTiming{.frameSerial = 91318}, gpu, std::nullopt).IsOk());
    ASSERT_TRUE(trace
                    .Observe(app::FrameTiming{.frameSerial = 91317,
                                              .startNs = 10'000'000,
                                              .intervalNs = 60'000'000},
                             gpu, std::nullopt)
                    .IsOk());
    EXPECT_EQ(log::SnapshotRecentEntries().nextSequence, previous);
    (void)trace.PrepareFrame(std::nullopt, std::nullopt, 80'000'000);
    ASSERT_TRUE(trace
                    .Observe(app::FrameTiming{.frameSerial = 91318,
                                              .startNs = 70'000'000,
                                              .intervalNs = 5'000'000},
                             gpu, std::nullopt)
                    .IsOk());
    EXPECT_EQ(log::SnapshotRecentEntries().nextSequence, previous)
        << "The frame overlapping publication has not completed";
    ASSERT_TRUE(trace
                    .Observe(app::FrameTiming{.frameSerial = 91319,
                                              .startNs = 75'000'000,
                                              .intervalNs = 10'000'000},
                             gpu, std::nullopt)
                    .IsOk());
    ASSERT_TRUE(trace.Observe(app::FrameTiming{.frameSerial = 91319}, gpu, std::nullopt).IsOk());
    std::uint32_t cpuRows = 0, gpuRows = 0, missingScopes = 0;
    for (const auto& item : log::SnapshotRecentEntries().entries) {
        if (item.sequence < previous)
            continue;
        const auto& text = item.entry.message;
        EXPECT_EQ(text.find("cpu frame=91318"), std::string::npos);
        if (text.starts_with("cpu frame=91317")) {
            ++cpuRows;
            EXPECT_NE(text.find("interval_ns=60000000"), std::string::npos);
        }
        if (text.starts_with("gpu frame=91317")) {
            ++gpuRows;
            EXPECT_NE(text.find("truncated=1"), std::string::npos);
        }
        if (text.starts_with("cpu_scopes frame=91317 available=0"))
            ++missingScopes;
    }
    EXPECT_EQ(cpuRows, 1U);
    EXPECT_EQ(gpuRows, 1U);
    EXPECT_EQ(missingScopes, 1U);
}

TEST(LightingBakeTrace, BufferedScopesAndGpuPassesOwnTheirDataAndMatchRecordingOrder) {
    LightingBakeTrace trace(true);
    for (std::uint32_t i = 0; i < 5; ++i)
        (void)trace.PrepareFrame(1, LightingBakeTraceFrame{.size = 64, .faces = 12}, 10);
    trace.SubmitFrame(81317);
    std::array scopes{
        duct::profiler::ScopeRecord{.beginNs = 10, .endNs = 30, .name = "Record frame graph pass"},
        duct::profiler::ScopeRecord{.beginNs = 30, .endNs = 60, .name = "Record frame graph pass"}};
    const std::array threads{duct::profiler::ThreadScopes{.thread = 0, .scopes = scopes}};
    app::GpuFrameTiming gpu{
        .status = app::GpuTimingStatus::Ready,
        .frameSerial = 81317,
        .frameGpuNs = 300,
        .passes = {{.name = "Probe bake/0/0", .gpuNs = 100},
                   {.name = "scene_color/reflection_capture.1.0", .gpuNs = 200}}};
    ASSERT_TRUE(
        trace
            .Observe(app::FrameTiming{.frameSerial = 81317, .startNs = 10, .intervalNs = 60}, gpu,
                     app::CpuScopeFrameTiming{81317, threads})
            .IsOk());
    scopes[0].endNs = 999;
    gpu.passes[0].name = "changed input";
    gpu.passes[0].gpuNs = 999;
    const auto previous = log::SnapshotRecentEntries().nextSequence;
    (void)trace.PrepareFrame(std::nullopt, std::nullopt, 80);
    ASSERT_TRUE(
        trace
            .Observe(app::FrameTiming{.frameSerial = 81318, .startNs = 70, .intervalNs = 20}, gpu,
                     std::nullopt)
            .IsOk());
    std::uint32_t groups = 0;
    for (const auto& item : log::SnapshotRecentEntries().entries) {
        if (item.sequence < previous || !item.entry.message.starts_with("pass_group frame=81317"))
            continue;
        ++groups;
        const auto& text = item.entry.message;
        EXPECT_NE(text.find("cpu_available=1"), std::string::npos);
        if (text.find("probe_placement") != std::string::npos) {
            EXPECT_NE(text.find("gpu_ns=100.000"), std::string::npos);
            EXPECT_NE(text.find("cpu_ns=20"), std::string::npos);
        } else {
            EXPECT_NE(text.find("capture/scene_color"), std::string::npos);
            EXPECT_NE(text.find("gpu_ns=200.000"), std::string::npos);
            EXPECT_NE(text.find("cpu_ns=30"), std::string::npos);
        }
    }
    EXPECT_EQ(groups, 2U);
}

TEST(LightingBakeTrace, ConsecutiveBakesKeepTheirIdentityAndBoundRetainedDiagnostics) {
    LightingBakeTrace trace(true);
    for (std::uint64_t run = 1; run <= 513; ++run) {
        for (int frame = 0; frame < 5; ++frame)
            (void)trace.PrepareFrame(run, LightingBakeTraceFrame{.size = 64, .faces = 12}, 1000);
        trace.SubmitFrame(run);
    }
    const auto previous = log::SnapshotRecentEntries().nextSequence;
    (void)trace.PrepareFrame(std::nullopt, std::nullopt, 2000);
    ASSERT_TRUE(trace
                    .Observe(app::FrameTiming{.frameSerial = 514, .startNs = 2000, .intervalNs = 1},
                             app::GpuFrameTiming{}, std::nullopt)
                    .IsOk());
    const auto entries = log::SnapshotRecentEntries();
    EXPECT_TRUE(std::ranges::any_of(entries.entries, [&](const auto& item) {
        return item.sequence >= previous &&
               item.entry.message == "export frames=512 discarded_frames=1 after_bake=1";
    }));
    EXPECT_TRUE(std::ranges::any_of(entries.entries, [&](const auto& item) {
        return item.sequence >= previous &&
               item.entry.message.starts_with("submit frame=513 bake_start_ns=513");
    }));
}

TEST(LightingBakeTrace, KeepsMissingCopyTimeOutOfTheGraphicsPassGroups) {
    LightingBakeTrace trace(true);
    for (int frame = 0; frame < 5; ++frame)
        (void)trace.PrepareFrame(1, LightingBakeTraceFrame{.size = 64, .faces = 12}, 10);
    trace.SubmitFrame(81319);
    app::GpuFrameTiming gpu{.status = app::GpuTimingStatus::Ready,
                            .frameSerial = 81319,
                            .frameGpuNs = 300,
                            .passes = {{.name = "Probe bake/0/0", .gpuNs = 200}},
                            .unattributedGpuNs = 100};
    gpu.queues[0] = {.batchCount = 1,
                     .passCount = 1,
                     .timelineWaitCount = 1,
                     .signalCount = 1,
                     .measuredPassNs = 200};
    gpu.queues[2] = {.batchCount = 1,
                     .passCount = 1,
                     .signalCount = 1,
                     .fallbackReason = "queue timestamp queries unavailable"};
    ASSERT_TRUE(trace.Observe(app::FrameTiming{.frameSerial = 81319}, gpu, std::nullopt).IsOk());
    const auto previous = log::SnapshotRecentEntries().nextSequence;
    (void)trace.PrepareFrame(std::nullopt, std::nullopt, 80);
    ASSERT_TRUE(
        trace
            .Observe(app::FrameTiming{.frameSerial = 81320, .startNs = 70, .intervalNs = 20}, gpu,
                     std::nullopt)
            .IsOk());
    bool copy = false, graphicsPass = false;
    for (const auto& entry : log::SnapshotRecentEntries().entries) {
        if (entry.sequence < previous)
            continue;
        const auto& message = entry.entry.message;
        if (message.starts_with("gpu_queue frame=81319 queue=Copy")) {
            EXPECT_NE(message.find("measured_pass_ns=unavailable"), std::string::npos);
            copy = true;
        }
        if (message.starts_with("pass_group frame=81319")) {
            EXPECT_NE(message.find("gpu_ns=200.000"), std::string::npos);
            EXPECT_NE(message.find("cpu_available=0"), std::string::npos);
            graphicsPass = true;
        }
    }
    EXPECT_TRUE(copy);
    EXPECT_TRUE(graphicsPass);
}
auto CubePixels(float value) -> std::vector<std::byte> {
    const std::array<std::uint16_t, 4> pixel{math::FloatToHalfBits(value), 0, 0,
                                             math::FloatToHalfBits(1)};
    std::vector<std::byte> bytes(6 * sizeof(pixel));
    for (std::size_t face = 0; face < 6; ++face)
        std::memcpy(bytes.data() + face * sizeof(pixel), pixel.data(), sizeof(pixel));
    return bytes;
}

TEST(FrozenLightingScene, LeasesReuseResidentVersionsAndExcludeEveryLocalReflection) {
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    ecs::World world;
    scene::World scene(world);
    ASSERT_TRUE(scene.InitializeSnapshotCodecs().IsOk());
    const core::AssetId meshId{0x7814, 1}, materialId{0x7814, 2}, textureId{0x7814, 3},
        environmentId{0x7814, 4};
    const auto registerAsset = [&]<typename T>(core::AssetId id, const char* path, T value) {
        EXPECT_TRUE(assets.RegisterAsset(id, path, resource::Traits<T>::GetTypeHash()).IsOk());
        return resources.RegisterLoaded<T>(path, std::move(value));
    };
    auto texture = registerAsset(
        textureId, "/author/albedo",
        resource::TextureResource{1,
                                  1,
                                  resource::TextureFormat::R8G8B8A8_UNorm,
                                  {std::byte{255}, std::byte{0}, std::byte{0}, std::byte{255}}});
    ASSERT_TRUE(texture.IsOk());
    resource::MaterialTextureSlots slots;
    slots.baseColorMap.texture.assetId = textureId;
    auto material =
        registerAsset(materialId, "/author/material",
                      resource::MaterialResource{
                          {0.25F, 0.5F, 0.75F, 1}, 0.6F, 0.3F, 1, {0.1F, 0.2F, 0.3F}, slots});
    ASSERT_TRUE(material.IsOk());
    std::vector<resource::StaticMeshVertex> vertices(3);
    vertices[0].position = {-1, 0, 0};
    vertices[1].position = {1, 0, 0};
    vertices[2].position = {0, 1, 0};
    auto mesh = registerAsset(meshId, "/author/mesh", resource::MeshResource{vertices, {0, 1, 2}});
    ASSERT_TRUE(mesh.IsOk());
    auto environmentCpu = resource::CreateEnvironmentResource({.envCubemapSize = 1,
                                                               .envCubemapMipLevels = 1,
                                                               .irradianceSize = 1,
                                                               .prefilterSize = 1,
                                                               .prefilterMipLevels = 1,
                                                               .envCubemapPixels = CubePixels(2),
                                                               .irradiancePixels = CubePixels(3),
                                                               .prefilterPixels = CubePixels(4)});
    ASSERT_TRUE(environmentCpu.IsOk());
    auto environment =
        registerAsset(environmentId, "/author/environment", std::move(environmentCpu).Unwrap());
    ASSERT_TRUE(environment.IsOk());
    auto model = scene.CreateEntity();
    ASSERT_TRUE(model.IsOk());
    const auto modelId = *scene.GetSceneId(model.Unwrap());
    auto renderer = world.AddComponent<scene::MeshRenderer>(model.Unwrap());
    ASSERT_TRUE(renderer.IsOk());
    renderer.Unwrap().get().meshRef.assetId = meshId;
    renderer.Unwrap().get().materials.push_back({.assetId = materialId});
    auto sky = scene.CreateEntity();
    ASSERT_TRUE(sky.IsOk());
    auto skyComponent = world.AddComponent<scene::EnvironmentComponent>(sky.Unwrap());
    ASSERT_TRUE(skyComponent.IsOk());
    skyComponent.Unwrap().get().environment.assetId = environmentId;
    const auto skyId = *scene.GetSceneId(sky.Unwrap());
    auto light = scene.CreateEntity();
    ASSERT_TRUE(light.IsOk());
    auto lighting = world.AddComponent<scene::DirectionalLight>(light.Unwrap());
    ASSERT_TRUE(lighting.IsOk());
    lighting.Unwrap().get().intensity = 2;
    const auto lightId = *scene.GetSceneId(light.Unwrap());
    auto probe = scene.CreateEntity();
    ASSERT_TRUE(probe.IsOk());
    const auto probeId = *scene.GetSceneId(probe.Unwrap());
    auto probeComponent = world.AddComponent<scene::ReflectionProbe>(probe.Unwrap());
    ASSERT_TRUE(probeComponent.IsOk());
    // An explicit local input that cannot load must still be excluded from reflection capture.
    probeComponent.Unwrap().get().reflection.assetId = {0x7814, 99};

    const auto before = resources.GetLoadedCount();
    auto frozen = FrozenLightingScene::Freeze(scene, assets, resources);
    ASSERT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    auto snapshot = std::move(frozen).Unwrap();
    EXPECT_EQ(resources.GetLoadedCount(), before);
    EXPECT_EQ(snapshot->Probes().size(), 1U);
    EXPECT_EQ(snapshot->Probes()[0].probeId, probeId);
    EXPECT_EQ(snapshot->SourceAssets().size(), 4U);
    EXPECT_FALSE(snapshot->Scene().GetWorld().HasEntitiesWith<const scene::ReflectionProbe>());
    EXPECT_TRUE(world.HasEntitiesWith<const scene::ReflectionProbe>());
    const auto frozenModel = snapshot->Scene().FindBySceneId(modelId);
    ASSERT_TRUE(frozenModel.has_value());
    const auto* frozenRenderer =
        snapshot->Scene().GetWorld().TryGetComponent<scene::MeshRenderer>(*frozenModel);
    ASSERT_NE(frozenRenderer, nullptr);
    const auto frozenMesh = frozenRenderer->meshRef.GetCachedHandle();
    const auto frozenMaterial = frozenRenderer->materials[0].GetCachedHandle();
    EXPECT_EQ(frozenMesh, mesh.Unwrap());
    EXPECT_EQ(frozenMaterial, material.Unwrap());
    auto frozenMaterialCpu = resources.Get(frozenMaterial);
    ASSERT_TRUE(frozenMaterialCpu.IsOk());
    EXPECT_FLOAT_EQ(frozenMaterialCpu.Unwrap().get().GetMetallicFactor(), 0.6F);
    const auto frozenTexture = frozenMaterialCpu.Unwrap().get().GetBaseColorMap().GetCachedHandle();
    EXPECT_EQ(frozenTexture, texture.Unwrap());
    ASSERT_TRUE(resources.Unload(texture.Unwrap()).IsOk());
    auto replacement = resources.RegisterLoaded(
        "/author/albedo-republished",
        resource::TextureResource{1,
                                  1,
                                  resource::TextureFormat::R8G8B8A8_UNorm,
                                  {std::byte{0}, std::byte{0}, std::byte{255}, std::byte{255}}});
    ASSERT_TRUE(replacement.IsOk());
    EXPECT_NE(replacement.Unwrap(), frozenTexture);
    ASSERT_TRUE(assets.Unregister(textureId).IsOk());
    ASSERT_TRUE(assets
                    .RegisterAsset(textureId, "/author/albedo",
                                   resource::Traits<resource::TextureResource>::GetTypeHash())
                    .IsOk());
    auto frozenTextureCpu = resources.Get(frozenTexture);
    ASSERT_TRUE(frozenTextureCpu.IsOk());
    EXPECT_EQ(frozenTextureCpu.Unwrap().get().GetData()[0], std::byte{255});
    lighting.Unwrap().get().intensity = 9;
    ASSERT_TRUE(scene.SetTransform(model.Unwrap(), {.position = {8, 0, 0}}).IsOk());
    const auto frozenLight = snapshot->Scene().FindBySceneId(lightId);
    ASSERT_TRUE(frozenLight.has_value());
    EXPECT_FLOAT_EQ(snapshot->Scene()
                        .GetWorld()
                        .TryGetComponent<scene::DirectionalLight>(*frozenLight)
                        ->intensity,
                    2);
    EXPECT_FLOAT_EQ(
        snapshot->Scene().GetWorld().TryGetComponent<scene::Transform>(*frozenModel)->position.x,
        0);
    const auto frozenSky = snapshot->Scene().FindBySceneId(skyId);
    ASSERT_TRUE(frozenSky.has_value());
    const auto environmentHandle = snapshot->Scene()
                                       .GetWorld()
                                       .TryGetComponent<scene::EnvironmentComponent>(*frozenSky)
                                       ->environment.GetCachedHandle();
    EXPECT_EQ(environmentHandle, environment.Unwrap());
    auto frozenEnvironment = resources.Get(environmentHandle);
    ASSERT_TRUE(frozenEnvironment.IsOk());
    EXPECT_EQ(frozenEnvironment.Unwrap().get().GetPrefilterData().size(), 48U);
    snapshot.reset();
    EXPECT_EQ(resources.GetLoadedCount(), before);
}

TEST(FrozenLightingScene, IrradianceGridIsFrozenWithoutAuthorBakedFeedback) {
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    ecs::World world;
    scene::World author(world);
    ASSERT_TRUE(author.InitializeSnapshotCodecs().IsOk());
    const auto entity = author.CreateEntity().Unwrap();
    auto& volume = world.AddComponent<scene::IrradianceVolume>(entity).Unwrap().get();
    volume.irradiance.assetId = {0x4512,
                                 1}; // Deliberately unavailable: a new capture must not load it.
    ASSERT_TRUE(author.SetTransform(entity, {.position = {3, 2, 1}, .scale = {4, 2, 6}}).IsOk());
    auto frozen = FrozenLightingScene::Freeze(author, assets, resources);
    ASSERT_TRUE(frozen.IsOk()) << FormatError(frozen.GetError());
    ASSERT_EQ(frozen.Unwrap()->IrradianceVolumes().size(), 1);
    EXPECT_EQ(frozen.Unwrap()->IrradianceVolumes()[0].entity, *author.GetSceneId(entity));
    EXPECT_EQ(frozen.Unwrap()->IrradianceVolumes()[0].grid.counts,
              (std::array<std::uint32_t, 3>{2, 1, 3}));
    EXPECT_FALSE(
        frozen.Unwrap()->Scene().GetWorld().HasEntitiesWith<const scene::IrradianceVolume>());
    EXPECT_EQ(volume.irradiance.assetId, (core::AssetId{0x4512, 1}));
    ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(author.CreateEntity().Unwrap()).IsOk());
    auto collection = FrozenLightingScene::Freeze(author, assets, resources);
    ASSERT_TRUE(collection.IsOk()) << FormatError(collection.GetError());
    EXPECT_EQ(collection.Unwrap()->IrradianceVolumes().size(), 2);
}

TEST(LightingBakeInputs, PhysicalInputsSeparateReflectionEditsAndAdoptedIrradiance) {
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    ecs::World world;
    scene::World author(world);
    ASSERT_TRUE(author.InitializeSnapshotCodecs().IsOk());
    const auto geometry = author.CreateEntity().Unwrap();
    auto& mesh = world.AddComponent<scene::MeshRenderer>(geometry).Unwrap().get();
    mesh.meshRef.assetId = {31, 1};
    mesh.materials.push_back({.assetId = {31, 2}});
    const auto lightEntity = author.CreateEntity().Unwrap();
    auto& light = world.AddComponent<scene::DirectionalLight>(lightEntity).Unwrap().get();
    const auto volumeEntity = author.CreateEntity().Unwrap();
    auto& volume = world.AddComponent<scene::IrradianceVolume>(volumeEntity).Unwrap().get();
    const auto probeEntity = author.CreateEntity().Unwrap();
    auto& probe = world.AddComponent<scene::ReflectionProbe>(probeEntity).Unwrap().get();
    const auto inputs = [&](std::string_view gi = "adopted GI") {
        return CaptureLightingBakeInputs(author, assets, resources, gi);
    };
    const auto first = inputs();
    probe.captureOffset.x = .1F;
    const auto movedProbe = inputs();
    EXPECT_EQ(first.irradiance, movedProbe.irradiance);
    EXPECT_NE(first.reflections, movedProbe.reflections);
    const auto adopted = inputs("replacement GI");
    EXPECT_EQ(movedProbe.irradiance, adopted.irradiance);
    EXPECT_NE(movedProbe.reflections, adopted.reflections);
    volume.irradiance.assetId = {41, 1};
    probe.reflection.assetId = {41, 2};
    EXPECT_EQ(inputs().irradiance, movedProbe.irradiance);
    EXPECT_EQ(inputs().reflections, movedProbe.reflections);
    mesh.mobility = scene::MeshMobility::Static;
    EXPECT_EQ(movedProbe.irradiance, inputs().irradiance);
    EXPECT_NE(movedProbe.reflections, inputs().reflections);
    const auto expectBothChanged = [&](const auto& before) {
        const auto after = inputs();
        EXPECT_NE(before.irradiance, after.irradiance);
        EXPECT_NE(before.reflections, after.reflections);
    };
    auto before = inputs();
    light.intensity += 1;
    expectBothChanged(before);
    before = inputs();
    volume.spacing += 1;
    expectBothChanged(before);
    before = inputs();
    mesh.materials[0].assetId = {31, 3};
    expectBothChanged(before);
    before = inputs();
    ASSERT_TRUE(author.SetTransform(geometry, {.position = {1, 2, 3}}).IsOk());
    expectBothChanged(before);
    before = inputs();
    ASSERT_TRUE(assets
                    .RegisterAsset({31, 1}, "/published/mesh",
                                   resource::Traits<resource::MeshResource>::GetTypeHash())
                    .IsOk());
    expectBothChanged(before);
    before = inputs();
    const auto local = author.CreateEntity().Unwrap();
    auto& detail = world.AddComponent<scene::IrradianceVolume>(local).Unwrap().get();
    expectBothChanged(before);
    before = inputs();
    detail.spacingScale.y = .2F;
    expectBothChanged(before);
    before = inputs();
    ASSERT_TRUE(author.SetTransform(local, {.position = {.1F, 0, 0}}).IsOk());
    expectBothChanged(before);
    mesh.visible = false;
    const auto hidden = inputs();
    mesh.meshRef.assetId = {51, 1};
    mesh.materials[0].assetId = {51, 2};
    EXPECT_EQ(hidden.irradiance, inputs().irradiance);
    EXPECT_EQ(hidden.reflections, inputs().reflections);
    // Hidden, unavailable geometry is not a capture input and must not prevent a bake.
    EXPECT_TRUE(FrozenLightingScene::Freeze(author, assets, resources).IsOk());
}

TEST(LightingBakeInputs, UnloadedMaterialHasTheSamePhysicalInputsAsFrozenMaterial) {
    auto directory = tests::TempDir::Create("bake_input_material");
    ASSERT_TRUE(directory.IsOk());
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    ASSERT_TRUE(
        vfs.Mount({.virtualRoot = "/bake/", .physicalRoot = directory.Unwrap().Path()}).IsOk());
    constexpr core::AssetId meshId{32, 1}, materialId{32, 2}, textureId{32, 3};
    ASSERT_TRUE(assets
                    .RegisterAsset(meshId, "/bake/receiver.ductmesh",
                                   resource::Traits<resource::MeshResource>::GetTypeHash(),
                                   {32, 11})
                    .IsOk());
    ASSERT_TRUE(assets
                    .RegisterAsset(materialId, "/bake/material.ductmat",
                                   resource::Traits<resource::MaterialResource>::GetTypeHash(),
                                   {32, 12})
                    .IsOk());
    ASSERT_TRUE(assets
                    .RegisterAsset(textureId, "/bake/albedo.ducttex",
                                   resource::Traits<resource::TextureResource>::GetTypeHash(),
                                   {32, 13})
                    .IsOk());
    const auto mesh = resources.RegisterLoaded(
        "/bake/receiver.ductmesh",
        resource::MeshResource({{{0, 0, 0}, {0, 0, 1}, {0, 0}, {1, 0, 0, 1}},
                                {{1, 0, 0}, {0, 0, 1}, {1, 0}, {1, 0, 0, 1}},
                                {{0, 1, 0}, {0, 0, 1}, {0, 1}, {1, 0, 0, 1}}},
                               {0, 1, 2}, std::vector<resource::MeshResource::SubMesh>{{0, 3, 0}}));
    ASSERT_TRUE(mesh.IsOk());
    const auto texture = resources.RegisterLoaded(
        "/bake/albedo.ducttex",
        resource::TextureResource{1, 1, resource::TextureFormat::R8G8B8A8_UNorm,
                                  std::vector<std::byte>(4, std::byte{0xff})});
    ASSERT_TRUE(texture.IsOk());
    resource::MaterialTextureSlots slots;
    slots.baseColorMap.texture.assetId = textureId;
    const auto material = resource::WriteMaterialToBytes(
        resource::MaterialResource{{0.5F, 0.25F, 0.75F, 1.0F}, 0.2F, 0.5F, 1.0F, {}, slots});
    ASSERT_TRUE(material.IsOk()) << FormatError(material.GetError());
    ASSERT_TRUE(
        io::WriteBinaryFileAtomic(directory.Unwrap().Path() / "material.ductmat", material.Unwrap())
            .IsOk());
    ecs::World world;
    scene::World author(world);
    ASSERT_TRUE(author.InitializeSnapshotCodecs().IsOk());
    const auto entity = author.CreateEntity().Unwrap();
    auto& renderer = world.AddComponent<scene::MeshRenderer>(entity).Unwrap().get();
    renderer.mobility = scene::MeshMobility::Static;
    renderer.meshRef.assetId = meshId;
    renderer.materials = {{materialId}};
    const auto probe = author.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
    ASSERT_TRUE(resources.FindLoaded<resource::MaterialResource>("/bake/material.ductmat").IsErr());
    const auto before = CaptureLightingBakeInputs(author, assets, resources, {});
    EXPECT_TRUE(resources.FindLoaded<resource::MaterialResource>("/bake/material.ductmat").IsErr());
    {
        const auto frozen = FrozenLightingScene::Freeze(author, assets, resources);
        ASSERT_TRUE(frozen.IsOk()) << FormatError(frozen.GetError());
        ASSERT_TRUE(
            resources.FindLoaded<resource::MaterialResource>("/bake/material.ductmat").IsOk());
        const auto during = CaptureLightingBakeInputs(author, assets, resources, {});
        EXPECT_EQ(before.irradiance, during.irradiance);
        EXPECT_EQ(before.lightmaps, during.lightmaps);
        EXPECT_EQ(before.reflections, during.reflections);
    }
    const auto after = CaptureLightingBakeInputs(author, assets, resources, {});
    EXPECT_EQ(before.irradiance, after.irradiance);
    EXPECT_EQ(before.lightmaps, after.lightmaps);
    EXPECT_EQ(before.reflections, after.reflections);
}

TEST(LightingBakeInputs, LocalLightEnergyAndShadowsInvalidateOnlyTheirConsumers) {
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    ecs::World world;
    scene::World author(world);
    const auto lamp = author.CreateEntity().Unwrap();
    auto& light = world.AddComponent<scene::RectangleLight>(lamp).Unwrap().get();
    const auto point = author.CreateEntity().Unwrap();
    ASSERT_TRUE(
        world.AddComponent<scene::PointLight>(point, scene::PointLight{.intensity = 1}).IsOk());
    const auto spot = author.CreateEntity().Unwrap();
    auto& cone = world.AddComponent<scene::SpotLight>(spot).Unwrap().get();
    cone.intensity = 1;
    const auto capture = [&] { return CaptureLightingBakeInputs(author, assets, resources, {}); };
    auto previous = capture();
    const auto check = [&](bool reflected, bool surface, bool probes = false) {
        auto current = capture();
        EXPECT_EQ(previous.irradiance != current.irradiance, probes);
        EXPECT_EQ(previous.reflections != current.reflections, reflected);
        EXPECT_EQ(previous.lightmaps != current.lightmaps, surface);
        previous = std::move(current);
    };
    light.shadowNormalOffset = 2;
    check(false, false);
    light.castsShadow = true;
    check(true, false);
    light.shadowDepthBias = 2;
    check(true, false);
    light.shadowNormalOffset = 3;
    check(true, false);
    light.shadowNormalOffset = -1;
    check(true, false);
    light.castsShadow = false;
    check(false, false);
    light.baked = true;
    check(true, true);
    light.luminance *= 2;
    check(true, true, true);
    light.range *= 2;
    check(true, true, true);
    light.width *= 2;
    check(true, true, true);
    cone.outerHalfAngle *= 1.2F;
    check(true, true, true);
    cone.sourceRadius = 0.25F;
    check(false, false);
    cone.castsShadow = true;
    check(true, false);
    cone.sourceRadius = 0.75F;
    check(true, false);
    cone.sourceRadius = 3.F;
    check(true, false);
    cone.sourceRadius = 0.F;
    check(false, false);
    ASSERT_TRUE(author.SetTransform(lamp, {.position = {1, 0, 0}}).IsOk());
    check(true, true, true);
    ASSERT_TRUE(author.SetTransform(lamp, {.position = {1, -0.0F, 0}}).IsOk());
    check(false, false);
    const auto q = math::Quat::FromAxisAngle({0, 1, 0}, .4F);
    ASSERT_TRUE(author.SetTransform(point, {.rotation = q}).IsOk());
    check(false, false);
    ASSERT_TRUE(author.SetTransform(spot, {.rotation = q}).IsOk());
    check(true, true, true);
    ASSERT_TRUE(author.SetTransform(spot, {.rotation = {-q.x, -q.y, -q.z, -q.w}}).IsOk());
    check(false, false);
    light.enabled = false;
    check(true, true, true);
    light.luminance *= 2;
    check(false, true); // Surface input invalidation is intentionally unchanged for inactive data.
}

TEST(LightingBakeInputs, ExposureChangesPreserveEveryPhysicalBakeIdentity) {
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    ecs::World world;
    scene::World author(world);
    const auto sky = author.CreateEntity().Unwrap();
    auto added = world.AddComponent<scene::EnvironmentComponent>(sky);
    ASSERT_TRUE(added.IsOk());
    auto& environment = added.Unwrap().get();
    environment.environment.assetId = {22, 1};
    const auto capture = [&] { return CaptureLightingBakeInputs(author, assets, resources, {}); };
    const auto before = capture();
    environment.manualEV = 2.0F;
    environment.compensationEV = 4.0F;
    environment.exposureMode = scene::ExposureMode::Auto;
    const auto adjusted = capture();
    EXPECT_EQ(before.irradiance, adjusted.irradiance);
    EXPECT_EQ(before.reflections, adjusted.reflections);
    EXPECT_EQ(before.lightmaps, adjusted.lightmaps);

    environment.aoEnabled = false;
    environment.aoRadius = 0.65F;
    environment.aoIntensity = 0.35F;
    const auto ambientOcclusion = capture();
    EXPECT_EQ(before.irradiance, ambientOcclusion.irradiance);
    EXPECT_EQ(before.reflections, ambientOcclusion.reflections);
    EXPECT_EQ(before.lightmaps, ambientOcclusion.lightmaps);

    environment.environment.assetId = {22, 2};
    const auto changedSky = capture();
    EXPECT_NE(before.irradiance, changedSky.irradiance);
    EXPECT_NE(before.reflections, changedSky.reflections);
    EXPECT_NE(before.lightmaps, changedSky.lightmaps);
}

TEST(LightingBakeInputs, PhysicalSkyIgnoresPresentationFieldsAndOwnsItsBakeRevision) {
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    ecs::World world;
    scene::World author(world);
    ASSERT_TRUE(author.InitializeSnapshotCodecs().IsOk());
    const auto entity = author.CreateEntity().Unwrap();
    auto& sky = world.AddComponent<scene::EnvironmentComponent>(entity).Unwrap().get();
    sky.environment.assetId = {22, 1};
    const scene_renderer::RenderSceneEnvironmentFallback fallback{.environmentAssetId = {11, 42}};
    const auto capture = [&] {
        return CaptureLightingBakeInputs(author, assets, resources, {}, fallback);
    };
    const auto revisions = [](const auto& inputs) {
        return std::array{inputs.irradiance, inputs.lightmaps, inputs.reflections};
    };
    const auto hdri = revisions(capture());
    sky.skyHaze = 2;
    sky.skyIntensity = 3;
    EXPECT_EQ(revisions(capture()), hdri);

    sky.skyMode = scene::SkyMode::Physical;
    const auto physical = revisions(capture());
    for (std::size_t i = 0; i < physical.size(); ++i)
        EXPECT_NE(physical[i], hdri[i]);
    sky.environment.assetId = {88, 1}; // This nonexistent hidden asset must not be leased.
    sky.skyShowSunDisk = false;
    sky.skyAerialPerspective = false;
    sky.fogEnabled = true;
    sky.fogDensity = .02F;
    sky.bloomEnabled = true;
    sky.manualEV = 5;
    sky.aoEnabled = false;
    EXPECT_EQ(revisions(capture()), physical);
    const auto frozen = FrozenLightingScene::Freeze(author, assets, resources, fallback);
    ASSERT_TRUE(frozen.IsOk()) << FormatError(frozen.GetError());
    EXPECT_TRUE(frozen.Unwrap()->SourceAssets().empty());
    EXPECT_EQ(frozen.Unwrap()->Scene().EntityCount(), 1U);
    sky.skyGroundAlbedo = {.1F, .2F, .3F};
    const auto ground = revisions(capture());
    for (std::size_t i = 0; i < ground.size(); ++i)
        EXPECT_NE(ground[i], physical[i]);
}

class DirectionalLightBakeInputs : public testing::Test {
  protected:
    void SetUp() override {
        parent = author.CreateEntity().Unwrap();
        light = author.CreateEntity().Unwrap();
        ASSERT_TRUE(world.AddComponent<scene::DirectionalLight>(light).IsOk());
        ASSERT_TRUE(author.SetParent(light, parent).IsOk());
    }
    auto Inputs() -> LightingBakeInputs {
        return CaptureLightingBakeInputs(author, assets, resources, "published GI");
    }
    io::VFS vfs;
    resource::Registry resources{vfs};
    resource::AssetRegistry assets;
    ecs::World world;
    scene::World author{world};
    ecs::EntityHandle parent, light;
};

TEST_F(DirectionalLightBakeInputs, DirectionalTranslationAndScalePreserveBothStageRevisions) {
    scene::Transform transform{
        .rotation = math::Quat::FromAxisAngle(math::Normalize(math::float3{1, 2, 3}), .7F)};
    ASSERT_TRUE(author.SetTransform(light, transform).IsOk());
    const auto before = Inputs();
    transform.position = {5, -3, 8};
    ASSERT_TRUE(author.SetTransform(light, transform).IsOk());
    const auto moved = Inputs();
    EXPECT_EQ(before.irradiance, moved.irradiance);
    EXPECT_EQ(before.reflections, moved.reflections);
    transform.scale = {2, .25F, 4};
    ASSERT_TRUE(author.SetTransform(light, transform).IsOk());
    ASSERT_TRUE(author.SetTransform(parent, {.position = {-9, 4, 7}, .scale = {.5F, 3, 2}}).IsOk());
    const auto scaled = Inputs();
    EXPECT_EQ(before.irradiance, scaled.irradiance);
    EXPECT_EQ(before.reflections, scaled.reflections);
}

TEST_F(DirectionalLightBakeInputs, AngularDiameterInvalidatesProbeRevisions) {
    const auto before = Inputs();
    world.TryGetComponent<scene::DirectionalLight>(light)->angularDiameter = 0.035F;
    const auto after = Inputs();
    EXPECT_EQ(before.irradiance, after.irradiance);
    EXPECT_NE(before.reflections, after.reflections);
}

TEST_F(DirectionalLightBakeInputs, DirectionalWorldDirectionChangesInvalidateBothStages) {
    const auto before = Inputs();
    ASSERT_TRUE(
        author.SetTransform(light, {.rotation = math::Quat::FromAxisAngle({0, 1, 0}, .4F)}).IsOk());
    const auto turned = Inputs();
    EXPECT_NE(before.irradiance, turned.irradiance);
    EXPECT_NE(before.reflections, turned.reflections);
    ASSERT_TRUE(author.SetTransform(parent, {.rotation = math::Quat::FromAxisAngle({1, 0, 0}, .3F)})
                    .IsOk());
    const auto inherited = Inputs();
    EXPECT_NE(turned.irradiance, inherited.irradiance);
    EXPECT_NE(turned.reflections, inherited.reflections);
}

TEST_F(DirectionalLightBakeInputs, DirectionalLightAxisRotationPreservesBothStageRevisions) {
    ASSERT_TRUE(author.SetTransform(parent, {.rotation = math::Quat::FromAxisAngle({0, 1, 0}, .6F)})
                    .IsOk());
    const auto rotation = math::Quat::FromAxisAngle(math::Normalize(math::float3{1, 2, 3}), .7F);
    ASSERT_TRUE(author.SetTransform(light, {.rotation = rotation}).IsOk());
    const auto before = Inputs();
    const auto direction = math::Normalize(
        world.TryGetComponent<scene::LocalToWorld>(light)->rotation.RotateVector({0, 0, -1}));
    for (float angle : {.35F, .8F, 1.2F, 2.4F, math::kPi}) {
        SCOPED_TRACE(angle);
        ASSERT_TRUE(author
                        .SetTransform(light, {.rotation = rotation * math::Quat::FromAxisAngle(
                                                                         {0, 0, -1}, angle)})
                        .IsOk());
        const auto after = Inputs();
        const auto actual = math::Normalize(
            world.TryGetComponent<scene::LocalToWorld>(light)->rotation.RotateVector({0, 0, -1}));
        EXPECT_NEAR(direction.x, actual.x, math::kEpsilon);
        EXPECT_NEAR(direction.y, actual.y, math::kEpsilon);
        EXPECT_NEAR(direction.z, actual.z, math::kEpsilon);
        EXPECT_EQ(before.irradiance, after.irradiance);
        EXPECT_EQ(before.reflections, after.reflections);
    }
}

TEST(FrozenLightingScene, PreservesLocalEmittersAndSharesOnlyTheSelectedLightmapLease) {
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    ecs::World world;
    scene::World author(world);
    ASSERT_TRUE(author.InitializeSnapshotCodecs().IsOk());
    auto sun = author.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::DirectionalLight>(sun).IsOk());
    const auto sunId = author.GetSceneId(sun).value();
    const auto captureInputs = [&] {
        return CaptureLightingBakeInputs(author, assets, resources, "published GI");
    };
    const auto original = captureInputs();
    const auto lamp = author.CreateEntity().Unwrap();
    const auto lampId = author.GetSceneId(lamp).value();
    const auto panel = author.CreateEntity().Unwrap();
    const auto panelId = author.GetSceneId(panel).value();
    ASSERT_TRUE(
        world.AddComponent<scene::PointLight>(lamp, scene::PointLight{.intensity = 2.0F}).IsOk());
    // A local component does not mask a separate baked component on the same entity.
    ASSERT_TRUE(
        world.AddComponent<scene::SpotLight>(sun, scene::SpotLight{.intensity = 4.0F}).IsOk());
    ASSERT_TRUE(world.AddComponent<scene::RectangleLight>(panel).IsOk());
    ASSERT_TRUE(author.SetParent(lamp, sun).IsOk());
    ASSERT_TRUE(author.SetParent(panel, lamp).IsOk());
    ASSERT_TRUE(author.SetTransform(sun, {.position = {0, 4, 0}}).IsOk());
    const auto added = captureInputs();
    EXPECT_NE(added.irradiance, original.irradiance);
    EXPECT_NE(added.reflections, original.reflections);
    ASSERT_TRUE(author.SetTransform(lamp, {.position = {1, 2, 3}}).IsOk());
    world.TryGetComponent<scene::SpotLight>(sun)->color = {0.2F, 1, 0.4F};
    const auto edited = captureInputs();
    EXPECT_NE(edited.irradiance, added.irradiance);
    EXPECT_NE(edited.reflections, added.reflections);

    auto registered = RegisterLightmapAtlas(
        resources, 1,
        {.pageWidth = 1,
         .pageHeight = 1,
         .inputRevision = edited.lightmaps,
         .planes = resource::LightmapPlaneSource::FromMemory(std::vector<std::byte>(16))},
        ResourceLease{resources}, author.GetLightmapBakeSettings(), 8);
    ASSERT_TRUE(registered.IsOk()) << FormatError(registered.GetError());
    auto mounted = std::move(registered).Unwrap();
    const auto atlas = mounted->atlas;
    ASSERT_TRUE(author.SetLightmaps(mounted).IsOk());
    const auto withAtlas = captureInputs();
    EXPECT_NE(withAtlas.reflections, edited.reflections);
    EXPECT_EQ(withAtlas.lightmaps, edited.lightmaps);
    EXPECT_EQ(withAtlas.reflectionLightmap.samplePairs, 8U);
    const auto differentQuality =
        CaptureLightingBakeInputs(author, assets, resources, "published GI", {},
                                  ReflectionLightmapInput{{}, edited.lightmaps, 16});
    EXPECT_NE(differentQuality.reflections, withAtlas.reflections);
    auto frozen = FrozenLightingScene::Freeze(author, assets, resources, {}, edited.lightmaps);
    ASSERT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    const auto& copy = frozen.Unwrap()->Scene();
    EXPECT_EQ(copy.GetLightmaps(), mounted.get());
    const auto stale = FrozenLightingScene::Freeze(author, assets, resources, {}, "old revision");
    ASSERT_TRUE(stale.IsOk()) << FormatError(stale.GetError());
    EXPECT_EQ(stale.Unwrap()->Scene().GetLightmaps(), nullptr);
    const auto frozenSun = copy.FindBySceneId(sunId);
    const auto frozenLamp = copy.FindBySceneId(lampId);
    const auto frozenPanel = copy.FindBySceneId(panelId);
    ASSERT_TRUE(frozenSun.has_value());
    ASSERT_TRUE(frozenLamp.has_value());
    ASSERT_TRUE(frozenPanel.has_value());
    EXPECT_NE(copy.GetWorld().TryGetComponent<scene::DirectionalLight>(*frozenSun), nullptr);
    ASSERT_NE(copy.GetWorld().TryGetComponent<scene::SpotLight>(*frozenSun), nullptr);
    ASSERT_NE(copy.GetWorld().TryGetComponent<scene::PointLight>(*frozenLamp), nullptr);
    ASSERT_NE(copy.GetWorld().TryGetComponent<scene::RectangleLight>(*frozenPanel), nullptr);
    EXPECT_EQ(
        copy.GetWorld().TryGetComponent<scene::LocalToWorld>(*frozenLamp)->matrix.GetTranslation(),
        (math::float3{1, 6, 3}));
    EXPECT_EQ(
        copy.GetWorld().TryGetComponent<scene::LocalToWorld>(*frozenPanel)->matrix.GetTranslation(),
        (math::float3{1, 6, 3}));
    ASSERT_TRUE(author.SetLightmaps(nullptr).IsOk());
    EXPECT_EQ(captureInputs().reflections, edited.reflections);
    mounted.reset();
    EXPECT_TRUE(resources.IsValid(atlas));
    ASSERT_TRUE(frozen.Unwrap()->SetMountedLightmap(nullptr).IsOk());
    EXPECT_EQ(copy.GetLightmaps(), nullptr);
    EXPECT_FALSE(resources.IsValid(atlas));
    world.TryGetComponent<scene::DirectionalLight>(sun)->intensity = 3.0F;
    const auto changed = captureInputs();
    EXPECT_NE(changed.irradiance, original.irradiance);
    EXPECT_NE(changed.reflections, original.reflections);
}

TEST(FrozenLightingScene, CloneFailureReturnsNoSnapshotAndHoldsNoResources) {
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    ecs::World world;
    scene::World scene(world);
    auto frozen = FrozenLightingScene::Freeze(scene, assets, resources);
    ASSERT_TRUE(frozen.IsErr());
    EXPECT_EQ(frozen.GetError().Code(), ErrorCode::NotInitialized);
    EXPECT_EQ(resources.GetLoadedCount(), 0U);
    EXPECT_EQ(resources.GetHeldRefCountTotal(), 0U);
}

TEST(FrozenLightingScene, ResourceFailureReleasesEveryProvisionalLease) {
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    const auto meshId = core::GenerateAssetIdV4();
    ASSERT_TRUE(assets
                    .RegisterAsset(meshId, "/author/mesh",
                                   resource::Traits<resource::MeshResource>::GetTypeHash())
                    .IsOk());
    std::vector<resource::StaticMeshVertex> vertices(3);
    auto mesh =
        resources.RegisterLoaded("/author/mesh", resource::MeshResource{vertices, {0, 1, 2}});
    ASSERT_TRUE(mesh.IsOk());
    ecs::World world;
    scene::World author(world);
    ASSERT_TRUE(author.InitializeSnapshotCodecs().IsOk());
    auto entity = author.CreateEntity();
    ASSERT_TRUE(entity.IsOk());
    auto renderer = world.AddComponent<scene::MeshRenderer>(entity.Unwrap());
    ASSERT_TRUE(renderer.IsOk());
    renderer.Unwrap().get().meshRef.assetId = meshId;
    renderer.Unwrap().get().materials.push_back({.assetId = core::GenerateAssetIdV4()});
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(entity.Unwrap()).IsOk());
    const auto count = resources.GetLoadedCount(), refs = resources.GetHeldRefCountTotal();
    auto failed = FrozenLightingScene::Freeze(author, assets, resources);
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(resources.GetLoadedCount(), count);
    EXPECT_EQ(resources.GetHeldRefCountTotal(), refs);
    EXPECT_TRUE(resources.IsValid(mesh.Unwrap()));
}

TEST(FrozenLightingScene, ViewportEnvironmentFallbackIsFrozenAsCaptureRadiance) {
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    const auto id = core::GenerateAssetIdV4();
    ASSERT_TRUE(assets
                    .RegisterAsset(id, "/author/sky",
                                   resource::Traits<resource::EnvironmentResource>::GetTypeHash())
                    .IsOk());
    auto value = resource::CreateEnvironmentResource({.envCubemapSize = 1,
                                                      .envCubemapMipLevels = 1,
                                                      .irradianceSize = 1,
                                                      .prefilterSize = 1,
                                                      .prefilterMipLevels = 1,
                                                      .envCubemapPixels = CubePixels(2),
                                                      .irradiancePixels = CubePixels(3),
                                                      .prefilterPixels = CubePixels(4)});
    ASSERT_TRUE(value.IsOk());
    auto original = resources.RegisterLoaded("/author/sky", std::move(value).Unwrap());
    ASSERT_TRUE(original.IsOk());
    ecs::World world;
    scene::World author(world);
    ASSERT_TRUE(author.InitializeSnapshotCodecs().IsOk());
    auto probe = author.CreateEntity();
    ASSERT_TRUE(probe.IsOk());
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(probe.Unwrap()).IsOk());
    auto frozen = FrozenLightingScene::Freeze(author, assets, resources,
                                              scene_renderer::RenderSceneEnvironmentFallback{
                                                  .environmentAssetId = id, .drawSkybox = false});
    ASSERT_TRUE(frozen.IsOk());
    EXPECT_EQ(frozen.Unwrap()->SourceAssets().size(), 1U);
    bool found = false;
    frozen.Unwrap()->Scene().GetWorld().ForEachEntityWith<const scene::EnvironmentComponent>(
        [&](auto, const auto& sky) {
            found = true;
            EXPECT_TRUE(sky.isActive);
            EXPECT_EQ(sky.environment.assetId, id);
            EXPECT_EQ(sky.environment.GetCachedHandle(), original.Unwrap());
        });
    EXPECT_TRUE(found);
    EXPECT_EQ(author.EntityCount(), 1U);
}

} // namespace
} // namespace duct::editor

namespace duct::editor {
TEST(FrozenLightingScene, InvalidProbesAreReportedByIdentityAndDoNotSuppressValidCapture) {
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    ecs::World world;
    scene::World author(world);
    ASSERT_TRUE(author.InitializeSnapshotCodecs().IsOk());
    auto good = author.CreateEntity();
    auto bad = author.CreateEntity();
    ASSERT_TRUE(good.IsOk());
    ASSERT_TRUE(bad.IsOk());
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(good.Unwrap()).IsOk());
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(bad.Unwrap()).IsOk());
    ASSERT_TRUE(author.SetTransform(bad.Unwrap(), {.scale = {0, 1, 1}}).IsOk());
    auto frozen = FrozenLightingScene::Freeze(author, assets, resources);
    ASSERT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    ASSERT_EQ(frozen.Unwrap()->Probes().size(), 1U);
    EXPECT_EQ(frozen.Unwrap()->Probes()[0].probeId, *author.GetSceneId(good.Unwrap()));
    ASSERT_EQ(frozen.Unwrap()->InvalidProbes().size(), 1U);
    EXPECT_EQ(frozen.Unwrap()->InvalidProbes()[0].entity, *author.GetSceneId(bad.Unwrap()));
    EXPECT_EQ(frozen.Unwrap()->InvalidProbes()[0].reason,
              scene::ReflectionProbeInvalidReason::BoxSize);
    EXPECT_FALSE(
        frozen.Unwrap()->Scene().GetWorld().HasEntitiesWith<const scene::ReflectionProbe>());
}

namespace {
class LightingClear : public testing::Test {
  protected:
    void SetUp() override {
        device.EnableIndexedMaterials();
        ASSERT_TRUE(resources.Initialize().IsOk());
        ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
        auto createdGpu = gpu_runtime::Runtime::Create({.device = &device});
        ASSERT_TRUE(createdGpu.IsOk());
        gpu.emplace(std::move(createdGpu).Unwrap());
        auto loadedShaders = shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
        ASSERT_TRUE(loadedShaders.IsOk());
        shaders.emplace(std::move(loadedShaders).Unwrap());
        ASSERT_TRUE(
            pipelines.Register(render_pipeline_forward_runtime::CreateForwardRuntimeProvider())
                .IsOk());
        render_runtime::CreateDesc desc{.shaderLibrary = *shaders};
        desc.pipelineId = render_pipeline_forward::kRenderPipelineId;
        desc.pipelineRegistry = &pipelines;
        desc.context = {.rhiDevice = &device,
                        .primaryPresentationTarget = device.PrimaryPresentationTarget(),
                        .gpuRuntime = &*gpu,
                        .vfs = &resources.vfs,
                        .assetRegistry = &resources.assets,
                        .resourceRegistry = &resources.resources,
                        .world = &world,
                        .sceneWorld = &scene,
                        .computeWorldTransforms = &transforms,
                        .jobSystem = &jobs};
        desc.options.output = render_runtime::ViewportOutput::ViewportTexture;
        desc.options.environmentPolicy = render_runtime::EnvironmentPolicy::AllowNoEnvironment;
        auto created = render_runtime::Instance::Create(desc);
        ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
        runtime = std::move(created).Unwrap();
        engine.world = &world;
        engine.sceneWorld = &scene;
        engine.jobSystem = &jobs;
        engine.gpuRuntime = &*gpu;
        resources.Bind(engine);
        ASSERT_TRUE(domain.Initialize(engine).IsOk());
        ASSERT_TRUE(domain.EnsureLighting(engine, *runtime, *shaders, {}).IsOk());
        ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
        auto temporary = tests::TempDir::Create("lighting_clear");
        ASSERT_TRUE(temporary.IsOk());
        directory.emplace(std::move(temporary).Unwrap());
    }
    void TearDown() override {
        if (domain.IsFrameActive())
            EXPECT_TRUE(domain.EndFrame().IsOk());
        domain.Shutdown();
        if (runtime)
            runtime->Shutdown();
        runtime.reset();
        EXPECT_TRUE(jobs.Shutdown().IsOk());
    }
    auto AddProbe(core::AssetId asset = {}) -> ecs::EntityHandle {
        const auto entity = scene.CreateEntity().Unwrap();
        world.AddComponent<scene::ReflectionProbe>(entity).Unwrap().get().reflection.assetId =
            asset;
        return entity;
    }
    void OpenProjectScene(bool registered = true) {
        config::Project project{.id = core::GenerateProjectIdV4(),
                                .projectRoot = directory->Path(),
                                .contentRoot = directory->Subpath("Content")};
        ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot));
        domain.ProjectSession().project = project;
        auto& assets = domain.ProjectAssets();
        ASSERT_TRUE(assets.Open(project, jobs, &resources.assets, &resources.vfs).IsOk());
        ASSERT_TRUE(assets.CompleteInitialQuery().IsOk());
        projectSerializer.emplace(domain.Reflection()->Types());
        auto& serializer = *projectSerializer;
        auto bytes = serializer.Save(scene);
        ASSERT_TRUE(bytes.IsOk());
        const auto path = project.contentRoot / "Author.ductscene";
        ASSERT_TRUE(io::WriteBinaryFileAtomic(path, bytes.Unwrap()).IsOk());
        if (registered) {
            ASSERT_TRUE(assets.RegisterAuthoredSource(path).IsOk());
            ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
            ASSERT_TRUE(assets.Poll().IsOk());
        }
        SceneDocumentController controller{{.documents = &domain.Documents(),
                                            .sceneWorld = &scene,
                                            .serializer = &serializer,
                                            .commandStack = &domain.EditContext().commandStack,
                                            .sceneEdit = &domain.SceneEdit(),
                                            .binding = &domain.SceneBinding(),
                                            .projectSession = &domain.ProjectSession(),
                                            .projectAssets = &assets}};
        ASSERT_TRUE(controller.OpenScene(path, OpenSceneDirtyPolicy::ReplaceDirty).IsOk());
        domain.AdvanceLighting();
    }
    auto Execute(std::string_view name) -> Result<void> {
        editor_framework::Services services{.editContext = &domain.EditContext()};
        return domain.CommandRouter().ExecuteByName(name, services);
    }
    auto ClearAvailability() -> editor_framework::CommandAvailability {
        return Availability("duct.command.scene.lighting.clear");
    }
    auto Availability(std::string_view name) -> editor_framework::CommandAvailability {
        const auto id = domain.Commands().Find(name).Unwrap();
        return domain.Commands().CanExecute(id, {}).Unwrap();
    }
    test_support::BoxResourceHarness resources;
    tests::rendering::MockDevice device;
    jobs::JobSystem jobs;
    ecs::World world;
    scene::World scene{world};
    scene::ComputeWorldTransforms transforms{world};
    std::optional<gpu_runtime::Runtime> gpu;
    std::optional<shader::Library> shaders;
    render_runtime::PipelineRegistry pipelines;
    std::unique_ptr<render_runtime::Instance> runtime;
    app::EngineContext engine;
    std::optional<scene::Serializer> projectSerializer;
    DomainSession domain;
    std::optional<tests::TempDir> directory;
};

TEST_F(LightingClear, TrackedFramesKeepStaleLightingAndDetachIncompatibleGeometry) {
    const core::AssetId meshId{0x6712, 1}, lightmapId{0x6712, 2};
    const core::ArtifactId meshArtifact{0x6712, 3}, atlasArtifact{0x6712, 4};
    const resource::MeshResource mesh({{{0, 0, 0}, {0, 0, 1}, {0, 0}, {1, 0, 0, 1}},
                                       {{1, 0, 0}, {0, 0, 1}, {1, 0}, {1, 0, 0, 1}},
                                       {{0, 1, 0}, {0, 0, 1}, {0, 1}, {1, 0, 0, 1}}},
                                      {0, 1, 2},
                                      std::vector<resource::MeshResource::SubMesh>{{0, 3, 0}});
    const auto meshBytes = resource::WriteMeshToBytes(mesh);
    ASSERT_TRUE(meshBytes.IsOk()) << FormatError(meshBytes.GetError());
    ASSERT_TRUE(
        io::WriteBinaryFileAtomic(directory->Subpath("receiver.ductmesh"), meshBytes.Unwrap())
            .IsOk());
    ASSERT_TRUE(
        resources.vfs.Mount({.virtualRoot = "/author/", .physicalRoot = directory->Path()}).IsOk());
    const auto meshType = resource::Traits<resource::MeshResource>::GetTypeHash();
    ASSERT_TRUE(
        resources.assets.RegisterAsset(meshId, "/author/receiver.ductmesh", meshType, meshArtifact)
            .IsOk());
    const auto receiver = scene.CreateEntity().Unwrap();
    auto& renderer = world.AddComponent<scene::MeshRenderer>(receiver).Unwrap().get();
    renderer.mobility = scene::MeshMobility::Static;
    renderer.meshRef.assetId = meshId;
    const auto lamp = scene.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::PointLight>(lamp).IsOk());
    const auto inputRevision = scene_renderer::ComputeSceneLightmapInputRevision(
        scene, resources.assets, resources.resources);
    const std::string assetPath = "/author/surface.ductlightmap";
    ASSERT_TRUE(resources.assets
                    .RegisterAsset(lightmapId, assetPath,
                                   resource::Traits<resource::LightmapResource>::GetTypeHash(),
                                   atlasArtifact)
                    .IsOk());
    const auto loaded = resources.resources.RegisterLoaded(
        assetPath,
        resource::LightmapResource(resource::LightmapResourceDesc{
            .pageWidth = 2,
            .pageHeight = 1,
            .inputRevision = inputRevision,
            .surfaces = {{*scene.GetSceneId(receiver), meshId, meshArtifact, {1, 1, 0, 0}}},
            .planes = resource::LightmapPlaneSource::FromMemory(
                std::vector<std::byte>(32, std::byte{0x3C}))}));
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    scene.SetBakedLightmapAssetId(lightmapId);
    const auto bakedResource = resources.resources.Get(loaded.Unwrap());
    ASSERT_TRUE(bakedResource.IsOk());
    const auto mounted = scene_renderer::MountSceneLightmapAtRevision(
        bakedResource.Unwrap().get(), atlasArtifact, resources.assets, resources.resources, scene,
        inputRevision, scene_renderer::LightmapMountPolicy::AllowStaleLighting,
        scene.GetLightmapBakeSettings());
    ASSERT_TRUE(mounted.IsOk()) << FormatError(mounted.GetError());
    ASSERT_NE(scene.GetLightmaps(), nullptr);
    domain.AdvanceLighting(/*useTrackedEdits=*/true);

    auto recorder = duct::profiler::Recorder::Create(platform::ReadMonotonicTimeNs, 1).Unwrap();
    recorder->SetEnabled(true);
    const auto observeReads = [&](int count = 1) {
        duct::profiler::RegisterThread(0);
        (void)recorder->BeginFrame(false);
        for (int i = 0; i < count; ++i)
            domain.AdvanceLighting(/*useTrackedEdits=*/true);
        (void)recorder->BeginFrame(true);
        duct::profiler::UnregisterThread();
        const auto scopes = recorder->Latest();
        EXPECT_TRUE(scopes && !scopes->empty() && scopes->front().dropped == 0);
        return scopes && !scopes->empty()
                   ? std::ranges::count_if(scopes->front().scopes,
                                           [](const auto& scope) {
                                               return std::string_view(scope.name) ==
                                                      "Read lighting bake inputs";
                                           })
                   : -1;
    };
    EXPECT_EQ(observeReads(6), 0);
    domain.Lighting()->NotifyAssetsChanged(std::array{lightmapId});
    EXPECT_EQ(observeReads(), 0) << "A notification for the mounted generation is not an edit";
    auto* document = static_cast<SceneDocument*>(domain.Documents().GetActiveDocument());
    auto& stack = document->CommandStack();
    const scene::Transform moved{.position = {1, 0, 0}};
    ASSERT_TRUE(stack
                    .Execute(std::make_unique<editor_documents::SetTransformCommand>(
                                 *scene.GetSceneId(lamp), scene::Transform{}, moved),
                             document->CommandContext())
                    .IsOk());
    EXPECT_EQ(observeReads(), 1);
    ASSERT_NE(scene.GetLightmaps(), nullptr);
    EXPECT_EQ(scene.GetLightmaps()->artifactId, atlasArtifact);
    EXPECT_TRUE(domain.Lighting()->LightmapsNeedRebake());
    const auto current =
        CaptureLightingBakeInputs(scene, resources.assets, resources.resources, {});
    EXPECT_TRUE(
        ReflectionLightmapInput::From(scene.GetLightmaps(), current.lightmaps).revision.empty());

    constexpr editor_framework::CommandMergeKey gesture{61};
    ASSERT_TRUE(stack.BeginMergeGesture(gesture).IsOk());
    for (int i = 2; i <= 6; ++i) {
        ASSERT_TRUE(scene.SetTransform(lamp, {.position = {static_cast<float>(i), 0, 0}}).IsOk());
        EXPECT_EQ(observeReads(), 1);
        ASSERT_NE(scene.GetLightmaps(), nullptr);
        EXPECT_EQ(scene.GetLightmaps()->artifactId, atlasArtifact);
    }
    ASSERT_TRUE(scene.SetTransform(lamp, moved).IsOk());
    ASSERT_TRUE(stack.CommitMergeGesture(gesture).IsOk());
    EXPECT_EQ(observeReads(), 1);
    ASSERT_TRUE(stack.Undo(document->CommandContext()).IsOk());
    EXPECT_EQ(observeReads(), 1);
    ASSERT_NE(scene.GetLightmaps(), nullptr);
    EXPECT_EQ(scene.GetLightmaps()->artifactId, atlasArtifact);
    EXPECT_FALSE(domain.Lighting()->LightmapsNeedRebake());
    EXPECT_FALSE(domain.Lighting()->HasWork());

    ASSERT_TRUE(resources.assets.Unregister(meshId).IsOk());
    ASSERT_TRUE(
        resources.assets.RegisterAsset(meshId, "/author/receiver.ductmesh", meshType, {0x6712, 5})
            .IsOk());
    domain.Lighting()->NotifyAssetsChanged(std::array{meshId});
    EXPECT_EQ(observeReads(), 1);
    EXPECT_EQ(scene.GetLightmaps(), nullptr);
    const auto expectedWarning = "Surface lightmap " + core::FormatGuid(lightmapId);
    EXPECT_TRUE(std::ranges::none_of(log::SnapshotRecentEntries().entries, [&](const auto& log) {
        return log.entry.level == log::Level::Warn &&
               log.entry.message.starts_with(expectedWarning);
    }));
    EXPECT_EQ(observeReads(6), 0);
    EXPECT_TRUE(resources.resources.Unload(loaded.Unwrap()).IsOk());
}

TEST_F(LightingClear, TypedValidityAndInvalidReasonsDriveAggregationAndInspectorWarning) {
    const auto good = AddProbe(), badBox = AddProbe(), badCapture = AddProbe();
    ASSERT_TRUE(scene.SetTransform(badBox, {.scale = {0, 1, 1}}).IsOk());
    world.TryGetComponent<scene::ReflectionProbe>(badCapture)->captureOffset = {1, 0, 0};
    domain.AdvanceLighting();
    auto& bake = *domain.Lighting();
    EXPECT_EQ(bake.ProbeState(*scene.GetSceneId(good)).validity, LightingProbeValidity::NotBaked);
    EXPECT_EQ(bake.ProbeState(*scene.GetSceneId(badBox)).invalid,
              scene::ReflectionProbeInvalidReason::BoxSize);
    EXPECT_EQ(bake.ProbeState(*scene.GetSceneId(badCapture)).invalid,
              scene::ReflectionProbeInvalidReason::CaptureOutside);
    EXPECT_EQ(bake.StatusText(), "Reflections not baked");
    bake.Fail(Error{ErrorCode::OutOfMemory, "Fixture phase failure", ErrorSubsystem::Rendering});
    EXPECT_EQ(bake.StatusText(), "Reflections not baked");
    EXPECT_EQ(bake.ActivityText(), "Failed");
    InspectorUiState ui;
    const auto id = *scene.GetSceneId(badBox);
    auto projected = InspectorProjection::Project(
        {.sceneWorld = &scene,
         .reflection = domain.Reflection(),
         .frame = {.frameSerial = 1, .primarySelection = id},
         .uiState = &ui,
         .reflectionStatus = [&](auto probe) { return bake.ProbeState(probe); },
         .lightingActivity = bake.ActivityText()});
    ASSERT_TRUE(projected.IsOk()) << FormatError(projected.GetError());
    const auto& sections = projected.Unwrap().Model().sections;
    const auto section =
        std::ranges::find(sections, "Reflection Probe", &inspector::SectionModel::title);
    ASSERT_NE(section, sections.end());
    const auto* row = std::get_if<inspector::TextRowModel>(&section->rows.front());
    ASSERT_NE(row, nullptr);
    EXPECT_TRUE(row->warning);
    EXPECT_EQ(row->value, "Box size must be positive"); // Activity does not hide an invalid reason.
    ASSERT_TRUE(scene.SetTransform(good, {.scale = {0, 1, 1}}).IsOk());
    domain.AdvanceLighting();
    EXPECT_TRUE(bake.StatusText().empty()); // All invalid stays hidden, even during failure.
    EXPECT_EQ(FormatLightingProbeState({LightingProbeValidity::NotSaved}, "Cancelled"),
              "Not saved · Cancelled");
    EXPECT_EQ(FormatLightingProbeState({LightingProbeValidity::OutOfDate}), "Out of date");
    EXPECT_EQ(FormatLightingProbeState({LightingProbeValidity::Baked}), "Baked");
    EXPECT_EQ(FormatLightingProbeState({LightingProbeValidity::Preview}), "Preview");
}

TEST_F(LightingClear, RebindingBakedOutputOnlyInvalidatesAChangedArtifact) {
    constexpr core::AssetId asset{0x6720, 1};
    constexpr core::ArtifactId published{0x6720, 2}, replacement{0x6720, 3};
    constexpr auto* path = "/lighting/probe.ductbake";
    const auto type = resource::Traits<resource::ReflectionProbeResource>::GetTypeHash();
    const auto probe = AddProbe(asset);
    const auto id = *scene.GetSceneId(probe);
    ASSERT_TRUE(resources.assets.RegisterAsset(asset, path, type, published).IsOk());
    auto& bake = *domain.Lighting();
    domain.AdvanceLighting();
    ASSERT_EQ(bake.ProbeState(id).validity, LightingProbeValidity::Baked);
    bake.NotifyAssetsChanged(std::array{asset});
    domain.AdvanceLighting();
    EXPECT_EQ(bake.ProbeState(id).validity, LightingProbeValidity::Baked);
    EXPECT_TRUE(bake.StatusText().empty());

    ASSERT_TRUE(resources.assets.Unregister(asset).IsOk());
    ASSERT_TRUE(resources.assets.RegisterAsset(asset, path, type, replacement).IsOk());
    bake.NotifyAssetsChanged(std::array{asset});
    domain.AdvanceLighting();
    EXPECT_EQ(bake.ProbeState(id).validity, LightingProbeValidity::OutOfDate);
    EXPECT_EQ(bake.StatusText(), "Reflections out of date");
    EXPECT_FALSE(bake.HasWork());
}

TEST_F(LightingClear, ClearsAllReferencesInOneUndoStepAndRestoresOriginalRenderResources) {
    std::array<ecs::EntityHandle, 2> entities;
    std::array<resource::Handle<resource::ReflectionProbeResource>, 2> handles;
    std::array<std::vector<std::byte>, 2> packages;
    for (std::size_t i = 0; i < entities.size(); ++i) {
        const core::AssetId id{0x1234, i + 1};
        entities[i] = AddProbe(id);
        resource::ReflectionProbeResourceDesc desc{.probeId = *scene.GetSceneId(entities[i]),
                                                   .size = 1,
                                                   .mipLevels = 1,
                                                   .pixels = CubePixels(static_cast<float>(i + 1))};
        auto package =
            resource::WriteReflectionProbeToBytes(resource::ReflectionProbeResource{desc});
        ASSERT_TRUE(package.IsOk());
        packages[i] = std::move(package).Unwrap();
        ASSERT_TRUE(io::WriteBinaryFileAtomic(directory->Subpath(std::to_string(i) + ".ductbake"),
                                              packages[i])
                        .IsOk());
        const auto path = "/lighting/" + std::to_string(i);
        ASSERT_TRUE(
            resources.assets
                .RegisterAsset(id, path,
                               resource::Traits<resource::ReflectionProbeResource>::GetTypeHash())
                .IsOk());
        auto loaded = resources.resources.RegisterLoaded(
            path, resource::ReflectionProbeResource{std::move(desc)});
        ASSERT_TRUE(loaded.IsOk());
        handles[i] = loaded.Unwrap();
    }
    const auto unbaked = AddProbe();
    domain.AdvanceLighting();
    auto& bake = *domain.Lighting();
    ASSERT_FALSE(bake.AutoPreview());
    ASSERT_TRUE(ClearAvailability().executable);
    auto& stack = domain.EditContext().commandStack;
    const auto sequence = stack.SourceEditSequence();
    const auto check = [&](bool linked) {
        domain.AdvanceLighting();
        auto offered = bake.PreviewForFrame();
        ASSERT_TRUE(offered.IsOk());
        EXPECT_FALSE(offered.Unwrap());
        auto extracted =
            scene_renderer::ExtractReflectionProbes(world, resources.assets, resources.resources);
        ASSERT_TRUE(extracted.IsOk()) << FormatError(extracted.GetError());
        EXPECT_EQ(extracted.Unwrap().size(), linked ? 2U : 0U);
        for (std::size_t i = 0; i < entities.size(); ++i) {
            const auto entityId = *scene.GetSceneId(entities[i]);
            EXPECT_EQ(bake.ProbeText(entityId), linked ? "Baked" : "Not baked");
            EXPECT_EQ(
                world.TryGetComponent<scene::ReflectionProbe>(entities[i])->reflection.IsNull(),
                !linked);
            if (linked) {
                const auto probe =
                    std::ranges::find(extracted.Unwrap(), entityId,
                                      &scene_renderer::RenderReflectionProbe::sceneEntity);
                ASSERT_NE(probe, extracted.Unwrap().end());
                EXPECT_EQ(probe->resource, handles[i]);
                const auto cpu = resources.resources.Get(probe->resource);
                ASSERT_TRUE(cpu.IsOk());
                EXPECT_EQ(cpu.Unwrap().get().GetDesc().pixels,
                          CubePixels(static_cast<float>(i + 1)));
            }
            std::ifstream file(directory->Subpath(std::to_string(i) + ".ductbake"),
                               std::ios::binary);
            std::vector<std::byte> contents(packages[i].size());
            file.read(reinterpret_cast<char*>(contents.data()),
                      static_cast<std::streamsize>(contents.size()));
            ASSERT_TRUE(file);
            EXPECT_EQ(contents, packages[i]);
            EXPECT_EQ(file.peek(), std::char_traits<char>::eof());
        }
        EXPECT_EQ(bake.ProbeText(*scene.GetSceneId(unbaked)), "Not baked");
        EXPECT_EQ(bake.StatusText(), "Reflections not baked");
        EXPECT_EQ(stack.SourceEditSequence(), sequence);
        EXPECT_FALSE(bake.HasWork());
        EXPECT_EQ(bake.Capture(), nullptr);
    };
    ASSERT_TRUE(Execute("duct.command.scene.lighting.clear").IsOk());
    EXPECT_EQ(stack.GetUndoCursor(), 1U);
    EXPECT_TRUE(stack.IsDirty());
    EXPECT_EQ(bake.TakeFeedback(), "Baked lighting cleared");
    const auto logs = log::SnapshotRecentEntries();
    EXPECT_TRUE(std::ranges::any_of(logs.entries, [](const auto& entry) {
        return entry.entry.level == log::Level::Info &&
               entry.entry.message == "Baked lighting cleared";
    }));
    check(false);
    EXPECT_EQ(ClearAvailability().reason, "No baked lighting in this scene");
    ASSERT_TRUE(Execute("duct.command.edit.undo").IsOk());
    EXPECT_EQ(stack.GetUndoCursor(), 0U);
    check(true);
    ASSERT_TRUE(Execute("duct.command.edit.redo").IsOk());
    check(false);
}

TEST_F(LightingClear, PendingOpenDoesNotChangeGenerationAndReplacementDoesNotAutoPreview) {
    auto& bake = *domain.Lighting();
    bake.SetAutoPreview(false);
    ASSERT_TRUE(domain.SceneEdit().CreateReflectionProbe().IsOk());
    domain.AdvanceLighting();
    ASSERT_GT(domain.EditContext().commandStack.SourceEditSequence(), 0U);
    bake.SetAutoPreview(true);
    const auto generation = domain.SceneEdit().DocumentGeneration();
    auto* originalDocument = domain.Documents().GetActiveDocument();
    ASSERT_TRUE(Execute("duct.command.file.open_scene").IsOk());
    ASSERT_TRUE(domain.DocumentController().PendingDocumentAction());
    // The asynchronous request crosses a normal owner frame while A is still the document.
    ASSERT_TRUE(domain.EndFrame().IsOk());
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    EXPECT_EQ(domain.SceneEdit().DocumentGeneration(), generation);
    EXPECT_EQ(domain.Documents().GetActiveDocument(), originalDocument);
    EXPECT_FALSE(bake.HasWork());
    ASSERT_TRUE(domain.DocumentController()
                    .CompletePendingDirtyDecision(engine, DirtyDecisionAction::Cancel)
                    .IsOk());
    domain.AdvanceLighting();
    EXPECT_EQ(domain.SceneEdit().DocumentGeneration(), generation);
    EXPECT_FALSE(bake.HasWork());

    ecs::World targetWorld;
    scene::World targetScene{targetWorld};
    const auto target = targetScene.CreateEntity().Unwrap();
    ASSERT_TRUE(targetWorld.AddComponent<scene::ReflectionProbe>(target).IsOk());
    scene::Serializer serializer{domain.Reflection()->Types()};
    auto bytes = serializer.Save(targetScene);
    ASSERT_TRUE(bytes.IsOk());
    const auto path = directory->Subpath("Opened.ductscene");
    ASSERT_TRUE(io::WriteBinaryFileAtomic(path, bytes.Unwrap()).IsOk());
    SceneDocumentController controller{{.documents = &domain.Documents(),
                                        .sceneWorld = &scene,
                                        .serializer = &serializer,
                                        .commandStack = &domain.EditContext().commandStack,
                                        .sceneEdit = &domain.SceneEdit(),
                                        .binding = &domain.SceneBinding(),
                                        .projectSession = &domain.ProjectSession(),
                                        .projectAssets = &domain.ProjectAssets()}};
    auto opened = controller.OpenScene(path, OpenSceneDirtyPolicy::ReplaceDirty);
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_NE(domain.Documents().GetActiveDocument(), originalDocument);
    EXPECT_EQ(domain.SceneEdit().DocumentGeneration(), generation + 1);
    EXPECT_EQ(domain.EditContext().commandStack.SourceEditSequence(), 0U);
    domain.AdvanceLighting();
    EXPECT_EQ(bake.Status().phase, LightingBakePhase::Idle);
    EXPECT_FALSE(bake.HasWork());
    EXPECT_EQ(bake.Capture(), nullptr);
}

TEST_F(LightingClear, RegisteredSessionCommandsRemainUsableDuringPlayAndSimulate) {
    struct Control final : app::IApplicationControl {
        void RequestQuit() override {}
        auto RequestPlaySession(app::PlaySessionAction) -> Result<void> override {
            return Result<void>::Ok();
        }
        auto TakePlaySessionError() -> std::optional<Error> override { return {}; }
        void ReleaseGameInput() noexcept override {}
        auto GetFrameTiming() const noexcept -> std::optional<app::FrameTiming> override {
            return {};
        }
        auto GetGpuFrameTiming() const noexcept -> const app::GpuFrameTiming& override {
            return gpu;
        }
        auto GetCpuScopeTiming() const noexcept
            -> std::optional<app::CpuScopeFrameTiming> override {
            return {};
        }
        void SetCpuScopeRecordingEnabled(bool) noexcept override {}
        app::GpuFrameTiming gpu;
    } control;
    AddProbe();
    ASSERT_NO_FATAL_FAILURE(OpenProjectScene());
    auto* document = dynamic_cast<SceneDocument*>(domain.Documents().GetActiveDocument());
    ASSERT_NE(document, nullptr);
    auto& bake = *domain.Lighting();
    ecs::World playWorld;
    scene::World playScene{playWorld};
    engine.applicationControl = &control;
    ASSERT_TRUE(domain.SynchronizePlaySession(engine).IsOk());
    for (auto mode : {PlayMode::Play, PlayMode::Simulate}) {
        SCOPED_TRACE(static_cast<int>(mode));
        ASSERT_TRUE(Execute("duct.command.scene.lighting.bake").IsOk());
        domain.AdvanceLighting();
        ASSERT_TRUE(bake.HasWork());
        ASSERT_TRUE(domain.RequestPlayMode(mode).IsOk());
        EXPECT_TRUE(Availability("duct.command.scene.lighting.cancel").executable);
        EXPECT_TRUE(Availability("duct.command.scene.lighting.auto").executable);
        EXPECT_EQ(Availability("duct.command.scene.lighting.bake").reason, "Stop Play first");
        EXPECT_EQ(Availability("duct.command.scene.lighting.preview").reason, "Stop Play first");
        engine.playWorld = app::PlayWorldView{.sceneWorld = std::cref(playScene)};
        ASSERT_TRUE(domain.SynchronizePlaySession(engine).IsOk());
        ASSERT_EQ(domain.CurrentPlayMode(), mode);
        const auto sequence = document->CommandStack().EditSequence();
        EXPECT_EQ(ClearAvailability().reason, "Stop Play first");
        ASSERT_TRUE(Execute("duct.command.scene.lighting.auto").IsOk());
        EXPECT_TRUE(bake.AutoPreview());
        ASSERT_TRUE(Execute("duct.command.scene.lighting.auto").IsOk());
        EXPECT_FALSE(bake.AutoPreview());
        EXPECT_TRUE(Availability("duct.command.scene.lighting.cancel").executable);
        ASSERT_TRUE(Execute("duct.command.scene.lighting.cancel").IsOk());
        ASSERT_TRUE(bake.Poll().IsOk());
        EXPECT_FALSE(bake.HasWork());
        EXPECT_EQ(bake.Status().phase, LightingBakePhase::Cancelled);
        EXPECT_EQ(document->CommandStack().EditSequence(), sequence);
        ASSERT_TRUE(domain.RequestPlayMode(PlayMode::Edit).IsOk());
        engine.playWorld.reset();
        ASSERT_TRUE(domain.SynchronizePlaySession(engine).IsOk());
    }
    engine.applicationControl = nullptr;
}

TEST_F(LightingClear, ExternalSceneCannotStartPersistentBake) {
    AddProbe();
    domain.AdvanceLighting();
    auto* document = dynamic_cast<SceneDocument*>(domain.Documents().GetActiveDocument());
    ASSERT_NE(document, nullptr);
    ASSERT_TRUE(document->SaveAs(directory->Subpath("External.ductscene")).IsOk());
    const auto availability = Availability("duct.command.scene.lighting.bake");
    EXPECT_FALSE(availability.executable);
    EXPECT_EQ(availability.reason, "Save the scene in this project first");
    EXPECT_TRUE(Execute("duct.command.scene.lighting.bake").IsOk());
    EXPECT_FALSE(domain.Lighting()->HasWork());
}

TEST_F(LightingClear, PreviewNeedsNoSavedIdentityAndCannotOverlapWork) {
    EXPECT_EQ(Availability("duct.command.scene.lighting.preview").reason,
              "No reflection probes in this scene");
    AddProbe();
    domain.AdvanceLighting();
    EXPECT_TRUE(Availability("duct.command.scene.lighting.preview").executable);
    ASSERT_TRUE(Execute("duct.command.scene.lighting.preview").IsOk());
    EXPECT_EQ(Availability("duct.command.scene.lighting.preview").reason, "Cancel the bake first");
    domain.AdvanceLighting();
    EXPECT_NE(domain.Lighting()->Capture(), nullptr);
    domain.Lighting()->Cancel();
}

TEST_F(LightingClear, StaticReceiverAdmitsMemoryBakeWithoutProbeOrProject) {
    const auto entity = scene.CreateEntity().Unwrap();
    auto& mesh = world.AddComponent<scene::MeshRenderer>(entity).Unwrap().get();
    mesh.meshRef.assetId = {0x42, 1};
    mesh.mobility = scene::MeshMobility::Static;
    EXPECT_TRUE(Availability("duct.command.scene.lighting.bake").executable);
    EXPECT_FALSE(Availability("duct.command.scene.lighting.preview").executable);
    mesh.visible = false;
    EXPECT_FALSE(Availability("duct.command.scene.lighting.bake").executable);
}

TEST_F(LightingClear, ForcedHardwareStopsAtCapabilityOrAdmissionFailureWithoutTryingSoftware) {
    constexpr core::AssetId asset{0x6611, 1};
    constexpr core::ArtifactId artifact{0x6611, 2};
    const auto meshBytes = resource::WriteMeshToBytes(
        resource::MeshResource{{{.position = {0, 0, 0}, .normal = {0, 0, 1}, .texCoord1 = {0, 0}},
                                {.position = {1, 0, 0}, .normal = {0, 0, 1}, .texCoord1 = {1, 0}},
                                {.position = {0, 1, 0}, .normal = {0, 0, 1}, .texCoord1 = {0, 1}}},
                               {0, 1, 2}});
    ASSERT_TRUE(meshBytes.IsOk());
    ASSERT_TRUE(
        io::WriteBinaryFileAtomic(directory->Subpath("receiver.ductmesh"), meshBytes.Unwrap())
            .IsOk());
    ASSERT_TRUE(
        resources.vfs.Mount({.virtualRoot = "/ray-capability", .physicalRoot = directory->Path()})
            .IsOk());
    ASSERT_TRUE(resources.assets
                    .RegisterAsset(asset, "/ray-capability/receiver.ductmesh",
                                   resource::Traits<resource::MeshResource>::GetTypeHash(),
                                   artifact)
                    .IsOk());
    const auto entity = scene.CreateEntity().Unwrap();
    auto& mesh = world.AddComponent<scene::MeshRenderer>(entity).Unwrap().get();
    mesh.meshRef.assetId = asset;
    mesh.mobility = scene::MeshMobility::Static;
    auto* document = dynamic_cast<SceneDocument*>(domain.Documents().GetActiveDocument());
    ASSERT_NE(document, nullptr);
    const LightingBakeRequest request{
        .world = &scene,
        .document = document,
        .documentGeneration = [&] { return domain.SceneEdit().DocumentGeneration(); },
        .mode = LightingBakeMode::LightmapsOnly,
        .rayBakeBackend = RayBakeBackendPreference::Hardware};
    auto& bake = *domain.Lighting();
    const auto count = device.GetMockBufferCount();
    device.SetBufferDeviceAddressSupport(true);
    const auto unsupported = bake.Request(request);
    ASSERT_TRUE(unsupported.IsErr());
    EXPECT_NE(unsupported.GetError().Message().find("requires inline ray query"),
              std::string::npos);
    EXPECT_FALSE(bake.HasWork());
    EXPECT_EQ(device.GetMockBufferCount(), count);

    device.SetInlineRayQuerySupport(true);
    auto limits = device.GetFeatureProfile().limits;
    limits.maxStorageBufferRange = 64ULL * 1024 * 1024;
    limits.maxAccelerationStructureInstanceCount = 0;
    device.SetDeviceLimits(limits);
    ASSERT_TRUE(bake.Request(request).IsOk());
    ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
    const auto admitted = bake.Poll();
    ASSERT_TRUE(admitted.IsErr());
    EXPECT_NE(admitted.GetError().Message().find("Hardware Lightmap exceeds the device instance"),
              std::string::npos);
    EXPECT_FALSE(bake.HasWork());
    EXPECT_EQ(device.GetMockBufferCount(), count);

    device.SetInlineRayQuerySupport(false);
    auto automatic = request;
    automatic.rayBakeBackend = RayBakeBackendPreference::Auto;
    ASSERT_TRUE(bake.Request(automatic).IsOk());
    ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
    const auto software = bake.Poll();
    ASSERT_TRUE(software.IsOk()) << FormatError(software.GetError());
    EXPECT_TRUE(bake.HasWork());
    bake.Cancel();
    ASSERT_TRUE(bake.Poll().IsOk());
    EXPECT_FALSE(bake.HasWork());
}

TEST_F(LightingClear, MergedAtlasLimitFailsBeforeAnyCapture) {
    auto limits = device.GetFeatureProfile().limits;
    limits.maxTexture2DDimension = 128;
    device.SetDeviceLimits(limits);
    // Each one-core grid has 27 geometry samples: 7 columns x 4 rows, i.e. 112x96.
    // Both fit separately; stacking the two creates a 112x192 geometry atlas.
    for (int i = 0; i < 2; ++i) {
        const auto entity = scene.CreateEntity().Unwrap();
        ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(entity).IsOk());
    }
    domain.AdvanceLighting();
    auto* document = dynamic_cast<SceneDocument*>(domain.Documents().GetActiveDocument());
    ASSERT_NE(document, nullptr);
    auto result = domain.Lighting()->Request(
        {.world = &scene,
         .document = document,
         .documentGeneration = [&] { return domain.SceneEdit().DocumentGeneration(); },
         .mode = duct::editor::LightingBakeMode::Preview});
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("geometry atlas 112x192 exceeds limit 128"),
              std::string::npos);
    EXPECT_EQ(domain.Lighting()->Capture(), nullptr);
}

TEST_F(LightingClear, ProductAtlasLimitAppliesEvenOnALargerDevice) {
    auto limits = device.GetFeatureProfile().limits;
    limits.maxTexture2DDimension = 32768;
    device.SetDeviceLimits(limits);
    for (int i = 0; i < 2; ++i) {
        const auto entity = scene.CreateEntity().Unwrap();
        ASSERT_TRUE(scene.SetTransform(entity, {.scale = {32768, 1, 1}}).IsOk());
        ASSERT_TRUE(world
                        .AddComponent<scene::IrradianceVolume>(
                            entity, scene::IrradianceVolume{.spacing = 1})
                        .IsOk());
    }
    domain.AdvanceLighting();
    auto* document = dynamic_cast<SceneDocument*>(domain.Documents().GetActiveDocument());
    auto result = domain.Lighting()->Request(
        {.world = &scene, .document = document, .documentGeneration = [&] {
             return domain.SceneEdit().DocumentGeneration();
         }});
    ASSERT_TRUE(result.IsErr());
    // 294930 geometry samples/member; 666x443 tiles/member, 16x24 pixels/tile.
    EXPECT_NE(result.GetError().Message().find("geometry atlas 10656x21264 exceeds limit 16384"),
              std::string::npos);
    EXPECT_EQ(domain.Lighting()->Capture(), nullptr);
}

TEST_F(LightingClear, ProjectSceneWithoutIdentityStillAllowsAutomaticMemoryPreview) {
    const auto id = *scene.GetSceneId(AddProbe());
    ASSERT_NO_FATAL_FAILURE(OpenProjectScene(false));
    EXPECT_FALSE(Availability("duct.command.scene.lighting.bake").executable);
    EXPECT_EQ(Availability("duct.command.scene.lighting.bake").reason,
              "Save the scene in this project first");
    domain.Lighting()->SetAutoPreview(true);
    auto transform = *world.TryGetComponent<scene::Transform>(*scene.FindBySceneId(id));
    transform.position.x += .1F;
    ASSERT_TRUE(scene.SetTransform(*scene.FindBySceneId(id), transform).IsOk());
    ASSERT_TRUE(domain.SceneEdit().RenameEntity(id, "Preview only").IsOk());
    domain.AdvanceLighting();
    EXPECT_EQ(domain.Lighting()->Status().phase, LightingBakePhase::Capturing);
    EXPECT_NE(domain.Lighting()->Capture(), nullptr);
    domain.Lighting()->Cancel();
}

TEST_F(LightingClear, SavedSceneWaitsForRegistrationBeforeStartingPersistentBake) {
    AddProbe();
    ASSERT_NO_FATAL_FAILURE(OpenProjectScene(false));
    auto* document = dynamic_cast<SceneDocument*>(domain.Documents().GetActiveDocument());
    ASSERT_NE(document, nullptr);
    ASSERT_TRUE(document->Save().IsOk());
    ASSERT_TRUE(domain.ProjectAssets().IsScanning());
    domain.AdvanceLighting(); // Observe the newly assigned Scene identity before accepting Bake.
    EXPECT_EQ(Availability("duct.command.scene.lighting.bake").reason,
              "Waiting for scene registration");
    domain.Lighting()->Bake();
    domain.AdvanceLighting();
    EXPECT_EQ(domain.Lighting()->Status().phase, LightingBakePhase::Queued);
    EXPECT_EQ(domain.Lighting()->Capture(), nullptr);
    ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
    ASSERT_TRUE(domain.ProjectAssets().Poll().IsOk());
    EXPECT_FALSE(Availability("duct.command.scene.lighting.bake").executable);
    EXPECT_EQ(Availability("duct.command.scene.lighting.bake").reason, "Cancel the bake first");
    domain.AdvanceLighting();
    EXPECT_EQ(domain.Lighting()->Status().phase, LightingBakePhase::Capturing);
    domain.Lighting()->Cancel();
}

TEST_F(LightingClear, RegistrationFailureEndsPendingBakeBeforeCaptureWithItsRootError) {
    AddProbe();
    ASSERT_NO_FATAL_FAILURE(OpenProjectScene(false));
    auto* document = dynamic_cast<SceneDocument*>(domain.Documents().GetActiveDocument());
    ASSERT_NE(document, nullptr);
    const auto invalidRecord = directory->Subpath(".duct/trash") /
                               core::FormatGuid(core::GenerateAssetIdV4()) / "record.json";
    ASSERT_TRUE(io::WriteTextFileAtomic(invalidRecord, "invalid trash record").IsOk());
    ASSERT_TRUE(document->Save().IsOk());
    domain.AdvanceLighting();
    domain.Lighting()->Bake();
    domain.AdvanceLighting();
    ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
    auto adopted = domain.ProjectAssets().Poll();
    ASSERT_TRUE(adopted.IsErr());
    const auto& receipt = domain.ProjectAssets().OperationReceipt();
    ASSERT_TRUE(receipt.catalogError.has_value());
    const auto root = std::string(receipt.catalogError->Message());
    EXPECT_FALSE(Availability("duct.command.scene.lighting.bake").executable);
    EXPECT_EQ(Availability("duct.command.scene.lighting.bake").reason, "Cancel the bake first");
    domain.AdvanceLighting();
    EXPECT_EQ(Availability("duct.command.scene.lighting.bake").reason, "Scene registration failed");
    EXPECT_EQ(domain.Lighting()->Status().phase, LightingBakePhase::Failed);
    EXPECT_EQ(domain.Lighting()->Status().diagnostic, root);
    EXPECT_EQ(domain.Lighting()->Capture(), nullptr);
    EXPECT_FALSE(domain.Lighting()->HasWork());
}

TEST_F(LightingClear, RegisteredCommandReportsNoResultsAndActiveBakeReasons) {
    EXPECT_FALSE(ClearAvailability().executable);
    EXPECT_EQ(ClearAvailability().reason, "No baked lighting in this scene");
    AddProbe();
    domain.AdvanceLighting();
    domain.Lighting()->Bake();
    EXPECT_FALSE(ClearAvailability().executable);
    EXPECT_EQ(ClearAvailability().reason, "Cancel the bake first");
    EXPECT_TRUE(Execute("duct.command.scene.lighting.clear").IsOk());
    EXPECT_TRUE(domain.Lighting()->Clear().IsErr());
    EXPECT_EQ(domain.EditContext().commandStack.GetHistoryCount(), 0U);
    domain.Lighting()->Cancel();
    EXPECT_EQ(ClearAvailability().reason, "No baked lighting in this scene");
}
TEST_F(LightingClear, ActivePreviewRejectsEveryManualBakeEntry) {
    AddProbe();
    domain.AdvanceLighting();
    ASSERT_TRUE(Execute("duct.command.scene.lighting.preview").IsOk());
    domain.AdvanceLighting();
    auto& lighting = *domain.Lighting();
    auto* const capture = lighting.Capture();
    ASSERT_NE(capture, nullptr);
    for (const auto name :
         {"duct.command.scene.lighting.bake", "duct.command.scene.lighting.bake_lightmaps",
          "duct.command.scene.lighting.rebuild_all", "duct.command.scene.lighting.preview",
          "duct.command.scene.lighting.clear"}) {
        EXPECT_EQ(Availability(name).reason, "Cancel the bake first") << name;
        EXPECT_FALSE(Availability(name).executable) << name;
        ASSERT_TRUE(Execute(name).IsOk());
    }
    EXPECT_TRUE(Availability("duct.command.scene.lighting.cancel").executable);
    EXPECT_TRUE(Availability("duct.command.scene.lighting.auto").executable);
    lighting.Bake();
    lighting.BakeLightmapsOnly();
    lighting.RebuildAll();
    lighting.Preview();
    EXPECT_TRUE(lighting.Clear().IsErr());
    domain.AdvanceLighting();
    EXPECT_EQ(lighting.Capture(), capture);
    EXPECT_EQ(lighting.Status().phase, LightingBakePhase::Capturing);
    lighting.Cancel();
}

TEST_F(LightingClear, ReopenedLinkedVolumesWithoutBakeRecipesAreNotFresh) {
    ASSERT_TRUE(resources.vfs.Mount({.virtualRoot = "/lighting", .physicalRoot = directory->Path()})
                    .IsOk());
    std::array<core::SceneEntityId, 2> ids;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto entity = scene.CreateEntity().Unwrap();
        ids[i] = *scene.GetSceneId(entity);
        const float x = 3.0F * static_cast<float>(i);
        ASSERT_TRUE(scene.SetTransform(entity, {.position = {x, 0, 0}, .scale = {2, 2, 2}}).IsOk());
        auto data = tests::MakeUniformIrradianceVolume(
            ids[i], resource::MakeIrradianceGrid({{x - 1, -1, -1}, {x + 1, 1, 1}}, 2).Unwrap());
        const auto path = "/lighting/reopen/" + std::to_string(i);
        const core::AssetId asset{0x4512, i + 201};
        const auto bytes = resource::WriteIrradianceVolumeToBytes(
            resource::IrradianceVolumeResource{std::move(data)});
        ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
        ASSERT_TRUE(io::WriteBinaryFileAtomic(directory->Subpath("reopen/" + std::to_string(i)),
                                              bytes.Unwrap())
                        .IsOk());
        ASSERT_TRUE(
            resources.assets
                .RegisterAsset(asset, path,
                               resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
                .IsOk());
        world.AddComponent<scene::IrradianceVolume>(entity).Unwrap().get().irradiance.assetId =
            asset;
    }
    // Use the actual save/load and active-document replacement, not a copied Ref or preview.
    ASSERT_NO_FATAL_FAILURE(OpenProjectScene());
    domain.DocumentController().AcquireSceneResources(scene);
    for (unsigned frame = 0; frame < 3; ++frame) {
        SCOPED_TRACE(frame);
        domain.AdvanceLighting();
        for (const auto id : ids)
            EXPECT_EQ(domain.Lighting()->VolumeState(id).validity,
                      LightingProbeValidity::OutOfDate);
        EXPECT_FALSE(domain.Lighting()->HasWork());
    }
}

TEST_F(LightingClear, IrradianceInspectorCountsInvalidProbeDataAndClearRestoresNotBaked) {
    const auto entity = scene.CreateEntity().Unwrap();
    const auto id = *scene.GetSceneId(entity);
    ASSERT_TRUE(scene.SetTransform(entity, {.scale = {6, 2, 2}}).IsOk());
    auto& volume = world.AddComponent<scene::IrradianceVolume>(entity).Unwrap().get();
    auto data = tests::MakeUniformIrradianceVolume(
        id, resource::MakeIrradianceGrid({{-3, -1, -1}, {3, 1, 1}}, 2).Unwrap(), {1, 2, 3});
    // Neither the invalid boundary samples nor atlas padding belong to the authored probe count.
    for (std::size_t offset : {6U, 14U})
        data.probeData[offset] = data.probeData[offset + 1] = std::byte{0};
    const auto invalid = data.grid.SkyIndex(1) * 8 + 6;
    data.probeData[invalid] = data.probeData[invalid + 1] = std::byte{0};
    const core::AssetId asset{0x4512, 101};
    ASSERT_TRUE(resources.resources
                    .RegisterLoaded("/lighting/invalid_counts",
                                    resource::IrradianceVolumeResource{std::move(data)})
                    .IsOk());
    ASSERT_TRUE(
        resources.assets
            .RegisterAsset(asset, "/lighting/invalid_counts",
                           resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
            .IsOk());
    volume.irradiance.assetId = asset;
    domain.AdvanceLighting();
    auto& bake = *domain.Lighting();
    EXPECT_EQ(bake.VolumeState(id).invalidProbes, 1U);
    EXPECT_EQ(bake.VolumeText(id), "Out of date");
    volume.spacing = 3;
    domain.AdvanceLighting();
    EXPECT_EQ(bake.VolumeText(id), "Out of date");
    EXPECT_EQ(bake.StatusText(), "GI out of date");
    ASSERT_TRUE(Execute("duct.command.scene.lighting.clear").IsOk());
    domain.AdvanceLighting();
    EXPECT_EQ(bake.VolumeText(id), "Not baked");
}

TEST_F(LightingClear, SavedGlobalAndLocalVolumesAreAdmittedAsOneBake) {
    const auto a = scene.CreateEntity().Unwrap(), b = scene.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(a).IsOk());
    ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(b).IsOk());
    ASSERT_NO_FATAL_FAILURE(OpenProjectScene());
    EXPECT_TRUE(domain.BakeAvailability().executable) << domain.BakeAvailability().reason;
}

TEST_F(LightingClear, IrradianceVolumesAdmitTogetherAndClearBothKindsInOneUndo) {
    const auto volumeEntity = scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.SetName(volumeEntity, "Hall volume").IsOk());
    ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(volumeEntity).IsOk());
    domain.AdvanceLighting();
    EXPECT_EQ(domain.BakeAvailability().reason, "Save the scene first");
    EXPECT_EQ(domain.Lighting()->StatusText(), "GI not baked");
    const auto second = scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.SetName(second, "Side volume").IsOk());
    ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(second).IsOk());
    const auto conflict = domain.BakeAvailability();
    EXPECT_FALSE(conflict.executable);
    EXPECT_EQ(conflict.reason, "Save the scene first");
    const std::array descriptions{
        CommandMenuDescription{"Bake", "duct.command.scene.lighting.bake"}};
    auto menu = BuildCommandMenu(descriptions, domain.Commands(), domain.Bindings(), {});
    ASSERT_TRUE(menu.IsOk());
    auto movedMenu = std::move(menu).Unwrap();
    ASSERT_EQ(movedMenu.items.size(), 1U);
    EXPECT_EQ(movedMenu.items[0].disabledReason, "Save the scene first");
    ASSERT_TRUE(world.RemoveComponent<scene::IrradianceVolume>(second).IsOk());
    ASSERT_TRUE(scene.SetTransform(volumeEntity, {.scale = {100, 100, 100}}).IsOk());
    domain.AdvanceLighting();
    EXPECT_FALSE(domain.BakeAvailability().executable);
    EXPECT_EQ(domain.BakeAvailability().reason, "Save the scene first");
    ASSERT_TRUE(Availability("duct.command.scene.lighting.preview").executable);
    ASSERT_TRUE(Execute("duct.command.scene.lighting.preview").IsOk());
    domain.AdvanceLighting();
    EXPECT_EQ(domain.Lighting()->Status().phase, LightingBakePhase::Failed);
    EXPECT_NE(domain.Lighting()->Status().diagnostic.find("32,768"), std::string::npos);
    ASSERT_TRUE(scene.SetTransform(volumeEntity, {}).IsOk());
    // Association/Clear are derived edits even when a single entity carries both components.
    const core::AssetId gi{0x4512, 2}, reflection{0x4512, 3};
    world.TryGetComponent<scene::IrradianceVolume>(volumeEntity)->irradiance.assetId = gi;
    world.AddComponent<scene::ReflectionProbe>(volumeEntity).Unwrap().get().reflection.assetId =
        reflection;
    domain.AdvanceLighting();
    const auto sourceSequence = domain.EditContext().commandStack.SourceEditSequence();
    ASSERT_TRUE(ClearAvailability().executable);
    ASSERT_TRUE(Execute("duct.command.scene.lighting.clear").IsOk());
    EXPECT_TRUE(world.TryGetComponent<scene::IrradianceVolume>(volumeEntity)->irradiance.IsNull());
    EXPECT_TRUE(world.TryGetComponent<scene::ReflectionProbe>(volumeEntity)->reflection.IsNull());
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);
    ASSERT_TRUE(Execute("duct.command.edit.undo").IsOk());
    EXPECT_EQ(world.TryGetComponent<scene::IrradianceVolume>(volumeEntity)->irradiance.assetId, gi);
    EXPECT_EQ(world.TryGetComponent<scene::ReflectionProbe>(volumeEntity)->reflection.assetId,
              reflection);
    domain.AdvanceLighting();
    EXPECT_EQ(domain.EditContext().commandStack.SourceEditSequence(), sourceSequence);
    EXPECT_FALSE(domain.Lighting()->HasWork());
}

} // namespace
} // namespace duct::editor
