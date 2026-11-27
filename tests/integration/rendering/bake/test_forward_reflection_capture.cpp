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

TEST_F(ForwardReflectionCapture, EmptyGpuConsumerIsRejectedBeforeAttachingTheWorld) {
    duct::scene::ComputeWorldTransforms transforms(scene.world);
    const auto created = duct::render_runtime::HdrCubeCapture::Create(
        *setup.context.gpuRuntime, *scene.runtime,
        {.world = &scene.world, .sceneWorld = &scene.scene, .computeWorldTransforms = &transforms},
        std::array{float3{}}, 4, {"missing_consumer"});
    ASSERT_TRUE(created.IsErr());
    EXPECT_EQ(created.GetError().Code(), ErrorCode::InvalidData);
}

TEST_F(ForwardReflectionCapture, SixForwardViewsReadLinearHdrKnownFaces) {
    Capture(false);
}

TEST_F(ForwardReflectionCapture, CancellationKeepsSubmittedFacesUntilRetirement) {
    Capture(true);
}

TEST_F(ForwardReflectionCapture, GpuFacesAdvanceWithoutCpuPollingAndHonorConsumerBackpressure) {
    using namespace duct;
    scene::ComputeWorldTransforms transforms(scene.world);
    bool ready = true;
    std::vector<std::uint32_t> recorded;
    auto started = render_runtime::HdrCubeCapture::Create(
        *setup.context.gpuRuntime, *scene.runtime,
        {.world = &scene.world, .sceneWorld = &scene.scene, .computeWorldTransforms = &transforms},
        std::array{float3{}}, 4, {"gpu_face_schedule"}, .05F, 20,
        {.gpuFace =
             [&](frame_graph::Graph&, rhi::FrameResourceContext, rhi::GpuRetirementToken,
                 std::size_t cube, std::uint32_t face, frame_graph::ResourceHandle image) {
                 EXPECT_EQ(cube, 0U);
                 EXPECT_NE(image, frame_graph::kInvalidResourceHandle);
                 recorded.push_back(face);
                 return Result<void>::Ok();
             },
         .readyForBatch = [&] { return ready; }});
    ASSERT_TRUE(started.IsOk()) << FormatError(started.GetError());
    auto capture = std::move(started).Unwrap();
    const auto camera = MakeExternalCameraView().Unwrap();
    const std::vector<render_runtime::ViewRequest> main{
        {.outputId = {"forward_transparency.viewport"},
         .camera = render_runtime::ViewExternalCamera{camera},
         .extent = {kCaptureWidth, kCaptureHeight}}};
    for (std::uint32_t face = 0; face < 6; ++face) {
        // Deliberately never Poll between faces: submission admits the next face, not CPU drain.
        auto views = capture->NextViews();
        ASSERT_TRUE(views.IsOk());
        EXPECT_EQ(views.Unwrap().size(), 1U) << face;
        auto image = RenderAndReadViewport(*setup.context.platform, Device(),
                                           setup.context.primaryPresentationTarget, *scene.runtime,
                                           *scene.lifecycle, camera, {}, main, capture.get());
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        ready = false;
        bool waiting = false;
        EXPECT_TRUE(capture->NextViews(&waiting).Unwrap().empty());
        EXPECT_EQ(waiting, face != 5U);
        ready = true;
    }
    EXPECT_EQ(recorded, (std::vector<std::uint32_t>{0, 1, 2, 3, 4, 5}));
    ASSERT_TRUE(capture->Poll().IsOk());
    EXPECT_TRUE(capture->IsComplete());
    ASSERT_TRUE(capture->Shutdown().IsOk());
}

class ForwardReflectionIrradianceInput : public ForwardReflectionCapture {
  protected:
    auto CaptureWithIrradiance(float3 position = {}, float energy = 0, float halfExtent = 4)
        -> duct::Result<duct::render_assets::CubeRadiance> {
        auto data = duct::tests::MakeUniformIrradianceVolume(
            {0x9150, ++sequence},
            duct::resource::MakeIrradianceGrid(
                {{-halfExtent, -halfExtent, -halfExtent}, {halfExtent, halfExtent, halfExtent}}, 8)
                .Unwrap(),
            {energy, energy, energy});
        return CaptureWithIrradiance(std::move(data), position);
    }
    auto CaptureWithIrradiance(duct::resource::IrradianceVolumeResourceDesc data, float3 position)
        -> duct::Result<duct::render_assets::CubeRadiance> {
        DUCT_TRY_ASSIGN(auto handle,
                        scene.resources.RegisterLoaded(
                            "/capture/gi/" + std::to_string(sequence),
                            duct::resource::IrradianceVolumeResource{std::move(data)}));
        auto volume = std::make_shared<duct::scene_renderer::RenderIrradianceVolume>();
        *volume = handle;
        duct::scene::ComputeWorldTransforms transforms(scene.world);
        CapturedHdrFaces observed(*setup.context.gpuRuntime, 32);
        DUCT_TRY_ASSIGN(
            auto capture,
            duct::render_runtime::HdrCubeCapture::Create(
                *setup.context.gpuRuntime, *scene.runtime,
                {.world = &scene.world,
                 .sceneWorld = &scene.scene,
                 .computeWorldTransforms = &transforms},
                std::array{position}, 32,
                {"reflection.irradiance_input." + std::to_string(sequence)}, .05F, 20,
                {.viewsPerFrame = 36,
                 .irradianceVolume = volume,
                 .gpuFace = [&](duct::frame_graph::Graph& graph, duct::rhi::FrameResourceContext,
                                duct::rhi::GpuRetirementToken, std::size_t cube, std::uint32_t face,
                                duct::frame_graph::ResourceHandle image) {
                     EXPECT_EQ(cube, 0U);
                     return observed.Append(graph, face, image);
                 }}));
        const auto camera = MakeExternalCameraView().Unwrap();
        DUCT_TRY_ASSIGN(auto views, capture->NextViews());
        EXPECT_EQ(views.size(), 6U);
        const std::vector<duct::render_runtime::ViewRequest> main{
            {.outputId = {"forward_transparency.viewport"},
             .camera = duct::render_runtime::ViewExternalCamera{camera},
             .extent = {kCaptureWidth, kCaptureHeight},
             .irradianceVolume = volume}};
        DUCT_TRY_ASSIGN(auto image,
                        RenderAndReadViewport(*setup.context.platform, Device(),
                                              setup.context.primaryPresentationTarget,
                                              *scene.runtime, *scene.lifecycle, camera, {}, main,
                                              capture.get(), {}, nullptr, {}));
        (void)image;
        DUCT_TRY(capture->Poll());
        EXPECT_TRUE(capture->IsComplete());
        DUCT_TRY(capture->Shutdown());
        DUCT_TRY(scene.resources.Unload(handle));
        return observed.Read();
    }
    void SetWallMaterial(MaterialAlphaMode mode, bool doubleSided, float opacity = 1,
                         float3 albedo = {}) {
        const AssetId id{0x9151, ++sequence};
        const auto path = "/capture/gi_material/" + std::to_string(sequence);
        ASSERT_TRUE(
            scene.assets
                .RegisterAsset(id, path, duct::resource::Traits<MaterialResource>::GetTypeHash())
                .IsOk());
        ASSERT_TRUE(
            scene.resources
                .RegisterLoaded(path, MaterialResource{{albedo.x, albedo.y, albedo.z, opacity},
                                                       0,
                                                       .5F,
                                                       1,
                                                       {.25F, .25F, .25F},
                                                       {},
                                                       mode,
                                                       .5F,
                                                       doubleSided})
                .IsOk());
        auto* mesh = scene.world.TryGetComponent<duct::scene::MeshRenderer>(room);
        for (auto& material : mesh->materials) {
            material = {};
            material.assetId = id;
        }
    }
    void SetGlobalIrradiance() {
        duct::resource::EnvironmentResourceDesc env;
        env.envCubemapSize = env.irradianceSize = env.prefilterSize = 1;
        env.envCubemapMipLevels = env.prefilterMipLevels = 1;
        env.envCubemapPixels.resize(48);
        env.prefilterPixels.resize(48);
        for (int face = 0; face < 6; ++face)
            for (int channel = 0; channel < 4; ++channel) {
                const auto bits = duct::math::FloatToHalfBits(channel == 3 ? 1 : duct::math::kPi);
                env.irradiancePixels.push_back(static_cast<std::byte>(bits & 255));
                env.irradiancePixels.push_back(static_cast<std::byte>(bits >> 8));
            }
        const AssetId environmentId{0x9153, 1};
        auto environment = duct::resource::CreateEnvironmentResource(std::move(env));
        ASSERT_TRUE(environment.IsOk());
        ASSERT_TRUE(
            scene.resources.RegisterLoaded("/capture/gi_env", std::move(environment).Unwrap())
                .IsOk());
        ASSERT_TRUE(
            scene.assets
                .RegisterAsset(
                    environmentId, "/capture/gi_env",
                    duct::resource::Traits<duct::resource::EnvironmentResource>::GetTypeHash())
                .IsOk());
        const auto entity = scene.scene.CreateEntity().Unwrap();
        scene.world.AddComponent<duct::scene::EnvironmentComponent>(entity)
            .Unwrap()
            .get()
            .environment.assetId = environmentId;
        ASSERT_TRUE(scene.assets
                        .RegisterAsset(
                            duct::scene_renderer::kBrdfLutAssetId, "/capture/gi_brdf",
                            duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash())
                        .IsOk());
        ASSERT_TRUE(
            scene.resources
                .RegisterLoaded("/capture/gi_brdf",
                                duct::resource::TextureResource{
                                    1,
                                    1,
                                    duct::resource::TextureFormat::R16G16_SFloat,
                                    {std::byte{0}, std::byte{60}, std::byte{0}, std::byte{0}},
                                    1})
                .IsOk());
        const auto light = scene.scene.CreateEntity().Unwrap();
        ASSERT_TRUE(
            scene.world
                .AddComponent<duct::scene::DirectionalLight>(
                    light, duct::scene::DirectionalLight{.intensity = 0, .ambientStrength = 0})
                .IsOk());
    }
    std::uint64_t sequence = 0;
};

TEST_F(ForwardReflectionIrradianceInput, PhysicalSkyCaptureKeepsTheDiskOut) {
    using namespace duct;
    ASSERT_NO_FATAL_FAILURE(SetGlobalIrradiance());
    scene.world.TryGetComponent<scene::MeshRenderer>(room)->visible = false;
    scene.world.ForEachEntityWith<scene::EnvironmentComponent>([](auto, auto& sky) {
        sky.skyMode = scene::SkyMode::Physical;
        sky.environment = {};
        sky.skyAerialPerspective = true;
        sky.fogEnabled = true;
    });
    ecs::EntityHandle sunlight;
    scene.world.ForEachEntityWith<scene::DirectionalLight>([&](auto entity, auto& sun) {
        sunlight = entity;
        sun.intensity = 1.0F;
        sun.castsShadow = false;
        sun.angularDiameter = scene::kDirectionalLightAngularDiameterMax;
    });
    ASSERT_TRUE(
        scene.scene
            .SetTransform(sunlight,
                          {.rotation = math::TryFromToRotation({0, 0, -1}, {0, 1, 0}).Unwrap()})
            .IsOk());
    const auto reflection = CaptureWithIrradiance();
    ASSERT_TRUE(reflection.IsOk()) << FormatError(reflection.GetError());
    for (const auto& face : reflection.Unwrap().faces) {
        for (const auto& sample : face) {
            ASSERT_EQ(sample.w, 1.0F);
            ASSERT_LT(sample.z, 1.0F)
                << "A disk texel would exceed the sky radiance by orders of magnitude";
        }
    }
    EXPECT_GT(reflection.Unwrap().faces[2][16 * 32 + 16].z, .01F);
}

TEST_F(ForwardReflectionIrradianceInput, SceneExposureDoesNotAffectProbeRgbOrAlpha) {
    using namespace duct;
    SetGlobalIrradiance();
    scene::EnvironmentComponent* exposure = nullptr;
    scene.world.ForEachEntityWith<scene::EnvironmentComponent>(
        [&](ecs::EntityHandle, scene::EnvironmentComponent& value) { exposure = &value; });
    ASSERT_NE(exposure, nullptr);
    {
        exposure->compensationEV = -8.0F;
        auto low = CaptureWithIrradiance();
        ASSERT_TRUE(low.IsOk()) << FormatError(low.GetError());
        exposure->compensationEV = 8.0F;
        auto high = CaptureWithIrradiance();
        ASSERT_TRUE(high.IsOk()) << FormatError(high.GetError());
        EXPECT_EQ(low.Unwrap().faces, high.Unwrap().faces);
        EXPECT_GT(low.Unwrap().faces[0][0].x, 0.0F);
    }
}

TEST_F(ForwardReflectionIrradianceInput, ReceiverHalfSpaceRejectsTheProbeBehindTheNormal) {
    using namespace duct;
    const auto light = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::DirectionalLight>(
                        light, scene::DirectionalLight{.intensity = 0, .ambientStrength = 0})
                    .IsOk());
    SetWallMaterial(MaterialAlphaMode::Opaque, true, 1, {1, 1, 1});
    auto data = tests::MakeUniformIrradianceVolume(
        {0x9150, ++sequence}, {.bounds = {{-6, -4, -4}, {6, 4, 4}}, .counts = {2, 1, 1}});
    data.irradiance.clear();
    const auto append = [](auto& bytes, float value) {
        const auto bits = math::FloatToHalfBits(value);
        bytes.push_back(static_cast<std::byte>(bits & 255));
        bytes.push_back(static_cast<std::byte>(bits >> 8));
    };
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 16; ++x) {
            append(data.irradiance, x < 8 ? math::kPi : 0);
            append(data.irradiance, x >= 8 ? math::kPi : 0);
            append(data.irradiance, 0);
            append(data.irradiance, 1);
        }
    const auto captured = CaptureWithIrradiance(std::move(data), {});
    ASSERT_TRUE(captured.IsOk()) << FormatError(captured.GetError());
    const auto pixel = captured.Unwrap().faces[0][16 * 32 + 16];
    // At x=2 with inward Ng, only the red probe at x=-3 contributes; green is emissive only.
    EXPECT_NEAR(pixel.x, .25F + .96F, .008F);
    EXPECT_NEAR(pixel.y, .25F, .008F);
    EXPECT_NEAR(pixel.z, .25F, .003F);
}

TEST_F(ForwardReflectionIrradianceInput, BoundaryFacesSelectVolumeByTheReceiverPosition) {
    using namespace duct;
    ASSERT_NO_FATAL_FAILURE(SetGlobalIrradiance());
    SetWallMaterial(MaterialAlphaMode::Opaque, true, 1, {1, 1, 1});
    const auto author = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(author, {.scale = {4, 4, 4}}).IsOk());
    ASSERT_TRUE(
        scene.world
            .AddComponent<scene::IrradianceVolume>(author, scene::IrradianceVolume{.spacing = 8})
            .IsOk());
    auto data = tests::MakeUniformIrradianceVolume(
        *scene.scene.GetSceneId(author),
        resource::MakeIrradianceGrid({{-2, -2, -2}, {2, 2, 2}}, 8).Unwrap());
    const auto handle = scene.resources.RegisterLoaded(
        "/capture/boundary_main", resource::IrradianceVolumeResource(std::move(data)));
    ASSERT_TRUE(handle.IsOk()) << FormatError(handle.GetError());
    auto volume = std::make_shared<scene_renderer::RenderIrradianceVolume>();
    *volume = handle.Unwrap();
    for (const bool inward : {true, false}) {
        SCOPED_TRACE(inward ? "inward front face" : "outward flipped back face");
        const float3 position = inward ? float3{} : float3{3, 0, 0};
        // Both rays hit the same x=2 boundary, owned by [-2,2] regardless of facing.
        const float expected = .25F;
        const auto captured = CaptureWithIrradiance(position, 0, 2);
        ASSERT_TRUE(captured.IsOk()) << FormatError(captured.GetError());
        EXPECT_NEAR(captured.Unwrap().faces[inward ? 0 : 1][16 * 32 + 16].x, expected, .015F);
        auto camera = MakeExternalCameraView().Unwrap();
        camera.cameraPosition = position;
        camera.viewMatrix = float4x4::TryLookAt(position, {2, 0, 0}, {0, 1, 0}).Unwrap();
        camera.projectionMatrix = float4x4::Ortho(-.4F, .4F, -.4F, .4F, .05F, 20);
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        const auto image = RenderAndReadViewport(
            *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, camera, {},
            {{.outputId = {"forward_transparency.viewport"},
              .camera = render_runtime::ViewExternalCamera{camera},
              .extent = {kCaptureWidth, kCaptureHeight},
              .irradianceVolume = volume}});
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        EXPECT_NEAR(ReadPixel(image.Unwrap(), 64, 64).r, AcesByte(expected), 2);
    }
}

} // namespace duct::tests::rendering::forward_fixture
