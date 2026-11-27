#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/product/editor_lighting_bake_inputs.h"
#include "editor-app/app/product/editor_lightmap_scene.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/product/interaction/editor_scene_interaction_session.h"
#include "editor-app/app/product/interaction/editor_selection_controller.h"
#include "editor-app/app/render/editor_thumbnail_preview.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_binding.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/document/editor_scene_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_file_io.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "engine/application/gpu_frame_timer.h"
#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/config/engine_config.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/core/log/recent_log.h"
#include "engine/core/math/color.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/packing.h"
#include "engine/core/math/projection.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/overlays/editor_selection_outline.h"
#include "engine/rendering/overlays/world_line_overlay.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward/local_shadow_atlas.h"
#include "engine/rendering/pipelines/forward/scene_view_normal.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/postprocess/exposure_pass.h"
#include "engine/rendering/postprocess/post_chain.h"
#include "engine/rendering/postprocess/tonemap_pass.h"
#include "engine/rendering/render_assets/environment/cube_radiance.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/render_runtime/hdr_cube_capture.h"
#include "engine/rendering/render_runtime/ray_bake_gpu_scene.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/render_runtime/render_view_request.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/scene_renderer.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/mesh_artifact.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/lightmap_codec.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/ui/editor_documents/delete_entity_command.h"
#include "engine/ui/editor_documents/rename_entity_command.h"
#include "engine/ui/editor_documents/set_transform_command.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "irradiance_product_frame.h"
#include "irradiance_scene_evidence.h"
#include "runtime-app/runtime_project_scene.h"
#include "tests/integration/rendering/forward/csm_quality_evidence.h"
#include "tests/shared/irradiance_volume_fixture.h"
#include "tests/shared/normal_transform_gltf.h"
#include "tests/shared/reflection_probe_fixture.h"
#include "tests/shared/rendering/forward_gpu_scene.h"
#include "tests/shared/rendering/gpu_failure_evidence.h"
#include "tests/shared/rendering/gpu_test_helpers.h"
#include "tests/shared/rendering/presentation_clear_frame.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"
#include "tests/shared/rendering/rhi_resource_test_context.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_importer/mesh_import.h"
#include "tools/asset_manifest_io/asset_manifest_json.h"
#include "tools/texture_codec/texture_codec.h"
#include <cstdlib>

#include <gtest/gtest.h>

#include "shaders/src/common/irradiance_bake_parameters.inc"
#include <algorithm>
#include <array>

#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#ifndef DUCT_SHADER_DIR
#define DUCT_SHADER_DIR ""
#endif

#include "forward_bake_fixture.h"

namespace duct::tests::rendering::forward_fixture {

class ForwardIrradianceUniformSky : public ForwardIrradianceIsolation {
  protected:
    void SetUp() override {
        ForwardIrradianceIsolation::SetUp();
        if (::testing::Test::HasFatalFailure())
            return;
        std::vector<duct::ecs::EntityHandle> remove;
        scene.world.ForEachEntityWith<const duct::scene::MeshRenderer>(
            [&](auto entity, const auto&) { remove.push_back(entity); });
        scene.world.ForEachEntityWith<const duct::scene::ReflectionProbe>(
            [&](auto entity, const auto&) { remove.push_back(entity); });
        scene.world.ForEachEntityWith<const duct::scene::DirectionalLight>(
            [&](auto entity, const auto&) { remove.push_back(entity); });
        for (auto entity : remove)
            ASSERT_TRUE(scene.scene.DestroyEntity(entity).IsOk());
        probeEntities.clear();
        scene.world.ForEachEntityWith<duct::scene::IrradianceVolume>(
            [&](auto entity, auto& volume) {
                volume.spacing = 2;
                EXPECT_TRUE(scene.scene.SetTransform(entity, {.scale = {4, 4, 4}}).IsOk());
            });
        scene.world.TryGetComponent<duct::scene::EnvironmentComponent>(environmentEntity)
            ->environment = {.assetId = environments[1]};
    }
};

TEST_F(ForwardIrradianceUniformSky, FitBoundsExteriorRoofPreservesGlobalDiffuseIrradiance) {
    using namespace duct;
    std::vector<StaticMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    for (const auto& [lo, hi] : {std::pair{float3{-3.3F, -.3F, -3.3F}, float3{-3, 3.3F, 3.3F}},
                                 {{3, -.3F, -3.3F}, {3.3F, 3.3F, 3.3F}},
                                 {{-3.3F, -.3F, -3.3F}, {3.3F, 0, 3.3F}},
                                 {{-3.3F, 3, -3.3F}, {3.3F, 3.3F, 3.3F}},
                                 {{-3.3F, -.3F, -3.3F}, {3.3F, 3.3F, -3}},
                                 {{-3.3F, -.3F, 3}, {3.3F, 3.3F, 3.3F}},
                                 {{-2.8F, 3.3F, -2.8F}, {-2.5F, 3.7F, -2.5F}}})
        AddSlab(vertices, indices, lo, hi);
    // A roof feature keeps the main exterior roof inside the true building AABB after bias.
    // A flat face exactly at the AABB maximum would use global irradiance even before this fix.
    MeshResource building{std::move(vertices), std::move(indices),
                          std::vector<MeshResource::SubMesh>{{0, 7 * 6 * 6, 0}}};
    const auto bounds = building.GetBoundingBox();
    const AssetId mesh{0x9163, 20}, sky{0x9163, 21}, material{0x9163, 22};
    RegisterRayMesh(mesh, std::move(building));
    RegisterMaterial(scene.resources, scene.assets, material, "/fit_roof/material", {1, 1, 1, 1},
                     MaterialAlphaMode::Opaque);
    AddRenderable(scene.scene, scene.world, mesh, material, 0);
    resourceEdits.SetActiveDocument(document.get());
    scene::ComputeWorldTransforms(scene.world).OnUpdate();
    scene.world.ForEachEntityWith<scene::IrradianceVolume>([&](auto entity, auto&) {
        const auto id = scene.scene.GetSceneId(entity);
        ASSERT_TRUE(id.has_value());
        ASSERT_TRUE(resourceEdits.FitIrradianceVolume(*id, bounds).IsOk());
    });
    resource::EnvironmentResourceDesc environment;
    environment.envCubemapSize = environment.irradianceSize = environment.prefilterSize = 1;
    environment.envCubemapMipLevels = environment.prefilterMipLevels = 1;
    const auto append = [](auto& bytes, float value) {
        const auto bits = math::FloatToHalfBits(value);
        bytes.push_back(static_cast<std::byte>(bits & 255));
        bytes.push_back(static_cast<std::byte>(bits >> 8));
    };
    for (int face = 0; face < 6; ++face)
        for (float value : {4.0F, 6.0F, 10.0F, 1.0F}) {
            append(environment.envCubemapPixels, value);
            append(environment.irradiancePixels, value == 1 ? 1 : value * math::kPi);
            append(environment.prefilterPixels, value == 1 ? 1.0F : 0.0F);
        }
    auto resource = resource::CreateEnvironmentResource(std::move(environment));
    ASSERT_TRUE(resource.IsOk());
    ASSERT_TRUE(
        scene.resources.RegisterLoaded("/fit_roof/sky", std::move(resource).Unwrap()).IsOk());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(sky, "/fit_roof/sky",
                                   resource::Traits<resource::EnvironmentResource>::GetTypeHash())
                    .IsOk());
    scene.world.TryGetComponent<scene::EnvironmentComponent>(environmentEntity)->environment = {
        .assetId = sky};
    const auto global = Wall(3, {}, {0, 6.5F, 0});
    ASSERT_TRUE(global.IsOk()) << FormatError(global.GetError());
    Request();
    ASSERT_FALSE(::testing::Test::HasFatalFailure());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);
    while (bake->Status().phase != editor::LightingBakePhase::Complete &&
           std::chrono::steady_clock::now() < deadline) {
        ASSERT_TRUE(bake->Poll().IsOk());
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    }
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Complete);
    const auto baked = Wall(3, bake->IrradianceForFrame(), {0, 6.5F, 0});
    ASSERT_TRUE(baked.IsOk()) << FormatError(baked.GetError());
    const auto mean = [](const auto& pixels) {
        double total = 0;
        for (std::uint32_t y = 32; y < 96; ++y)
            for (std::uint32_t x = 32; x < 96; ++x) {
                const auto p = pixels[y * kWallPixels + x];
                total += .2126 * p.x + .7152 * p.y + .0722 * p.z;
            }
        return total / (64 * 64);
    };
    ASSERT_GT(mean(global.Unwrap()), .01);
    const auto ratio = mean(baked.Unwrap()) / mean(global.Unwrap());
    std::printf("[FIT_ROOF_DIFFUSE] global=%.9g baked=%.9g ratio=%.9g\n", mean(global.Unwrap()),
                mean(baked.Unwrap()), ratio);
    EXPECT_GE(ratio, .95);
    EXPECT_LE(ratio, 1.05);
}

TEST_F(ForwardIrradianceUniformSky, FullBakePreservesUniformSkyThroughAtlasSurfaceAndPreview) {
    using namespace duct;
    Request();
    ASSERT_FALSE(::testing::Test::HasFatalFailure());
    std::array<editor::IrradiancePreview, 2> results;
    std::set<editor::LightingBakeStage> stages;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(2);
    while (bake->Status().phase != editor::LightingBakePhase::Complete &&
           std::chrono::steady_clock::now() < deadline) {
        ASSERT_TRUE(bake->Poll().IsOk());
        const auto& status = bake->Status();
        stages.insert(status.stage);
        if (!results[0] && status.stage == editor::LightingBakeStage::IrradianceFinal)
            results[0] = bake->IrradianceForFrame();
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    }
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Complete);
    results[1] = bake->IrradianceForFrame();
    EXPECT_TRUE(stages.contains(editor::LightingBakeStage::IrradiancePreview));
    EXPECT_TRUE(stages.contains(editor::LightingBakeStage::IrradianceFinal));
    const auto halfAt = [](std::span<const std::byte> bytes, std::size_t offset) {
        return math::HalfBitsToFloat(
            static_cast<std::uint16_t>(std::to_integer<unsigned>(bytes[offset]) |
                                       (std::to_integer<unsigned>(bytes[offset + 1]) << 8)));
    };
    const std::array radiance{4.0F, 6.0F, 10.0F};
    core::SceneEntityId volumeId;
    for (std::size_t stage = 0; stage < results.size(); ++stage) {
        ASSERT_TRUE(results[stage]) << "Missing complete irradiance stage " << stage;
        auto loaded = scene.resources.Get(
            std::get<duct::resource::Handle<duct::resource::IrradianceVolumeResource>>(
                *results[stage]));
        ASSERT_TRUE(loaded.IsOk());
        const auto& data = loaded.Unwrap().get().GetDesc();
        volumeId = data.volumeId;
        ASSERT_EQ(data.grid.ProbeCount(), 8U);
        const auto layout = resource::MakeIrradianceAtlasLayout(8);
        float largestError = 0, largestOffset = 0;
        std::uint32_t invalid = 0;
        for (std::uint32_t probe = 0; probe < 8; ++probe) {
            invalid += halfAt(data.probeData, data.grid.SkyIndex(probe) * 8 + 6) == 0 ? 1U : 0U;
            for (std::size_t c = 0; c < 3; ++c)
                largestOffset = (std::max)(largestOffset,
                                           std::abs(halfAt(data.probeData,
                                                           data.grid.SkyIndex(probe) * 8 + c * 2)));
            for (std::uint32_t y = 0; y < 8; ++y)
                for (std::uint32_t x = 0; x < 8; ++x)
                    for (std::size_t c = 0; c < 3; ++c) {
                        const auto offset =
                            (((probe / layout.columns * 8 + y) * layout.columns * 8 +
                              probe % layout.columns * 8 + x) *
                                 4 +
                             c) *
                            2;
                        const float expected =
                            math::HalfBitsToFloat(math::FloatToHalfBits(radiance[c] * math::kPi));
                        largestError =
                            (std::max)(largestError,
                                       std::abs(halfAt(data.irradiance, offset) - expected) /
                                           expected);
                    }
        }
        EXPECT_EQ(invalid, 0U);
        EXPECT_FLOAT_EQ(largestOffset, 0);
        EXPECT_LT(largestError, .02F);
        std::printf("[UNIFORM_SKY] stage=%zu invalid=%u maxOffsetMeters=%.9g maxTexelError=%.9g\n",
                    stage, invalid, largestOffset, largestError);
    }
    // Add the receiver only after baking: the transport fixture has no geometry or sunlight.
    const AssetId meshId{0x9190, 1}, materialId{0x9190, 2};
    std::vector<StaticMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    AddFace(vertices, indices, {}, {1.5F, 0, 0}, {0, 0, -1.5F}, {0, 1, 0});
    RegisterRayMesh(meshId, MeshResource{std::move(vertices), std::move(indices),
                                         std::vector<MeshResource::SubMesh>{{0, 6, 0}}});
    RegisterMaterial(scene.resources, scene.assets, materialId, "/uniform_sky/white", {1, 1, 1, 1},
                     MaterialAlphaMode::Opaque);
    const auto receiver = scene.scene.CreateEntity().Unwrap();
    auto& renderer = scene.world.AddComponent<scene::MeshRenderer>(receiver).Unwrap().get();
    renderer.meshRef.assetId = meshId;
    renderer.materials.push_back({.assetId = materialId});
    const auto global = Wall(3, {}, {0, 1, 0});
    ASSERT_TRUE(global.IsOk()) << FormatError(global.GetError());
    const auto volume = Wall(3, results[1], {0, 1, 0});
    ASSERT_TRUE(volume.IsOk()) << FormatError(volume.GetError());
    float surfaceError = 0;
    for (std::uint32_t y = 40; y < 88; ++y)
        for (std::uint32_t x = 40; x < 88; ++x) {
            const auto a = global.Unwrap()[y * kWallPixels + x];
            const auto b = volume.Unwrap()[y * kWallPixels + x];
            for (const auto [expected, measured] : {std::pair{a.x, b.x}, {a.y, b.y}, {a.z, b.z}}) {
                ASSERT_GT(expected, 0);
                surfaceError = (std::max)(surfaceError, std::abs(measured - expected) / expected);
            }
        }
    EXPECT_LT(surfaceError, .02F);
    ASSERT_TRUE(scene.scene.DestroyEntity(receiver).IsOk());
    const auto preview = Wall(5, results[1], {-1, -1, 3}, volumeId);
    ASSERT_TRUE(preview.IsOk()) << FormatError(preview.GetError());
    const auto pixel = preview.Unwrap()[64 * kWallPixels + 64];
    const std::array measured{pixel.x, pixel.y, pixel.z};
    float previewError = 0;
    for (std::size_t c = 0; c < 3; ++c)
        previewError = (std::max)(previewError, std::abs(measured[c] - radiance[c]) / radiance[c]);
    EXPECT_LT(previewError, .02F);
    std::printf(
        "[UNIFORM_SKY] surfaceMaxError=%.9g preview=(%.9g,%.9g,%.9g) previewMaxError=%.9g\n",
        surfaceError, pixel.x, pixel.y, pixel.z, previewError);
}

class ForwardIrradianceThinWall : public ForwardIrradianceIsolation {
  protected:
    void MeasurePartition(bool requireDark, float requiredSpacing = 1);
    void SetProbeGrid(float spacing, float3 position, float3 extent) {
        scene.world.ForEachEntityWith<duct::scene::IrradianceVolume>([&](auto entity,
                                                                         auto& volume) {
            volume.spacing = spacing;
            EXPECT_TRUE(
                scene.scene.SetTransform(entity, {.position = position, .scale = extent}).IsOk());
        });
    }
    void SetUp() override {
        ForwardIrradianceIsolation::SetUp();
        if (::testing::Test::HasFatalFailure())
            return;
        std::vector<duct::ecs::EntityHandle> remove;
        scene.world.ForEachEntityWith<const duct::scene::MeshRenderer>(
            [&](auto entity, const auto&) { remove.push_back(entity); });
        scene.world.ForEachEntityWith<const duct::scene::ReflectionProbe>(
            [&](auto entity, const auto&) { remove.push_back(entity); });
        for (auto entity : remove)
            ASSERT_TRUE(scene.scene.DestroyEntity(entity).IsOk());
        probeEntities.clear();
        scene.world.ForEachEntityWith<duct::scene::DirectionalLight>(
            [](auto, auto& light) { light.intensity = 0; });
        scene.world.TryGetComponent<duct::scene::EnvironmentComponent>(environmentEntity)
            ->environment.assetId = environments[0];
        scene.world.ForEachEntityWith<duct::scene::IrradianceVolume>([&](auto entity, auto&) {
            EXPECT_TRUE(
                scene.scene.SetTransform(entity, {.position = {0, 1.5F, 0}, .scale = {12.1F, 3, 6}})
                    .IsOk());
        });
        std::vector<StaticMeshVertex> vertices;
        std::vector<std::uint32_t> indices;
        // Two sealed 6 x 3 x 6 m interiors; a solid 0.1 m partition, outer walls 0.3 m.
        for (const auto& [lo, hi] :
             {std::pair{float3{-6.35F, -.3F, -3.3F}, float3{-6.05F, 3.3F, 3.3F}},
              {{6.05F, -.3F, -3.3F}, {6.35F, 3.3F, 3.3F}},
              {{-6.35F, -.3F, -3.3F}, {6.35F, 0, 3.3F}},
              {{-6.35F, 3, -3.3F}, {6.35F, 3.3F, 3.3F}},
              {{-6.35F, -.3F, -3.3F}, {6.35F, 3.3F, -3}},
              {{-6.35F, -.3F, 3}, {6.35F, 3.3F, 3.3F}},
              {{-.05F, 0, -3}, {.05F, 3, 3}}})
            AddSlab(vertices, indices, lo, hi);
        RegisterRayMesh({0x9182, 1},
                        MeshResource{std::move(vertices), std::move(indices),
                                     std::vector<MeshResource::SubMesh>{{0, 7 * 6 * 6, 0}}});
        AddRenderable(scene.scene, scene.world, {0x9182, 1}, {0x9161, 1}, 0);
        vertices.clear();
        indices.clear();
        AddFace(vertices, indices, {-3.05F, 2.95F, 0}, {.5F, 0, 0}, {0, 0, .5F}, {0, -1, 0});
        RegisterRayMesh({0x9182, 2}, MeshResource{std::move(vertices), std::move(indices),
                                                  std::vector<MeshResource::SubMesh>{{0, 6, 0}}});
        AddRenderable(scene.scene, scene.world, {0x9182, 2}, {0x9161, 2}, 0);
    }
};

class ForwardIrradianceVisibilityBake : public ForwardIrradianceIsolation,
                                        public ::testing::WithParamInterface<int> {
  protected:
    std::vector<std::pair<float3, float3>> solids;
    bool open = false;
    float phase = 0;
    float spacing = 1;
    void SetUp() override {
        ForwardIrradianceIsolation::SetUp();
        if (::testing::Test::HasFatalFailure())
            return;
        open = GetParam() % 2 != 0;
        const bool floorBand = GetParam() >= 6;
        spacing = floorBand ? .25F : (GetParam() >= 4 ? .5F : 1);
        phase = GetParam() >= 2 ? .5F * spacing : 0;
        std::vector<duct::ecs::EntityHandle> remove;
        scene.world.ForEachEntityWith<const duct::scene::MeshRenderer>(
            [&](auto entity, const auto&) { remove.push_back(entity); });
        scene.world.ForEachEntityWith<const duct::scene::ReflectionProbe>(
            [&](auto entity, const auto&) { remove.push_back(entity); });
        for (auto entity : remove)
            ASSERT_TRUE(scene.scene.DestroyEntity(entity).IsOk());
        probeEntities.clear();
        scene.world.ForEachEntityWith<duct::scene::DirectionalLight>(
            [](auto, auto& light) { light.intensity = 0; });
        scene.world.TryGetComponent<duct::scene::EnvironmentComponent>(environmentEntity)
            ->environment.assetId = environments[0];
        scene.world.ForEachEntityWith<duct::scene::IrradianceVolume>([&](auto entity,
                                                                         auto& volume) {
            volume.spacing = spacing;
            // Crop only the .5m control volume, not geometry: the receiver neighbors match
            // the full [-2,2]^3 lattice while this remains a 32-probe experiment.
            constexpr float kFloor = -.1F, kCaptureNear = .05F, kGeometryEpsilon = .0001F;
            // Existing single-volume capability: one Y cell just beyond capture's near plane,
            // with the true receiver inside the bounds. No new placement/authoring feature.
            const float3 extent = floorBand
                                      ? float3{2, 2 * (kCaptureNear + 2 * kGeometryEpsilon), 2}
                                  : GetParam() >= 4 ? float3{2, 1, 2}
                                                    : float3{4, 4, 4};
            const float3 position =
                floorBand         ? float3{phase, kFloor + kCaptureNear + kGeometryEpsilon, phase}
                : GetParam() >= 4 ? float3{phase, -phase, phase}
                                  : float3{phase, phase, phase};
            EXPECT_TRUE(
                scene.scene.SetTransform(entity, {.position = position, .scale = extent}).IsOk());
        });
        solids = {{{-1.1F, -.2F, -1.1F}, {-1, .2F, 1.1F}},
                  {{1, -.2F, -1.1F}, {1.1F, .2F, 1.1F}},
                  {{-1.1F, -.2F, -1.1F}, {1.1F, .2F, -1}},
                  {{-1.1F, -.2F, 1}, {1.1F, .2F, 1.1F}},
                  {{-1, -.2F, -1}, {1, -.1F, 1}}};
        if (open) {
            for (const auto& slab : {std::pair{float3{-1, .1F, -1}, float3{-.5F, .2F, 1}},
                                     {{.5F, .1F, -1}, {1, .2F, 1}},
                                     {{-.5F, .1F, -1}, {.5F, .2F, -.5F}},
                                     {{-.5F, .1F, .5F}, {.5F, .2F, 1}}})
                solids.push_back(slab);
        } else
            solids.push_back({{-1, .1F, -1}, {1, .2F, 1}});
        std::vector<StaticMeshVertex> vertices;
        std::vector<std::uint32_t> indices;
        for (const auto& [lo, hi] : solids)
            AddSlab(vertices, indices, lo, hi);
        const auto count = static_cast<std::uint32_t>(indices.size());
        RegisterRayMesh({0x9184, 1},
                        MeshResource{std::move(vertices), std::move(indices),
                                     std::vector<MeshResource::SubMesh>{{0, count, 0}}});
        AddRenderable(scene.scene, scene.world, {0x9184, 1}, {0x9161, 1}, 0);
        vertices.clear();
        indices.clear();
        AddFace(vertices, indices, {0, .8F, 0}, {.5F, 0, 0}, {0, 0, .5F}, {0, -1, 0});
        RegisterRayMesh({0x9184, 2}, MeshResource{std::move(vertices), std::move(indices),
                                                  std::vector<MeshResource::SubMesh>{{0, 6, 0}}});
        AddRenderable(scene.scene, scene.world, {0x9184, 2}, {0x9161, 2}, 0);
    }
    // Independent segment/slab intersection, not the distance-moment query.
    bool Visible(float3 a, float3 b) const {
        const auto d = b - a;
        const std::array<double, 3> origin{a.x, a.y, a.z}, direction{d.x, d.y, d.z};
        for (const auto& [lo, hi] : solids) {
            const std::array<double, 3> lower{lo.x, lo.y, lo.z}, upper{hi.x, hi.y, hi.z};
            double begin = 0, end = 1;
            for (int axis = 0; axis < 3; ++axis) {
                if (std::abs(direction[axis]) < 1e-12) {
                    if (origin[axis] < lower[axis] || origin[axis] > upper[axis])
                        end = -1;
                } else {
                    const double t0 = (lower[axis] - origin[axis]) / direction[axis];
                    const double t1 = (upper[axis] - origin[axis]) / direction[axis];
                    begin = (std::max)(begin, (std::min)(t0, t1));
                    end = (std::min)(end, (std::max)(t0, t1));
                }
            }
            if (end >= begin && begin < 1 - 1e-6)
                return false;
        }
        return true;
    }
    double DirectReference(double x, int size) const {
        double sum = 0;
        const double h = .9;
        for (int j = 0; j < size; ++j)
            for (int i = 0; i < size; ++i) {
                const double px = (i + .5) / size - .5, pz = (j + .5) / size - .5;
                bool visible = open;
                for (double y : {.1, .2}) {
                    const double t = (y + .1) / h;
                    visible &= std::abs(x + (px - x) * t) < .5 && std::abs(pz * t) < .5;
                }
                const double r2 = (px - x) * (px - x) + pz * pz + h * h;
                if (visible)
                    sum += 16 * h * h / (r2 * r2 * size * size);
            }
        return sum;
    }
    auto Floor(duct::editor::IrradiancePreview gi, float x) -> duct::Result<double> {
        // 0.1 mm pixel footprint at the requested world point, viewed from inside the air.
        DUCT_TRY_ASSIGN(auto image, Wall(3, std::move(gi), {x, 0, 0}, {}, .0128F));
        const auto p = image[64 * kWallPixels + 64];
        return duct::Result<double>::Ok((.2126 * p.x + .7152 * p.y + .0722 * p.z) *
                                        duct::math::kPi / (.96 * .75));
    }
};

TEST_P(ForwardIrradianceVisibilityBake, ClosedAndOpenCavityKeepTheirIndependentEnergyTargets) {
    using namespace duct;
    const std::array<float, 3> positions{0, .4F, .8F};
    const std::array<double, 3> reference{14.051684943059453, 11.46047883523175, 0};
    for (std::size_t i = 0; i < positions.size(); ++i) {
        const double fine = DirectReference(positions[i], 400);
        EXPECT_NEAR(fine, open ? reference[i] : 0, 1e-5);
        EXPECT_LT(std::abs(fine - DirectReference(positions[i], 200)) / reference[0], .001);
    }
    Request();
    // The fine floor band takes more than five minutes with Vulkan validation in Debug.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(8);
    while (bake->Status().phase != editor::LightingBakePhase::Complete &&
           std::chrono::steady_clock::now() < deadline) {
        ASSERT_TRUE(bake->Poll().IsOk()) << bake->Status().diagnostic;
        const auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    }
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Complete);
    ASSERT_TRUE(bake->IrradianceForFrame());
    const auto loaded =
        scene.resources.Get(std::get<resource::Handle<resource::IrradianceVolumeResource>>(
            *bake->IrradianceForFrame()));
    ASSERT_TRUE(loaded.IsOk());
    const auto& data = loaded.Unwrap().get().GetDesc();
    const auto read = [&](std::uint32_t index, int channel) {
        const auto at = data.grid.SkyIndex(index) * 8 + channel * 2;
        return math::HalfBitsToFloat(
            static_cast<std::uint16_t>(std::to_integer<unsigned>(data.probeData[at]) |
                                       (std::to_integer<unsigned>(data.probeData[at + 1]) << 8)));
    };
    for (std::size_t sample = 0; sample < positions.size(); ++sample) {
        const auto step = data.grid.Spacing();
        const auto bias = (std::min)(.02F * (std::min)({step.x, step.y, step.z}), .02F);
        const float3 p{positions[sample], -.1F, 0}, q = p + float3{0, bias, 0};
        std::array<int, 3> base{};
        const std::array<float, 3> query{q.x, q.y, q.z},
            lower{data.grid.bounds.min.x, data.grid.bounds.min.y, data.grid.bounds.min.z},
            delta{step.x, step.y, step.z};
        std::array<float, 3> fraction{};
        for (int axis = 0; axis < 3; ++axis) {
            base[axis] =
                std::clamp(int(std::floor((query[axis] - lower[axis]) / delta[axis] - .5F)), 0,
                           (std::max)(int(data.grid.counts[axis]) - 2, 0));
            fraction[axis] = std::clamp((query[axis] - lower[axis]) / delta[axis] - .5F, 0.0F,
                                        float(data.grid.counts[axis] - 1)) -
                             base[axis];
        }
        unsigned support = 0;
        for (int z = 0; z < 2; ++z)
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 2; ++x) {
                    if (base[0] + x >= int(data.grid.counts[0]) ||
                        base[1] + y >= int(data.grid.counts[1]) ||
                        base[2] + z >= int(data.grid.counts[2]))
                        continue;
                    const auto i = data.grid.Index(base[0] + x, base[1] + y, base[2] + z);
                    const auto pos =
                        data.grid.Position(i) + float3{read(i, 0), read(i, 1), read(i, 2)};
                    const bool valid = read(i, 3) != 0;
                    const bool visible = Visible(p + float3{0, .0001F, 0}, pos);
                    const float trilinear = (x ? fraction[0] : 1 - fraction[0]) *
                                            (y ? fraction[1] : 1 - fraction[1]) *
                                            (z ? fraction[2] : 1 - fraction[2]);
                    support += valid && visible && trilinear > 0;
                    if (sample == 0)
                        std::printf("[GI_CAVITY_NEIGHBOR] open=%d spacing=%g phase=%g i=%u "
                                    "p=(%g,%g,%g) valid=%d visible=%d trilinear=%g\n",
                                    int(open), spacing, phase, i, pos.x, pos.y, pos.z, int(valid),
                                    int(visible), trilinear);
                }
        const auto e = Floor(bake->IrradianceForFrame(), positions[sample]);
        ASSERT_TRUE(e.IsOk());
        // Test-only exact visibility control: retain captured E, mask only geometrically
        // blocked neighbors. This is not a production classification or rendering path.
        auto exact = data;
        for (std::uint32_t i = 0; i < data.grid.ProbeCount(); ++i) {
            const auto pos = data.grid.Position(i) + float3{read(i, 0), read(i, 1), read(i, 2)};
            if (!Visible(p + float3{0, .0001F, 0}, pos)) {
                const auto at = data.grid.SkyIndex(i) * 8 + 6;
                exact.probeData[at] = exact.probeData[at + 1] = std::byte{0};
            }
        }
        const auto handle =
            scene.resources.RegisterLoaded("/cavity/exact/" + std::to_string(sample),
                                           resource::IrradianceVolumeResource(std::move(exact)));
        ASSERT_TRUE(handle.IsOk());
        auto control = std::make_shared<scene_renderer::RenderIrradianceVolume>(handle.Unwrap());
        const auto exactE = Floor(control, positions[sample]);
        ASSERT_TRUE(exactE.IsOk());
        std::printf("[GI_CAVITY_FINAL] open=%d spacing=%g phase=%g P=%zu support=%u E=%.9g "
                    "exactVisibilityE=%.9g\n",
                    int(open), spacing, phase, sample, support, e.Unwrap(), exactE.Unwrap());
        if (!open)
            EXPECT_LE(e.Unwrap(), .01 * reference[sample < 2 ? sample : 0]);
        else if (sample < 2) {
            EXPECT_GT(e.Unwrap(), 0);
            if (GetParam() >= 6)
                EXPECT_GE(e.Unwrap(), .9 * reference[sample]);
        }
    }
}

INSTANTIATE_TEST_SUITE_P(GridSupport, ForwardIrradianceVisibilityBake,
                         ::testing::Values(0, 1, 2, 3, 4, 5, 6, 7));

// Fixed held-out receivers: none are the earlier P0/P1/P2 calibration points.
// One global grid and one anisotropic local grid are baked together, at a half-cell X/Z phase.
class ForwardIrradianceVolumeSetBake : public ForwardIrradianceVisibilityBake {
  protected:
    auto GpuBasedValidation() const noexcept -> bool override { return false; }
    void SetUp() override {
        ForwardIrradianceVisibilityBake::SetUp();
        if (::testing::Test::HasFatalFailure())
            return;
        scene.world.ForEachEntityWith<duct::scene::IrradianceVolume>([&](auto e, auto& v) {
            v.spacing = 1;
            v.spacingScale = {1, 1, 1};
            EXPECT_TRUE(scene.scene.SetTransform(e, {.scale = {4, 4, 4}}).IsOk());
        });
        const auto local = scene.scene.CreateEntity().Unwrap();
        ASSERT_TRUE(scene.scene.SetName(local, "Cavity detail").IsOk());
        // Keep bounds inside the slabs so reconstructed receivers do not select the
        // coarser overlapping volume because of floating-point boundary error.
        ASSERT_TRUE(scene.scene.SetTransform(local, {.scale = {2.1F, .22F, 2.1F}}).IsOk());
        duct::scene::IrradianceVolume detail;
        detail.spacing = .25F;
        detail.spacingScale = {.5F, .2F, .5F};
        ASSERT_TRUE(scene.world.AddComponent<duct::scene::IrradianceVolume>(local, detail).IsOk());
        std::vector<StaticMeshVertex> vertices;
        std::vector<std::uint32_t> indices;
        AddFace(vertices, indices, {1.6F, .4F, .6F}, {.025F, 0, 0}, {0, 0, -.025F}, {0, 1, 0});
        RegisterRayMesh({0x91a1, 1}, MeshResource{std::move(vertices), std::move(indices),
                                                  std::vector<MeshResource::SubMesh>{{0, 6, 0}}});
        AddRenderable(scene.scene, scene.world, {0x91a1, 1}, {0x9161, 1}, 0);
    }
    struct Receiver {
        float3 p, normal;
        std::size_t face;
    };
    static constexpr std::array<Receiver, 6> receivers{{{{.13F, -.1F, .07F}, {0, 1, 0}, 3},
                                                        {{.37F, -.1F, .13F}, {0, 1, 0}, 3},
                                                        {{.83F, -.1F, -.19F}, {0, 1, 0}, 3},
                                                        {{.71F, .1F, .29F}, {0, -1, 0}, 2},
                                                        {{-1, .023F, .37F}, {1, 0, 0}, 1},
                                                        {{1.6F, .4F, .6F}, {0, 1, 0}, 3}}};
    double Reference(const Receiver& receiver, int size) const {
        double result = 0;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const double px = (x + .5) / size - .5, pz = (y + .5) / size - .5;
                const double dx = px - receiver.p.x, dy = .8 - receiver.p.y, dz = pz - receiver.p.z;
                const double cosine =
                    dx * receiver.normal.x + dy * receiver.normal.y + dz * receiver.normal.z;
                if (cosine <= 0)
                    continue;
                bool visible = true;
                // Exact line intersections with both window planes; these fixed receivers
                // and the panel lie between the side walls, or entirely above their tops.
                for (const double plane : {.1, .2}) {
                    const double t = (plane - receiver.p.y) / dy;
                    if (t > 0 && t < 1)
                        visible &= std::abs(receiver.p.x + dx * t) < .5 &&
                                   std::abs(receiver.p.z + dz * t) < .5;
                }
                const double r2 = dx * dx + dy * dy + dz * dz;
                if (visible)
                    result += 16 * cosine * dy / (r2 * r2 * size * size);
            }
        return result;
    }
    auto Sample(const Receiver& receiver, duct::editor::IrradiancePreview gi)
        -> duct::Result<double> {
        DUCT_TRY_ASSIGN(auto image, Wall(receiver.face, std::move(gi),
                                         receiver.p + receiver.normal * .1F, {}, .0128F, .0128F));
        const auto p = image[64 * kWallPixels + 64];
        return duct::Result<double>::Ok((.2126 * p.x + .7152 * p.y + .0722 * p.z) *
                                        duct::math::kPi / (.75 * .96));
    }
};

TEST_P(ForwardIrradianceVolumeSetBake, GlobalCoverageAndHeldOutCavityReceiversSurviveTogether) {
    using namespace duct;
    std::array<double, receivers.size()> references;
    for (std::size_t i = 0; i < receivers.size(); ++i) {
        references[i] = Reference(receivers[i], 400);
        EXPECT_LT(std::abs(references[i] - Reference(receivers[i], 200)), .001);
    }
    ASSERT_GT(references[0], 0);
    ASSERT_GT(references[1], 0);
    ASSERT_GT(references.back(), 0);
    EXPECT_EQ(references[2], 0);
    EXPECT_EQ(references[3], 0);
    EXPECT_EQ(references[4], 0);
    Request();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(12);
    while (bake->Status().phase != editor::LightingBakePhase::Complete &&
           std::chrono::steady_clock::now() < deadline) {
        ASSERT_TRUE(bake->Poll().IsOk()) << bake->Status().diagnostic;
        const auto frame = Draw();
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    }
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Complete);
    const auto gi = bake->IrradianceForFrame();
    ASSERT_TRUE(gi);
    const auto* set =
        std::get_if<std::shared_ptr<const scene_renderer::IrradianceVolumeSet>>(gi.get());
    ASSERT_NE(set, nullptr);
    ASSERT_EQ((*set)->regions.size(), 2);
    for (std::size_t i = 0; i < receivers.size(); ++i) {
        const auto e = Sample(receivers[i], gi);
        ASSERT_TRUE(e.IsOk());
        std::printf("[GI_SET_FINAL] open=%d P=%zu E=%.9g\n", int(open), i, e.Unwrap());
        if (i == receivers.size() - 1 || (open && i < 2))
            EXPECT_GT(e.Unwrap(), .001);
        else if (!open)
            EXPECT_LE(e.Unwrap(), .01 * references[0]);
    }
}

INSTANTIATE_TEST_SUITE_P(ClosedAndOpen, ForwardIrradianceVolumeSetBake, ::testing::Values(8, 9));

void ForwardIrradianceThinWall::MeasurePartition(bool requireDark, float requiredSpacing) {
    Request();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(5);
    while (bake->Status().phase != duct::editor::LightingBakePhase::Complete &&
           std::chrono::steady_clock::now() < deadline) {
        ASSERT_TRUE(bake->Poll().IsOk());
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << duct::FormatError(image.GetError());
    }
    ASSERT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    const auto gi = bake->IrradianceForFrame();
    ASSERT_TRUE(gi);
    if (requireDark) {
        const auto volume = scene.resources.Get(
            std::get<duct::resource::Handle<duct::resource::IrradianceVolumeResource>>(*gi));
        ASSERT_TRUE(volume.IsOk());
        const auto spacing = volume.Unwrap().get().GetDesc().grid.Spacing();
        EXPECT_FLOAT_EQ(spacing.x, requiredSpacing);
        EXPECT_FLOAT_EQ(spacing.y, requiredSpacing);
        EXPECT_FLOAT_EQ(spacing.z, requiredSpacing);
        const auto& grid = volume.Unwrap().get().GetDesc().grid;
        std::printf("[GI_THIN_WALL_GRID] spacing=(%g,%g,%g) min=(%g,%g,%g) max=(%g,%g,%g)\n",
                    spacing.x, spacing.y, spacing.z, grid.bounds.min.x, grid.bounds.min.y,
                    grid.bounds.min.z, grid.bounds.max.x, grid.bounds.max.y, grid.bounds.max.z);
    }
    const auto bright = Wall(0, gi, {-3.05F, 1.5F, 0});
    const auto dark = Wall(1, gi, {3.05F, 1.5F, 0});
    ASSERT_TRUE(bright.IsOk());
    ASSERT_TRUE(dark.IsOk());
    for (float y : {.5F, 1.5F, 2.5F})
        for (float z : {-1.0F, 0.0F, 1.0F}) {
            const float u = duct::render_assets::kCubeRight[0].z * z;
            const auto x = static_cast<std::uint32_t>((u / 6 + .5F) * kWallPixels);
            const auto row = static_cast<std::uint32_t>((1 - y / 3) * kWallPixels);
            const auto sample = [&](const auto& pixels, std::uint32_t column) {
                const auto p = pixels[row * kWallPixels + column];
                // The black environment and absence of local reflections remove specular IBL.
                // Roughness=1 makes kD=.96 at every view angle; wall albedo=.75, AO=1.
                return (.2126 * p.x + .7152 * p.y + .0722 * p.z) * duct::math::kPi / (.96 * .75);
            };
            // Opposite wall views mirror columns; match the actual world-space pixel centers.
            const double lit = sample(bright.Unwrap(), x);
            const double unlit = sample(dark.Unwrap(), kWallPixels - 1 - x);
            EXPECT_GT(lit, 0);
            EXPECT_TRUE(std::isfinite(unlit));
            if (requireDark)
                EXPECT_LE(unlit, .01 * lit);
            const float sampleY = 3 * (1 - (row + .5F) / kWallPixels);
            const float sampleZ =
                duct::render_assets::kCubeRight[0].z * 6 * ((x + .5F) / kWallPixels - .5F);
            std::printf("[GI_THIN_WALL] y=%.8g z=%.8g brightE=%.9g darkE=%.9g ratio=%.9g\n",
                        sampleY, sampleZ, lit, unlit, unlit / lit);
        }
}

TEST_F(ForwardIrradianceThinWall,
       ReportsCorrespondingPartitionSamplesWithoutAnAcceptanceThreshold) {
    ASSERT_NO_FATAL_FAILURE(MeasurePartition(false));
}

TEST_F(ForwardIrradianceThinWall, OneMetreGridKeepsTheSealedRoomBelowOnePercent) {
    // Exact integer extents make actual spacing one metre, not 12.1/ceil(12.1).
    SetProbeGrid(1, {0, 1.5F, 0}, {12, 3, 6});
    ASSERT_NO_FATAL_FAILURE(MeasurePartition(true));
}

TEST_F(ForwardIrradianceThinWall, HalfCellPhaseKeepsTheSealedRoomBelowOnePercent) {
    SetProbeGrid(1, {.5F, 2, .5F}, {12, 3, 6});
    ASSERT_NO_FATAL_FAILURE(MeasurePartition(true));
}

TEST_F(ForwardIrradianceThinWall, HalfMetreLocalGridKeepsTheSealedRoomBelowOnePercent) {
    // Keep walls/light/camera fixed. Crop only the diagnostic volume: identical receiver
    // neighbors to the full .5m lattice, without 1728 diffuse probes and 1184 outer samples.
    SetProbeGrid(.5F, {0, 1.5F, 0}, {2, 3, 4});
    ASSERT_NO_FATAL_FAILURE(MeasurePartition(true, .5F));
}

TEST_F(ForwardIrradianceIsolation, AuthoredLocalBlackAndUnsupportedSamplesDoNotFallBackToGlobal) {
    using namespace duct;
    // Exercise the ordinary author-ref -> extraction -> residency -> Forward path, no preview
    // override.
    scene.world.ForEachEntityWith<scene::DirectionalLight>(
        [](auto, auto& sun) { sun.intensity = 0; });
    scene.world.TryGetComponent<scene::EnvironmentComponent>(environmentEntity)
        ->environment.assetId = environments[0];
    const auto global = [&] {
        ecs::EntityHandle result;
        scene.world.ForEachEntityWith<scene::IrradianceVolume>(
            [&](auto e, const auto&) { result = e; });
        return result;
    }();
    const auto local = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(
        scene.scene.SetTransform(local, {.position = {0, .5F, 0}, .scale = {1, 1, 1}}).IsOk());
    ASSERT_TRUE(scene.world.AddComponent<scene::IrradianceVolume>(local).IsOk());
    const auto setData = [&](auto entity, AssetId asset, float energy, bool supported) {
        scene::ComputeWorldTransforms(scene.world).OnUpdate();
        auto& volume = *scene.world.TryGetComponent<scene::IrradianceVolume>(entity);
        volume.spacing = entity == local ? .25F : 2;
        auto grid = scene::ComputeIrradianceGrid(
            volume, *scene.world.TryGetComponent<scene::LocalToWorld>(entity));
        ASSERT_TRUE(grid.IsOk());
        auto data = tests::MakeUniformIrradianceVolume(*scene.scene.GetSceneId(entity),
                                                       grid.Unwrap(), {energy, energy, energy});
        if (!supported)
            for (std::size_t i = 6; i < data.probeData.size(); i += 8) {
                data.probeData[i] = std::byte{0};
                data.probeData[i + 1] = std::byte{0};
            }
        const auto path = "/set/" + core::FormatGuid(asset);
        ASSERT_TRUE(
            scene.assets
                .RegisterAsset(asset, path,
                               resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
                .IsOk());
        ASSERT_TRUE(scene.resources
                        .RegisterLoaded(path, resource::IrradianceVolumeResource{std::move(data)})
                        .IsOk());
        volume.irradiance.assetId = asset;
    };
    ASSERT_NO_FATAL_FAILURE(setData(global, {0x91a0, 1}, 4, true));
    ASSERT_NO_FATAL_FAILURE(setData(local, {0x91a0, 2}, 0, true));
    const auto sample = [&](float x) -> Result<double> {
        DUCT_TRY_ASSIGN(auto image, Wall(3, {}, {x, .1F, 0}, {}, .0128F));
        const auto p = image[64 * kWallPixels + 64];
        return Result<double>::Ok((.2126 * p.x + .7152 * p.y + .0722 * p.z) * math::kPi /
                                  (.75 * .96));
    };
    auto inside = sample(.13F), outside = sample(.8F);
    ASSERT_TRUE(inside.IsOk());
    ASSERT_TRUE(outside.IsOk());
    EXPECT_NEAR(inside.Unwrap(), 0, .001);
    EXPECT_NEAR(outside.Unwrap(), 4, .01);
    ASSERT_NO_FATAL_FAILURE(setData(local, {0x91a0, 3}, 8, false));
    inside = sample(.13F);
    ASSERT_TRUE(inside.IsOk());
    EXPECT_NEAR(inside.Unwrap(), 0, .001);
    // Not baked is a distinct author state; it contributes no local result yet.
    scene.world.TryGetComponent<scene::IrradianceVolume>(local)->irradiance = {};
    inside = sample(.13F);
    ASSERT_TRUE(inside.IsOk());
    EXPECT_NEAR(inside.Unwrap(), 4, .01);
    ASSERT_NO_FATAL_FAILURE(setData(local, {0x91a0, 4}, 4, true));
    for (float x : {.499F, .501F}) {
        const auto boundary = sample(x);
        ASSERT_TRUE(boundary.IsOk());
        EXPECT_NEAR(boundary.Unwrap(), 4, .01);
    }
}

TEST_F(ForwardIrradianceIsolation, SkyBoundaryKeepsExteriorReflectionAndBlocksTheSealedInterior) {
    using namespace duct;
    for (auto entity : probeEntities)
        ASSERT_TRUE(scene.scene.DestroyEntity(entity).IsOk());
    probeEntities.clear();
    scene.world.ForEachEntityWith<scene::IrradianceVolume>([&](auto entity, auto& volume) {
        volume.spacing = 4;
        // Both wall surfaces are inside the authored bounds, but every irradiance probe
        // remains inside the room. Only the new boundary samples can see the exterior sky.
        EXPECT_TRUE(
            scene.scene
                .SetTransform(entity, {.position = {0, 1.5F, 0}, .scale = {7.2F, 4.2F, 7.2F}})
                .IsOk());
    });
    scene.world.TryGetComponent<scene::EnvironmentComponent>(environmentEntity)
        ->environment.assetId = environments[1];
    resource::IrradianceVolumeResourceDesc data;
    // Explicit diagnostic input reuses an actual complete capture when iterating the query.
    // Normal regression runs still execute the real bake below with exactly the same gates.
    std::string frozenPath;
#if defined(_WIN32)
    char* path = nullptr;
    std::size_t length = 0;
    ASSERT_EQ(_dupenv_s(&path, &length, "DUCT_GI_FROZEN_SKY"), 0);
    if (path)
        frozenPath = path;
    std::free(path);
#else
    if (const auto* path = std::getenv("DUCT_GI_FROZEN_SKY"))
        frozenPath = path;
#endif
    if (!frozenPath.empty()) {
        std::ifstream file(frozenPath, std::ios::binary | std::ios::ate);
        ASSERT_TRUE(file.is_open());
        const auto size = file.tellg();
        ASSERT_GT(size, 0);
        std::vector<std::byte> bytes(static_cast<std::size_t>(size));
        file.seekg(0);
        file.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
        ASSERT_FALSE(file.fail());
        auto loaded = resource::Traits<resource::IrradianceVolumeResource>::LoadFromBytes(bytes);
        ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
        data = loaded.Unwrap().GetDesc();
        // Fixture instances have fresh SceneEntityIds; retain captured pixels, associate only
        // their existing v3 payload with this instance's equivalent authored volume.
        scene.world.ForEachEntityWith<const scene::IrradianceVolume>(
            [&](auto entity, const auto&) { data.volumeId = *scene.scene.GetSceneId(entity); });
    } else {
        Request();
        ASSERT_FALSE(::testing::Test::HasFatalFailure());
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(3);
        while (bake->Status().phase != editor::LightingBakePhase::Complete &&
               std::chrono::steady_clock::now() < deadline) {
            ASSERT_TRUE(bake->Poll().IsOk());
            auto image = Draw();
            ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        }
        ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Complete);
        ASSERT_TRUE(bake->IrradianceForFrame());
        auto loaded = scene.resources.Get(
            std::get<duct::resource::Handle<duct::resource::IrradianceVolumeResource>>(
                *bake->IrradianceForFrame()));
        ASSERT_TRUE(loaded.IsOk());
        data = loaded.Unwrap().get().GetDesc();
    }
    EXPECT_EQ(data.grid.counts, (std::array<std::uint32_t, 3>{2, 2, 2}));
    EXPECT_EQ(data.grid.ProbeCount(), 8U);
    for (std::size_t i = 0; i < data.irradiance.size(); i += 8)
        std::fill_n(data.irradiance.begin() + i, 6, std::byte{0});
    auto unoccluded = data;
    auto missingBoundary = data;
    const auto layout = resource::MakeIrradianceGeometryLayout(data.grid);
    for (std::uint32_t sample = 0; sample < data.grid.SkyProbeCount(); ++sample)
        for (std::uint32_t y = 16; y < 24; ++y)
            for (std::uint32_t x = 0; x < 16; ++x) {
                const auto offset = ((sample / layout.columns * 24 + y) * layout.columns * 16 +
                                     sample % layout.columns * 16 + x) *
                                    4;
                unoccluded.geometry[offset] = unoccluded.geometry[offset + 2] = std::byte{0};
                unoccluded.geometry[offset + 1] = unoccluded.geometry[offset + 3] = std::byte{0x3c};
                if (!data.grid.IrradianceIndex(sample))
                    std::fill_n(missingBoundary.geometry.begin() + offset, 4, std::byte{0});
            }
    const auto registerData = [&](const char* path, auto description) {
        auto handle = scene.resources.RegisterLoaded(
            path, resource::IrradianceVolumeResource{std::move(description)});
        EXPECT_TRUE(handle.IsOk());
        auto result = std::make_shared<scene_renderer::RenderIrradianceVolume>();
        if (handle.IsOk())
            *result = handle.Unwrap();
        return result;
    };
    const auto full = registerData("/sky_boundary/full", std::move(data));
    const auto reference = registerData("/sky_boundary/unoccluded", std::move(unoccluded));
    const auto missing = registerData("/sky_boundary/missing", std::move(missingBoundary));
    const auto mean = [](const auto& pixels) {
        double total = 0;
        for (std::uint32_t y = 32; y < 96; ++y)
            for (std::uint32_t x = 32; x < 96; ++x) {
                const auto p = pixels[y * kWallPixels + x];
                total += .2126 * p.x + .7152 * p.y + .0722 * p.z;
            }
        return total / (64 * 64);
    };
    auto exterior = Wall(4, full, {0, 1.5F, -6});
    auto exteriorReference = Wall(4, reference, {0, 1.5F, -6});
    auto exteriorMissing = Wall(4, missing, {0, 1.5F, -6});
    auto interior = Wall(5, full);
    auto interiorReference = Wall(5, reference);
    ASSERT_TRUE(exterior.IsOk());
    ASSERT_TRUE(exteriorReference.IsOk());
    ASSERT_TRUE(exteriorMissing.IsOk());
    ASSERT_TRUE(interior.IsOk());
    ASSERT_TRUE(interiorReference.IsOk());
    ASSERT_GT(mean(exteriorReference.Unwrap()), .01);
    ASSERT_GT(mean(interiorReference.Unwrap()), .01);
    const auto exteriorRatio = mean(exterior.Unwrap()) / mean(exteriorReference.Unwrap());
    const auto interiorRatio = mean(interior.Unwrap()) / mean(interiorReference.Unwrap());
    const auto missingRatio = mean(exteriorMissing.Unwrap()) / mean(exteriorReference.Unwrap());
    const auto luminance = [](float4 p) { return .2126 * p.x + .7152 * p.y + .0722 * p.z; };
    constexpr auto center = 64 * kWallPixels + 64;
    ASSERT_GT(luminance(exteriorReference.Unwrap()[center]), 0);
    ASSERT_GT(luminance(interiorReference.Unwrap()[center]), 0);
    std::printf(
        "[SKY_BOUNDARY_PIXEL] x=64 y=64 exterior=%.9g interior=%.9g\n",
        luminance(exterior.Unwrap()[center]) / luminance(exteriorReference.Unwrap()[center]),
        luminance(interior.Unwrap()[center]) / luminance(interiorReference.Unwrap()[center]));
    EXPECT_GT(exteriorRatio, .95);
    EXPECT_LT(interiorRatio, .01);
    EXPECT_LT(missingRatio, .05);
    std::printf("[SKY_BOUNDARY] exterior=%.9g interior=%.9g missingBoundary=%.9g\n", exteriorRatio,
                interiorRatio, missingRatio);
}

TEST_F(ForwardIrradianceIsolation, ClosedRoomSeparatesExteriorSkyAndKeepsCornersBelowWallMiddle) {
    const auto sky = Measure(1);
    ASSERT_TRUE(sky.IsOk()) << duct::FormatError(sky.GetError());
    const auto dark = Measure(0);
    ASSERT_TRUE(dark.IsOk()) << duct::FormatError(dark.GetError());
    EXPECT_GT(dark.Unwrap().mean, .001);
    EXPECT_LT(std::abs(sky.Unwrap().mean - dark.Unwrap().mean) / dark.Unwrap().mean, .01);
    EXPECT_LT(std::abs(sky.Unwrap().maximum - dark.Unwrap().maximum) / dark.Unwrap().maximum, .01);
    EXPECT_LT(std::abs(sky.Unwrap().diffuseMean - dark.Unwrap().diffuseMean) /
                  dark.Unwrap().diffuseMean,
              .01);
    EXPECT_LT(std::abs(sky.Unwrap().diffuseMaximum - dark.Unwrap().diffuseMaximum) /
                  dark.Unwrap().diffuseMaximum,
              .01);
    for (const auto& result : {sky.Unwrap(), dark.Unwrap()})
        EXPECT_LE(result.corners, result.middle * 1.1);
}

TEST_F(ForwardReflectionBake, UnsupportedIrradianceResultIsNotBakedWithoutBreakingTheViewport) {
    using namespace duct;
    for (auto entity : probeEntities)
        ASSERT_TRUE(scene.world.RemoveComponent<scene::ReflectionProbe>(entity).IsOk());
    auto directory = tests::TempDir::Create("unsupported_irradiance");
    ASSERT_TRUE(directory.IsOk());
    auto temporary = std::move(directory).Unwrap();
    const std::array bytes{std::byte{'D'}, std::byte{'I'}, std::byte{'R'}, std::byte{'V'},
                           std::byte{2},   std::byte{0},   std::byte{0},   std::byte{0}};
    ASSERT_TRUE(
        io::WriteBinaryFileAtomic(temporary.Subpath("volume.ductirradiance"), bytes).IsOk());
    ASSERT_TRUE(scene.vfs.Mount({"/unsupported_gi", temporary.Path()}).IsOk());
    const AssetId id{0x9163, 1};
    ASSERT_TRUE(
        scene.assets
            .RegisterAsset(id, "/unsupported_gi/volume.ductirradiance",
                           resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
            .IsOk());
    const auto entity = scene.scene.CreateEntity().Unwrap();
    auto& volume = scene.world.AddComponent<scene::IrradianceVolume>(entity).Unwrap().get();
    volume.irradiance.assetId = id;
    documentResources.AcquireSceneResources(scene.scene);
    EXPECT_TRUE(volume.irradiance.GetCachedHandle().IsNull());
    EXPECT_EQ(volume.irradiance.assetId, id);
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->StatusText(), "GI not baked");
    const auto image = Draw();
    ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    EXPECT_EQ(volume.irradiance.assetId, id);
    EXPECT_FALSE(bake->HasWork());
}

} // namespace duct::tests::rendering::forward_fixture
