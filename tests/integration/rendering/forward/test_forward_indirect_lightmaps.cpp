#include "csm_quality_evidence.h"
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
#include "runtime-app/runtime_project_scene.h"
#include "tests/integration/rendering/bake/irradiance_product_frame.h"
#include "tests/integration/rendering/bake/irradiance_scene_evidence.h"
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

#include "forward_surface_fixture.h"

namespace duct::tests::rendering::forward_fixture {

TEST_F(ForwardIndirectLighting, BlackEnvironmentHasCoverageInsteadOfConstantAmbientFallback) {
    ASSERT_TRUE(Prepare(255, false, {}, 0).IsOk());
    auto image = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    const auto pixel = ReadPixel(image.Unwrap(), 64, 64);
    EXPECT_EQ(pixel.r, 0);
    EXPECT_EQ(pixel.g, 0);
    EXPECT_EQ(pixel.b, 0);
}

TEST_F(ForwardIndirectLighting, IrradianceIsDividedByPiOnceWithoutAddingConstantAmbient) {
    // Half-float 0x4248 is 3.140625, an independently specified E close to pi.
    ASSERT_TRUE(Prepare(255, false, {}, 0x4248).IsOk());
    auto image = Capture(duct::render::IndirectLightingView::IndirectOnly);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    const auto pixel = ReadPixel(image.Unwrap(), 64, 64);
    const float expected = AcesByte(.96F * 3.140625F / 3.14159265359F);
    EXPECT_NEAR(pixel.r, expected, 1);
    EXPECT_NEAR(pixel.g, expected, 1);
    EXPECT_NEAR(pixel.b, expected, 1);
}

TEST_F(ForwardIndirectLighting, ZeroAoLeavesDirectAndEmissiveVisible) {
    ASSERT_TRUE(Prepare(0, true, {.1F, .2F, .3F}).IsOk());
    auto normal = Capture(duct::render::IndirectLightingView::Normal);
    auto off = Capture(duct::render::IndirectLightingView::IndirectOff);
    auto indirect = Capture(duct::render::IndirectLightingView::IndirectOnly);
    ASSERT_TRUE(normal.IsOk()) << normal.GetError().Message();
    ASSERT_TRUE(off.IsOk()) << off.GetError().Message();
    ASSERT_TRUE(indirect.IsOk()) << indirect.GetError().Message();
    EXPECT_EQ(normal.Unwrap().pixels, off.Unwrap().pixels);
    const auto emissive = ReadPixel(indirect.Unwrap(), 64, 64);
    EXPECT_NEAR(emissive.r, AcesByte(.1F), 1);
    EXPECT_NEAR(emissive.g, AcesByte(.2F), 1);
    EXPECT_NEAR(emissive.b, AcesByte(.3F), 1);
    EXPECT_GT(ReadPixel(normal.Unwrap(), 64, 64).r, emissive.r);
}

TEST_F(ForwardIndirectLighting, AoOnlyShowsLinearMaterialFactorWithoutLightingOrTonemap) {
    ASSERT_TRUE(Prepare(64, true, {1, 0, 0}).IsOk());
    auto image = Capture(duct::render::IndirectLightingView::AOOnly);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    const auto pixel = ReadPixel(image.Unwrap(), 64, 64);
    EXPECT_NEAR(pixel.r, 64, 1);
    EXPECT_EQ(pixel.r, pixel.g);
    EXPECT_EQ(pixel.r, pixel.b);
}

TEST_F(ForwardIndirectLighting, InvalidAmbientOcclusionRejectsMainViewsButNotProbeCapture) {
    using namespace duct;
    ASSERT_TRUE(Prepare(153, false, {}, 0).IsOk());
    scene_->world.ForEachEntityWith<scene::EnvironmentComponent>(
        [](ecs::EntityHandle, scene::EnvironmentComponent& environment) {
            environment.aoRadius = 0.0F;
        });
    const auto rejected = Capture(render::IndirectLightingView::Normal);
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(rejected.GetError().Message().find("Ambient Occlusion Radius"),
              std::string_view::npos);

    auto& ctx = setup_->context;
    const auto camera = MakeExternalCameraView().Unwrap();
    {
        const auto captured =
            RenderAndReadViewport(*ctx.platform, *ctx.device, ctx.primaryPresentationTarget,
                                  *scene_->runtime, *scene_->lifecycle, camera, {},
                                  {{.outputId = {"forward.ao.capture"},
                                    .camera = render_runtime::ViewExternalCamera{camera},
                                    .extent = {kCaptureWidth, kCaptureHeight},
                                    .captureReflectionRadiance = true,
                                    .enableDepthNormalPrepass = true}});
        EXPECT_TRUE(captured.IsOk()) << FormatError(captured.GetError());
    }
}

TEST_F(ForwardIndirectLighting, SceneExposureAppliesEVAndCompensationBeforeTonemap) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, false, {.125F, .125F, .125F}, 0).IsOk());
    scene::EnvironmentComponent* exposure = nullptr;
    scene_->world.ForEachEntityWith<scene::EnvironmentComponent>(
        [&](ecs::EntityHandle, scene::EnvironmentComponent& value) { exposure = &value; });
    ASSERT_NE(exposure, nullptr);
    for (const auto& setting : std::array{std::array{0.F, 0.F, 1.F}, std::array{2.F, 0.F, .25F},
                                          std::array{-2.F, 0.F, 4.F}, std::array{2.F, 1.F, .5F}}) {
        SCOPED_TRACE(setting[0]);
        SCOPED_TRACE(setting[1]);
        exposure->manualEV = setting[0];
        exposure->compensationEV = setting[1];
        auto image = Capture(render::IndirectLightingView::Normal);
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        EXPECT_NEAR(ReadPixel(image.Unwrap(), 64, 64).r, AcesByte(.125F * setting[2]), 1);
    }
    exposure->exposureMode = scene::ExposureMode::Auto;
    exposure->minEV = 3.0F;
    exposure->compensationEV = 1.0F;
    auto autoImage = Capture(render::IndirectLightingView::Normal);
    ASSERT_TRUE(autoImage.IsOk()) << FormatError(autoImage.GetError());
    EXPECT_NEAR(ReadPixel(autoImage.Unwrap(), 64, 64).r, AcesByte(.125F * .25F), 1);

    exposure->maxEV = 2.0F;
    const auto invalid = Capture(render::IndirectLightingView::Normal);
    ASSERT_TRUE(invalid.IsErr());
    EXPECT_EQ(invalid.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(invalid.GetError().Message().find("Min EV"), std::string_view::npos);
}

TEST_F(ForwardIndirectLighting, SceneExposureDoesNotAffectAoOnlyOrMaterialThumbnail) {
    using namespace duct;
    ASSERT_TRUE(Prepare(64, true, {.25F, .25F, .25F}, 0).IsOk());
    scene::EnvironmentComponent* exposure = nullptr;
    scene_->world.ForEachEntityWith<scene::EnvironmentComponent>(
        [&](ecs::EntityHandle, scene::EnvironmentComponent& value) { exposure = &value; });
    ASSERT_NE(exposure, nullptr);
    editor::ThumbnailPreview thumbnail;
    ASSERT_TRUE(thumbnail.Initialize(*scene_->runtime).IsOk());
    const AssetId mesh{0x8101, 0}, material{0x8102, 0};
    editor::PreparedThumbnail content{.mesh = mesh, .materials = {material}};
    content.resources.push_back(
        {mesh, "/indirect/quad.mesh", MakeQuadMesh(-.75F, .75F, -.75F, .75F)});
    content.resources.push_back({material, "/indirect/white.material",
                                 MaterialResource({1, 1, 1, 1}, 0, 1, 1, {.25F, .25F, .25F}, {})});
    auto adopted = thumbnail.Adopt(std::move(content), scene_->resources);
    EXPECT_TRUE(adopted.IsOk()) << FormatError(adopted.GetError());
    const auto preview = thumbnail.Request(render::FrameKind::Scene, {});
    auto& context = setup_->context;
    const auto camera = MakeExternalCameraView().Unwrap();
    const auto readPreview = [&] {
        return RenderAndReadViewport(
            *context.platform, *context.device, context.primaryPresentationTarget, *scene_->runtime,
            *scene_->lifecycle, camera, {},
            {preview,
             {.outputId = {"forward_transparency.viewport"},
              .camera = render_runtime::ViewExternalCamera{camera},
              .extent = {kCaptureWidth, kCaptureHeight},
              .enableDepthNormalPrepass = true}},
            nullptr, {}, nullptr, {}, [&](frame_graph::Graph& graph) -> Result<void> {
                EXPECT_FALSE(preview.enableDepthNormalPrepass);
                EXPECT_FALSE(
                    scene_->runtime->GetPublishedSceneViewNormal(preview.outputId).has_value());
                EXPECT_TRUE(std::ranges::none_of(
                    graph.GetBuilder().GetDeclarations(), [&](const auto& pass) {
                        return pass.name == "scene_depth_normal/" + preview.outputId.value ||
                               (pass.name.starts_with("gtao_") &&
                                pass.name.ends_with("/" + preview.outputId.value));
                    }));
                return Result<void>::Ok();
            });
    };
    exposure->compensationEV = -8.0F;
    auto lowAo = Capture(render::IndirectLightingView::AOOnly);
    auto lowPreview = readPreview();
    exposure->compensationEV = 0.0F;
    auto neutralAo = Capture(render::IndirectLightingView::AOOnly);
    exposure->compensationEV = 8.0F;
    auto highAo = Capture(render::IndirectLightingView::AOOnly);
    auto highPreview = readPreview();
    EXPECT_TRUE(thumbnail.Shutdown(*scene_->runtime).IsOk());
    ASSERT_TRUE(lowAo.IsOk()) << FormatError(lowAo.GetError());
    ASSERT_TRUE(neutralAo.IsOk()) << FormatError(neutralAo.GetError());
    ASSERT_TRUE(highAo.IsOk()) << FormatError(highAo.GetError());
    EXPECT_EQ(lowAo.Unwrap().pixels, neutralAo.Unwrap().pixels);
    ASSERT_TRUE(lowPreview.IsOk()) << FormatError(lowPreview.GetError());
    ASSERT_TRUE(highPreview.IsOk()) << FormatError(highPreview.GetError());
    EXPECT_EQ(lowAo.Unwrap().pixels, highAo.Unwrap().pixels);
    EXPECT_NEAR(ReadPixel(lowAo.Unwrap(), 64, 64).r, 64, 1);
    EXPECT_EQ(lowPreview.Unwrap().pixels, highPreview.Unwrap().pixels);
    EXPECT_GT(ReadPixel(lowPreview.Unwrap(), 64, 64).r, 16);
}

TEST_F(ForwardIndirectLighting, UnoccludedAoOnlyIsWhite) {
    ASSERT_TRUE(Prepare(255, true, {0, 1, 0}).IsOk());
    auto image = Capture(duct::render::IndirectLightingView::AOOnly);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    const auto pixel = ReadPixel(image.Unwrap(), 64, 64);
    EXPECT_EQ(pixel.r, 255);
    EXPECT_EQ(pixel.g, 255);
    EXPECT_EQ(pixel.b, 255);
}

TEST_F(ForwardIndirectLighting, TwoViewsAndAnAttachedPlayWorldKeepIndependentModesAcrossFrames) {
    ASSERT_TRUE(Prepare(64).IsOk());
    // Diagnostic modules may first be requested after the creation-time library is gone.
    scene_->shaderLibrary.reset();
    duct::ecs::World playWorld;
    duct::scene::World playScene(playWorld);
    duct::scene::ComputeWorldTransforms playTransforms(playWorld);
    ASSERT_TRUE(scene_->scene.InitializeSnapshotCodecs().IsOk());
    auto cloned = scene_->scene.CloneTo(playScene);
    ASSERT_TRUE(cloned.IsOk()) << cloned.GetError().Message();
    auto attached = scene_->runtime->AttachWorld(
        {.world = &playWorld, .sceneWorld = &playScene, .computeWorldTransforms = &playTransforms});
    ASSERT_TRUE(attached.IsOk()) << attached.GetError().Message();
    auto camera = MakeExternalCameraView();
    ASSERT_TRUE(camera.IsOk());
    std::vector<duct::render_runtime::ViewRequest> views{
        {.outputId = {"forward_transparency.viewport"},
         .camera = duct::render_runtime::ViewExternalCamera{camera.Unwrap()},
         .extent = {kCaptureWidth, kCaptureHeight}},
        {.outputId = {"indirect.play"},
         .world = duct::render_runtime::ViewAttachedWorld{attached.Unwrap()},
         .camera = duct::render_runtime::ViewExternalCamera{camera.Unwrap()},
         .indirectLightingView = duct::render::IndirectLightingView::AOOnly,
         .extent = {kCaptureWidth + 1, kCaptureHeight}}};
    std::optional<std::vector<std::byte>> firstPlay;
    std::optional<std::vector<std::byte>> firstEditor;
    for (auto mode : {duct::render::IndirectLightingView::Normal,
                      duct::render::IndirectLightingView::IndirectOff,
                      duct::render::IndirectLightingView::Normal}) {
        views[0].indirectLightingView = mode;
        auto editor =
            RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                                  setup_->context.primaryPresentationTarget, *scene_->runtime,
                                  *scene_->lifecycle, camera.Unwrap(), {}, views);
        ASSERT_TRUE(editor.IsOk()) << editor.GetError().Message();
        auto play = ReadViewportColor(*setup_->context.device, *scene_->runtime, views[1].outputId);
        ASSERT_TRUE(play.IsOk()) << play.GetError().Message();
        EXPECT_EQ(play.Unwrap().width, kCaptureWidth + 1);
        EXPECT_EQ(play.Unwrap().pixels.size(),
                  (kCaptureWidth + 1) * kCaptureHeight * kBytesPerPixel);
        if (!firstPlay)
            firstPlay = play.Unwrap().pixels;
        EXPECT_EQ(play.Unwrap().pixels, *firstPlay);
        const auto center = ReadPixel(editor.Unwrap(), 64, 64);
        if (mode == duct::render::IndirectLightingView::IndirectOff)
            EXPECT_EQ(center.r, 0);
        else
            EXPECT_GT(center.r, 0);
        if (mode == duct::render::IndirectLightingView::Normal) {
            if (!firstEditor)
                firstEditor = editor.Unwrap().pixels;
            EXPECT_EQ(editor.Unwrap().pixels, *firstEditor);
        }
        EXPECT_NEAR(ReadPixel(play.Unwrap(), 64, 64).r, 64, 1);
    }
    ASSERT_TRUE(scene_->runtime->DetachWorld(attached.Unwrap()).IsOk());
}

class ForwardLightmaps : public ForwardLocalReflections {
  protected:
    using Gi = duct::scene_renderer::RenderIrradianceVolume;
    using MeshHandle = duct::resource::Handle<MeshResource>;
    using AtlasHandle = duct::resource::Handle<duct::resource::LightmapResource>;
    std::optional<duct::tests::TempDir> temp_;
    std::array<AtlasHandle, 3> atlases_{};
    std::array<duct::ecs::EntityHandle, 2> receivers_{};
    duct::ecs::EntityHandle point_{};
    std::array<std::shared_ptr<const Gi>, 3> probes_;
    duct::scene::LightmapSet input_;
    duct::core::ArtifactId bound_{};
    duct::core::ArtifactId reimport_{};
    duct::core::AssetId mesh_{};
    MeshHandle old_{};
    MeshHandle updated_{};

    auto Activate(bool reimport) -> duct::Result<void> {
        using namespace duct;
        const auto fixture =
            std::filesystem::path(DUCT_REFLECTION_FIXTURE_DIR).parent_path() / "lightmaps";
        std::error_code ec;
        if (!std::filesystem::copy_file(
                fixture / (reimport ? "receiver-reimport.ductmesh" : "receiver-bound.ductmesh"),
                temp_->Path() / "receiver.ductmesh",
                std::filesystem::copy_options::overwrite_existing, ec)) {
            return Result<void>::Err(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::IO);
        }
        resource::AssetManifest manifest;
        manifest.rootMeshAssetId = mesh_;
        manifest.assets.push_back({mesh_, reimport ? reimport_ : bound_,
                                   "duct.resource.MeshResource", "receiver.ductmesh",
                                   resource::asset_kind_ids::kMesh, 0});
        DUCT_TRY_ASSIGN(auto mounted, resource::MountAssetManifest(manifest, scene_->assets,
                                                                   {.virtualRoot = "/receivers",
                                                                    .rebindChangedPaths = true}));
        EXPECT_EQ(mounted.reboundCount, reimport ? 1U : 0U);
        return Result<void>::Ok();
    }

    auto Prefill(unsigned i, float3 a, float3 b, float3 direction = {}, float valid = 1)
        -> duct::Result<AtlasHandle> {
        using namespace duct;
        std::array<std::uint16_t, 8 * 8 * 4> rgba{};
        for (unsigned pixel = 0; pixel < 32; ++pixel) {
            const auto c = pixel % 8 < 4 ? a : b;
            unsigned channel = 0;
            for (float v : {c.x, c.y, c.z, valid})
                rgba[4 * pixel + channel++] = math::FloatToHalfBits(v);
            rgba[4 * (pixel + 32)] = math::FloatToHalfBits(direction.x);
            rgba[4 * (pixel + 32) + 1] = math::FloatToHalfBits(direction.y);
            rgba[4 * (pixel + 32) + 2] = math::FloatToHalfBits(direction.z);
        }
        const auto data = std::as_bytes(std::span(rgba));
        resource::LightmapResourceDesc desc{.pageWidth = 8, .pageHeight = 4};
        for (const auto& [entity, surface] : input_.surfaces)
            desc.surfaces.push_back({.entity = entity,
                                     .mesh = surface.mesh,
                                     .artifact = surface.artifact,
                                     .uvScaleBias = surface.uvScaleBias});
        std::ranges::sort(desc.surfaces, {},
                          [](const auto& row) { return std::pair{row.entity.hi, row.entity.lo}; });
        desc.planes = resource::LightmapPlaneSource::FromMemory(
            std::vector<std::byte>(data.begin(), data.end()));
        return scene_->resources.RegisterLoaded("/lightmaps/atlas" + std::to_string(i),
                                                resource::LightmapResource(std::move(desc)));
    }

    auto PrepareReceivers() -> duct::Result<void> {
        using namespace duct;
        DUCT_TRY(PrepareLocal(1.0F, DUCT_SHADER_DIR, 0, false, false, false, false));
        DUCT_TRY_ASSIGN(auto temp, tests::TempDir::Create("forward_lightmap"));
        temp_.emplace(std::move(temp));
        auto& sc = *scene_;
        DUCT_TRY(sc.vfs.Mount({.virtualRoot = "/receivers", .physicalRoot = temp_->Path()}));
        DUCT_TRY_ASSIGN(mesh_, core::ParseAssetId("d4946167-c377-488d-9ef3-291fb47e092d"));
        DUCT_TRY_ASSIGN(bound_, core::ParseArtifactId("8c5d5ab9-0d61-8010-9b01-387d17c2e7f6"));
        DUCT_TRY_ASSIGN(reimport_, core::ParseArtifactId("6e602518-1954-825a-8fc0-0927a90be1db"));
        DUCT_TRY(Activate(false));
        DUCT_TRY_ASSIGN([[maybe_unused]] auto classic,
                        sc.resources.Load<MeshResource>("/receivers/receiver.ductmesh"));
        DUCT_TRY_ASSIGN(old_, resource::LoadMeshArtifact(mesh_, sc.assets, sc.resources));
        for (unsigned i = 0; i < 2; ++i) {
            const core::SceneEntityId id{0x7e00, i + 1U};
            DUCT_TRY_ASSIGN(receivers_[i], sc.scene.CreateEntityWithId(id));
            DUCT_TRY(sc.scene.SetTransform(receivers_[i], {.position = {i ? .2F : -.9F, -.4F, 0},
                                                           .scale = {.35F, .35F, .35F}}));
            DUCT_TRY_ASSIGN(auto mesh, sc.world.AddComponent<scene::MeshRenderer>(receivers_[i]));
            EXPECT_EQ(mesh.get().mobility, scene::MeshMobility::Movable);
            mesh.get().meshRef.assetId = mesh_;
            mesh.get().materials = {{.assetId = {0x9102, 0}}};
            input_.surfaces.emplace(
                id, scene::LightmapSurface{.mesh = mesh_,
                                           .artifact = bound_,
                                           .uvScaleBias = {.5F, 1, .5F * float(i), 0},
                                           .surfaceSlot = i});
        }
        DUCT_TRY_ASSIGN([[maybe_unused]] auto reflection,
                        AddProbe("red.ductreflection", 1, {-2, -2, -2}, {2, 2, 2}));
        constexpr std::array<float3, 3> energy{{{0, 0, 0}, {.375F, .5F, 1}, {1.25F, .375F, .25F}}};
        for (unsigned i = 0; i < energy.size(); ++i) {
            DUCT_TRY_ASSIGN(auto grid, resource::MakeIrradianceGrid({{-2, -2, -2}, {2, 2, 2}}, 2));
            auto volume = tests::MakeUniformIrradianceVolume({0x7f00, i + 1U}, grid, energy[i]);
            DUCT_TRY_ASSIGN(
                auto handle,
                sc.resources.RegisterLoaded("/lightmaps/gi" + std::to_string(i),
                                            resource::IrradianceVolumeResource(std::move(volume))));
            probes_[i] = std::make_shared<Gi>(handle);
        }
        DUCT_TRY_ASSIGN(auto sun, sc.scene.CreateEntity());
        DUCT_TRY_ASSIGN(auto directional, sc.world.AddComponent<scene::DirectionalLight>(sun));
        directional.get().castsShadow = true;
        directional.get().intensity = .5F;
        directional.get().ambientStrength = 0;
        DUCT_TRY(sc.scene.SetTransform(sun, {.rotation = math::Quat{1, 0, 0, 0}}));
        DUCT_TRY_ASSIGN(point_, sc.scene.CreateEntity());
        DUCT_TRY(sc.scene.SetTransform(point_, {.position = {-.6F, 0, 1}}));
        DUCT_TRY_ASSIGN(auto pl, sc.world.AddComponent<scene::PointLight>(point_));
        pl.get().intensity = .5F;
        pl.get().color = {0, 1, 0};
        DUCT_TRY_ASSIGN(auto spot, sc.scene.CreateEntity());
        DUCT_TRY(sc.scene.SetTransform(
            spot, {.position = {.5F, 0, 1}, .rotation = math::Quat{1, 0, 0, 0}}));
        DUCT_TRY_ASSIGN(auto sl, sc.world.AddComponent<scene::SpotLight>(spot));
        sl.get().intensity = .5F;
        sl.get().color = {0, 0, 1};
        DUCT_TRY_ASSIGN(atlases_[0], Prefill(0, {1, .25F, .125F}, {.125F, .75F, .375F}));
        DUCT_TRY_ASSIGN(atlases_[1], Prefill(1, {.25F, 1.5F, .5F}, {.125F, .75F, .375F}));
        DUCT_TRY_ASSIGN(atlases_[2], Prefill(2, {}, {}));
        return Result<void>::Ok();
    }

    auto Receiver(unsigned i) -> duct::scene::MeshRenderer& {
        return *scene_->world.TryGetComponent<duct::scene::MeshRenderer>(receivers_[i]);
    }

    auto Draw(std::string_view name, unsigned probe, std::optional<unsigned> atlas,
              bool omitRight = false) -> duct::Result<LinearFrame> {
        using namespace duct;
        std::shared_ptr<const scene::LightmapSet> snapshot;
        if (atlas) {
            auto set = std::make_shared<scene::LightmapSet>(input_);
            set->atlas = atlases_[*atlas];
            if (omitRight)
                set->surfaces.erase(core::SceneEntityId{0x7e00, 2});
            snapshot = std::move(set);
        }
        DUCT_TRY(scene_->scene.SetLightmaps(std::move(snapshot)));
        DUCT_TRY_ASSIGN(auto frame, CaptureLinear(2, probes_[probe]));
        EXPECT_FALSE(scene_->runtime->GetFrameDiagnostics().reflectionProbes.empty());
        EXPECT_EQ((frame.table[13] & 0x7fffffffU) + (frame.table[29] & 0x7fffffffU), 1U);
        EXPECT_TRUE(
            std::ranges::any_of(std::span(frame.table).subspan(32), [](auto v) { return v != 0; }));
        DUCT_TRY_ASSIGN(auto output, tests::rendering::detail::CurrentGpuGateEvidenceRoot());
        if (output) {
            std::vector<std::byte> hdr;
            for (std::uint32_t y = 0; y < kExtent.height; ++y) {
                const auto start = frame.image.begin() + std::size_t(y) * frame.rowPitch;
                hdr.insert(hdr.end(), start, start + kExtent.width * 8);
            }
            DUCT_TRY(tests::rendering::detail::WriteEvidenceBytes(
                *output, std::string(name) + ".rgba16f", hdr));
            DUCT_TRY(tests::rendering::detail::WriteEvidenceBytes(
                *output, std::string(name) + ".rgba8", frame.display.pixels));
        }
        return Result<LinearFrame>::Ok(std::move(frame));
    }
};

TEST_F(ForwardLightmaps, LargeAtlasBindsOnlyAfterFourUploadFrames) {
    using namespace duct;
    const auto prepared = PrepareReceivers();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    Receiver(0).mobility = Receiver(1).mobility = scene::MeshMobility::Static;
    const auto unlightmapped = Draw("before-large-atlas", 1, {});
    ASSERT_TRUE(unlightmapped.IsOk()) << FormatError(unlightmapped.GetError());
    const auto reference = Draw("small-reference-atlas", 1, 0);
    ASSERT_TRUE(reference.IsOk()) << FormatError(reference.GetError());
    ASSERT_GT(Sample(reference.Unwrap(), 28, 49, 0),
              Sample(unlightmapped.Unwrap(), 28, 49, 0) + .03F);

    constexpr std::uint32_t edge = 1024;
    constexpr std::size_t pixelsPerLayer = std::size_t{edge} * edge;
    std::vector<std::uint16_t> image(4 * pixelsPerLayer * 4);
    constexpr std::array<float3, 2> irradiance{{{1, .25F, .125F}, {.125F, .75F, .375F}}};
    auto set = std::make_shared<scene::LightmapSet>(input_);
    resource::LightmapResourceDesc desc{.pageWidth = edge, .pageHeight = edge, .pageCount = 2};
    for (std::uint32_t page = 0; page < 2; ++page) {
        const core::SceneEntityId id{0x7e00, page + 1};
        auto& surface = set->surfaces.at(id);
        surface.pageIndex = page;
        surface.uvScaleBias = {1, 1, 0, 0};
        desc.surfaces.push_back({.entity = id,
                                 .mesh = surface.mesh,
                                 .artifact = surface.artifact,
                                 .uvScaleBias = surface.uvScaleBias,
                                 .pageIndex = page});
        const auto e = irradiance[page];
        const std::array rgba{math::FloatToHalfBits(e.x), math::FloatToHalfBits(e.y),
                              math::FloatToHalfBits(e.z), math::FloatToHalfBits(1.F)};
        for (std::size_t px = 0; px < pixelsPerLayer; ++px)
            std::ranges::copy(rgba, image.begin() + (2 * page * pixelsPerLayer + px) * 4);
    }
    const auto bytes = std::as_bytes(std::span{image});
    desc.planes = resource::LightmapPlaneSource::FromMemory({bytes.begin(), bytes.end()});
    const auto atlas = scene_->resources.RegisterLoaded(
        "/lightmaps/large-atlas", resource::LightmapResource{std::move(desc)});
    ASSERT_TRUE(atlas.IsOk()) << FormatError(atlas.GetError());
    set->atlas = atlas.Unwrap();
    ASSERT_TRUE(scene_->scene.SetLightmaps(set).IsOk());

    const auto uploaded = [&] {
        return setup_->context.gpuRuntime->CaptureUploadSubmissionDiagnostics().stagingCopyBytes;
    };
    for (std::size_t frame = 1; frame <= 4; ++frame) {
        SCOPED_TRACE(frame);
        const auto before = uploaded();
        const auto current = CaptureLinear(2, probes_[1]);
        ASSERT_TRUE(current.IsOk()) << FormatError(current.GetError());
        const auto copyBytes = uploaded() - before;
        EXPECT_EQ(copyBytes, 8U * 1024 * 1024 + (frame == 4 ? 48U : 0U));
        const auto& expected = frame == 4 ? reference.Unwrap() : unlightmapped.Unwrap();
        const auto& drawn = current.Unwrap();
        for (const auto x : {28U, 99U})
            for (const auto channel : {0U, 1U, 2U})
                EXPECT_NEAR(Sample(drawn, x, 49, channel), Sample(expected, x, 49, channel), .002F);
        std::printf("[LIGHTMAP_STREAM] frame=%zu bytes=%llu resident=%d\n", frame,
                    static_cast<unsigned long long>(copyBytes), frame == 4 ? 1 : 0);
    }
}

TEST_F(ForwardLightmaps, DirectionalPageModulatesForPerturbedNormalOnly) {
    using namespace duct;
    auto setup = PrepareReceivers();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    Receiver(0).mobility = Receiver(1).mobility = scene::MeshMobility::Static;
    const auto directed = Prefill(3, {1, .25F, .125F}, {.125F, .75F, .375F}, {0, 0, .5F});
    ASSERT_TRUE(directed.IsOk()) << FormatError(directed.GetError());
    atlases_[1] = directed.Unwrap();
    const auto neutral = Draw("neutral-normal-neutral-page", 1, 0);
    const auto neutralDirected = Draw("neutral-normal-directional-page", 1, 1);
    ASSERT_TRUE(neutral.IsOk()) << FormatError(neutral.GetError());
    ASSERT_TRUE(neutralDirected.IsOk()) << FormatError(neutralDirected.GetError());
    EXPECT_NEAR(Sample(neutralDirected.Unwrap(), 28, 49, 0), Sample(neutral.Unwrap(), 28, 49, 0),
                .002F);

    // Tangent-space N = (0.6, 0, 0.8), geometric n = +Z and L1 = 0.5 * +Z give gain 0.9.
    const AssetId normalId{0x9160, 11}, materialId{0x9160, 12};
    const std::array rgba{math::FloatToHalfBits(.8F), math::FloatToHalfBits(.5F),
                          math::FloatToHalfBits(.9F), math::FloatToHalfBits(1)};
    const auto bytes = std::as_bytes(std::span{rgba});
    using Texture = resource::TextureResource;
    auto normal = scene_->resources.RegisterLoaded(
        "/lightmaps/tilted_normal", Texture{1, 1, resource::TextureFormat::R16G16B16A16_SFloat,
                                            std::vector<std::byte>{bytes.begin(), bytes.end()}});
    ASSERT_TRUE(normal.IsOk()) << FormatError(normal.GetError());
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(normalId, "/lightmaps/tilted_normal",
                                   resource::Traits<Texture>::GetTypeHash())
                    .IsOk());
    resource::MaterialTextureSlots slots;
    slots.normalMap.texture.assetId = normalId;
    auto material = scene_->resources.RegisterLoaded(
        "/lightmaps/test_material", MaterialResource({1, 1, 1, 1}, 0, 1, 1, {}, slots));
    ASSERT_TRUE(material.IsOk()) << FormatError(material.GetError());
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(materialId, "/lightmaps/test_material",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    Receiver(0).materials = {{.assetId = materialId}};
    const auto tilted = Draw("tilted-normal-neutral-page", 1, 0);
    const auto tiltedDirected = Draw("tilted-normal-directional-page", 1, 1);
    ASSERT_TRUE(tilted.IsOk()) << FormatError(tilted.GetError());
    ASSERT_TRUE(tiltedDirected.IsOk()) << FormatError(tiltedDirected.GetError());
    EXPECT_NEAR(Sample(tiltedDirected.Unwrap(), 28, 49, 0) - Sample(tilted.Unwrap(), 28, 49, 0),
                -.1F * .96F / math::kPi, .002F);
}

TEST_F(ForwardLightmaps, BakedLocalLightSkipsOnlyValidLightmappedSurfaces) {
    using namespace duct;
    auto setup = PrepareReceivers();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    Receiver(0).mobility = Receiver(1).mobility = scene::MeshMobility::Static;
    auto& light = *scene_->world.TryGetComponent<scene::PointLight>(point_);
    const auto realtime = Draw("light-realtime-static", 1, 0);
    ASSERT_TRUE(realtime.IsOk()) << FormatError(realtime.GetError());
    light.baked = true;
    const auto baked = Draw("light-baked-static", 1, 0);
    ASSERT_TRUE(baked.IsOk()) << FormatError(baked.GetError());
    EXPECT_GT(Sample(realtime.Unwrap(), 28, 49, 1) - Sample(baked.Unwrap(), 28, 49, 1), .03F);
    const auto invalid = Prefill(4, {1, .25F, .125F}, {.125F, .75F, .375F}, {}, 0);
    ASSERT_TRUE(invalid.IsOk()) << FormatError(invalid.GetError());
    atlases_[1] = invalid.Unwrap();
    const auto missed = Draw("light-baked-invalid-texel", 1, 1);
    ASSERT_TRUE(missed.IsOk()) << FormatError(missed.GetError());
    Receiver(0).mobility = scene::MeshMobility::Movable;
    const auto movableBaked = Draw("light-baked-movable", 1, 0);
    ASSERT_TRUE(movableBaked.IsOk()) << FormatError(movableBaked.GetError());
    light.baked = false;
    const auto movableRealtime = Draw("light-realtime-movable", 1, 0);
    ASSERT_TRUE(movableRealtime.IsOk()) << FormatError(movableRealtime.GetError());
    EXPECT_NEAR(Sample(movableBaked.Unwrap(), 28, 49, 1),
                Sample(movableRealtime.Unwrap(), 28, 49, 1), .002F);
    EXPECT_NEAR(Sample(missed.Unwrap(), 28, 49, 1), Sample(movableBaked.Unwrap(), 28, 49, 1),
                .002F);
}

TEST_F(ForwardLightmaps, LocalLightToggleRebindsClusteredAndLightmappedInputs) {
    using namespace duct;
    const auto setup = PrepareReceivers();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    Receiver(0).mobility = Receiver(1).mobility = scene::MeshMobility::Static;
    auto& point = *scene_->world.TryGetComponent<scene::PointLight>(point_);
    point.enabled = false;
    scene_->world.ForEachEntityWith<scene::SpotLight>(
        [](auto, scene::SpotLight& spot) { spot.enabled = false; });
    scene_->world.ForEachEntityWith<scene::DirectionalLight>(
        [](auto, scene::DirectionalLight& sun) { sun.intensity = 0; });
    auto lightmaps = std::make_shared<scene::LightmapSet>(input_);
    lightmaps->atlas = atlases_[0];
    ASSERT_TRUE(scene_->scene.SetLightmaps(std::move(lightmaps)).IsOk());

    const auto before = CaptureLinear(0, probes_[1]);
    ASSERT_TRUE(before.IsOk()) << FormatError(before.GetError());
    EXPECT_NEAR(Sample(before.Unwrap(), 28, 49, 1), .96F * .25F / math::kPi, .003F);
    point.enabled = true;
    const auto after = CaptureLinear(1, probes_[1]);
    ASSERT_TRUE(after.IsOk()) << FormatError(after.GetError());
    ASSERT_GT(after.Unwrap().table.size(), 16U);
    EXPECT_TRUE(std::ranges::any_of(std::span(after.Unwrap().table).subspan(16),
                                    [](auto mask) { return mask == 1; }));
    EXPECT_GT(Sample(after.Unwrap(), 28, 49, 1) - Sample(before.Unwrap(), 28, 49, 1), .03F);

    point.enabled = false;
    const auto disabled = CaptureLinear(0, probes_[1]);
    ASSERT_TRUE(disabled.IsOk()) << FormatError(disabled.GetError());
    EXPECT_TRUE(disabled.Unwrap().table.empty());
    EXPECT_EQ(disabled.Unwrap().display.pixels, before.Unwrap().display.pixels);

    point.enabled = true;
    const auto enabledAgain = CaptureLinear(1, probes_[1]);
    ASSERT_TRUE(enabledAgain.IsOk()) << FormatError(enabledAgain.GetError());
    EXPECT_EQ(enabledAgain.Unwrap().table, after.Unwrap().table);
    EXPECT_EQ(enabledAgain.Unwrap().display.pixels, after.Unwrap().display.pixels);
}

TEST_F(ForwardLightmaps, SceneBindingsReplaceProbeAndRejectStaleMesh) {
    using namespace duct;
    log::SetCategoryLevel("D3D12", log::Level::Debug);
    auto setup = PrepareReceivers();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    auto black = Draw("probe-zero", 0, {});
    ASSERT_TRUE(black.IsOk()) << FormatError(black.GetError());
    constexpr float3 probe{.375F, .5F, 1}, probeChange{1.25F, .375F, .25F};
    constexpr float3 a{1, .25F, .125F}, b{.125F, .75F, .375F};
    const auto check = [&](std::string_view name, unsigned gi, std::optional<unsigned> atlas,
                           float3 left, float3 right, bool omitRight = false) {
        auto frame = Draw(name, gi, atlas, omitRight);
        ASSERT_TRUE(frame.IsOk()) << name << ": " << FormatError(frame.GetError());
        float error = 0;
        for (unsigned i = 0; i < 2; ++i) {
            const auto e = i ? right : left;
            const std::array channels{e.x, e.y, e.z};
            for (unsigned y = 43; y < 55; ++y) {
                for (unsigned x = i ? 94 : 21; x < (i ? 109U : 36U); ++x) {
                    for (unsigned c = 0; c < 3; ++c) {
                        const auto delta =
                            Sample(frame.Unwrap(), x, y, c) - Sample(black.Unwrap(), x, y, c);
                        error = (std::max)(error, std::abs(delta - .96F * channels[c] / math::kPi));
                    }
                }
            }
        }
        EXPECT_LE(error, .003F) << name;
        std::printf("Lightmap %.*s max HDR error %.7f\n", int(name.size()), name.data(),
                    double(error));
    };
    ASSERT_NO_FATAL_FAILURE(check("probe-base", 1, {}, probe, probe));
    ASSERT_NO_FATAL_FAILURE(check("probe-change", 2, {}, probeChange, probeChange));
    ASSERT_NO_FATAL_FAILURE(check("default-movable", 1, 0, probe, probe));
    Receiver(0).mobility = Receiver(1).mobility = scene::MeshMobility::Static;
    ASSERT_NO_FATAL_FAILURE(check("valid", 1, 0, a, b));
    EXPECT_EQ(Receiver(0).meshRef.GetCachedHandle(), old_);
    EXPECT_EQ(Receiver(1).meshRef.GetCachedHandle(), old_);
    ASSERT_NO_FATAL_FAILURE(check("atlas-change", 1, 1, {.25F, 1.5F, .5F}, b));
    ASSERT_NO_FATAL_FAILURE(check("valid-probe-change", 2, 0, a, b));
    ASSERT_NO_FATAL_FAILURE(check("valid-black-atlas", 1, 2, {}, {}));
    ASSERT_NO_FATAL_FAILURE(check("unbound-with-valid", 1, 0, a, probe, true));
    Receiver(0).mobility = scene::MeshMobility::Movable;
    ASSERT_NO_FATAL_FAILURE(check("dynamic-unbound", 1, 0, probe, probe, true));
    Receiver(0).mobility = scene::MeshMobility::Static;
    auto reimport = Activate(true);
    ASSERT_TRUE(reimport.IsOk()) << FormatError(reimport.GetError());
    ASSERT_NO_FATAL_FAILURE(check("stale-retains-atlas", 1, 0, probe, probe));
    EXPECT_EQ(Receiver(0).meshRef.GetCachedHandle(), old_);
    input_.surfaces.at(core::SceneEntityId{0x7e00, 2}).artifact = reimport_;
    ASSERT_NO_FATAL_FAILURE(check("new-binding-before-mesh", 1, 0, probe, probe));
    auto current = resource::LoadMeshArtifact(mesh_, scene_->assets, scene_->resources);
    ASSERT_TRUE(current.IsOk()) << FormatError(current.GetError());
    updated_ = current.Unwrap();
    EXPECT_NE(updated_, old_);
    EXPECT_TRUE(scene_->resources.IsValid(old_));
    EXPECT_TRUE(scene_->resources.IsValid(atlases_[0]));
    ASSERT_NO_FATAL_FAILURE(check("stale-left-rebound-right", 1, 0, probe, b));
    EXPECT_EQ(Receiver(0).meshRef.GetCachedHandle(), updated_);
    EXPECT_EQ(Receiver(1).meshRef.GetCachedHandle(), updated_);
    input_.surfaces.at(core::SceneEntityId{0x7e00, 2}).artifact = bound_;
    ASSERT_NO_FATAL_FAILURE(check("new-mesh-old-bindings", 2, 0, probeChange, probeChange));
    ASSERT_NO_FATAL_FAILURE(check("no-atlas-after", 1, {}, probe, probe));
}

} // namespace duct::tests::rendering::forward_fixture
