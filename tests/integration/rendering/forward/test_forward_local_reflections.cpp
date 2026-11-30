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

TEST_F(ForwardLocalReflections, OneDrawCrossesTwoBoxesAndOutsideReturnsGlobalWithEdgeTransition) {
    ASSERT_TRUE(PrepareLocal().IsOk());
    ASSERT_TRUE(AddProbe("red.ductreflection", 1, {-.5F, -1, -1}, {0, 1, 1}, {-.25F, 0, 0}).IsOk());
    ASSERT_TRUE(AddProbe("green.ductreflection", 2, {0, -1, -1}, {.5F, 1, 1}, {.25F, 0, 0}).IsOk());
    auto image = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    ExpectRgb(image.Unwrap(), 48, 64, {1, 0, 0});
    ExpectRgb(image.Unwrap(), 80, 64, {0, 1, 0});
    ExpectRgb(image.Unwrap(), 18, 64, {0, 0, 1});
    // Pixel 33 has world x=-0.4765625, 0.0234375m inside the left edge. Width=0.1m.
    ExpectRgb(image.Unwrap(), 33, 64, {.234375F, 0, .765625F});
    const auto diagnostics = scene_->runtime->GetFrameDiagnostics();
    ASSERT_EQ(diagnostics.reflectionProbes.size(), 1U);
    EXPECT_EQ(diagnostics.reflectionProbes[0].candidateCount, 2U);
    EXPECT_EQ(diagnostics.reflectionProbes[0].limit, 8U);
    EXPECT_EQ(diagnostics.reflectionProbes[0].specularSources,
              duct::render::IndirectLightingSource::GlobalAndLocalReflection);
}

TEST_F(ForwardLocalReflections, IrradianceSpheresUseRelocatedPositionsNormalEnergyAndInvalidRed) {
    using namespace duct;
    ASSERT_TRUE(PrepareLocal().IsOk());
    const auto entity = scene_->scene.CreateEntity().Unwrap();
    const auto id = *scene_->scene.GetSceneId(entity);
    auto& volume = scene_->world.AddComponent<scene::IrradianceVolume>(entity).Unwrap().get();
    // This finer, off-screen source sorts before the selected scalar-spacing source.
    // All existing expected sphere pixels now also exercise a nonzero packed atlas offset.
    const auto neighbor = scene_->scene.CreateEntity().Unwrap();
    const auto neighborId = *scene_->scene.GetSceneId(neighbor);
    auto other = tests::MakeUniformIrradianceVolume(
        neighborId, resource::MakeIrradianceGrid({{-3, -1, 1}, {-1, 1, 3}}, 1).Unwrap(), {0, 2, 0});
    ASSERT_TRUE(scene_->resources
                    .RegisterLoaded("/preview/neighbor",
                                    resource::IrradianceVolumeResource{std::move(other)})
                    .IsOk());
    const AssetId neighborAsset{0x9401, 3};
    ASSERT_TRUE(
        scene_->assets
            .RegisterAsset(neighborAsset, "/preview/neighbor",
                           resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
            .IsOk());
    ASSERT_TRUE(scene_->world
                    .AddComponent<scene::IrradianceVolume>(
                        neighbor, scene::IrradianceVolume{.spacing = 1,
                                                          .irradiance = {.assetId = neighborAsset}})
                    .IsOk());
    ASSERT_TRUE(
        scene_->scene.SetTransform(neighbor, {.position = {-2, 0, 2}, .scale = {2, 2, 2}}).IsOk());
    auto camera = MakeExternalCameraView().Unwrap();
    for (const bool valid : {true, false}) {
        auto data = tests::MakeUniformIrradianceVolume(
            id, resource::MakeIrradianceGrid({{-1, -1, 1}, {1, 1, 3}}, 8).Unwrap());
        const std::array probe{math::FloatToHalfBits(.5F), math::FloatToHalfBits(.25F),
                               std::uint16_t{0}, math::FloatToHalfBits(valid ? 1.0F : 0.0F)};
        std::memcpy(data.probeData.data() + data.grid.SkyIndex(0) * 8, probe.data(), sizeof(probe));
        for (std::size_t y = 0; y < 8; ++y)
            for (std::size_t x = 0; x < 8; ++x) {
                const auto bits = math::FloatToHalfBits((static_cast<float>(x) - .5F) / 6.0F);
                std::memcpy(data.irradiance.data() + (y * 8 + x) * 8, &bits, sizeof(bits));
            }
        const auto path = valid ? "/preview/irradiance_valid" : "/preview/irradiance_invalid";
        ASSERT_TRUE(scene_->resources
                        .RegisterLoaded(path, resource::IrradianceVolumeResource{std::move(data)})
                        .IsOk());
        const AssetId asset{0x9401, valid ? 1U : 2U};
        ASSERT_TRUE(
            scene_->assets
                .RegisterAsset(asset, path,
                               resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
                .IsOk());
        volume.irradiance = {.assetId = asset};
        std::vector<render_runtime::ViewRequest> views{
            {.outputId = {"forward_transparency.viewport"},
             .camera = render_runtime::ViewExternalCamera{camera},
             .extent = {kCaptureWidth, kCaptureHeight}}};
        const auto capture = [&] {
            return RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                                         setup_->context.primaryPresentationTarget,
                                         *scene_->runtime, *scene_->lifecycle, camera, {}, views);
        };
        auto baseline = capture();
        ASSERT_TRUE(baseline.IsOk()) << FormatError(baseline.GetError());
        views[0].irradianceProbePreview = id;
        auto selected = capture();
        ASSERT_TRUE(selected.IsOk()) << FormatError(selected.GetError());
        // Ortho view maps actual (.5,.25,2) to (96,48); the nominal (0,0,2) stays blue.
        ExpectRgb(selected.Unwrap(), 64, 64, {0, 0, 1});
        if (valid) {
            EXPECT_GT(ReadPixel(selected.Unwrap(), 100, 48).r,
                      ReadPixel(selected.Unwrap(), 92, 48).r + 15);
            EXPECT_NEAR(ReadPixel(selected.Unwrap(), 96, 48).r, AcesByte(.534F / math::kPi), 3);
        } else {
            ExpectRgb(selected.Unwrap(), 96, 48, {1, 0, 0});
            ExpectRgb(selected.Unwrap(), 90, 48, {1, 0, 0});
        }
        // Two-meter spacing uses a .1m radius (6.4px); the old .2m radius covers this pixel.
        EXPECT_EQ(ReadPixel(selected.Unwrap(), 104, 48).r, ReadPixel(baseline.Unwrap(), 104, 48).r);
        views[0].irradianceProbePreview = {};
        auto hidden = capture();
        ASSERT_TRUE(hidden.IsOk());
        EXPECT_EQ(hidden.Unwrap().pixels, baseline.Unwrap().pixels);
        views[0].captureReflectionRadiance = true;
        auto captureWithout = capture();
        ASSERT_TRUE(captureWithout.IsOk());
        views[0].irradianceProbePreview = id;
        auto captureWith = capture();
        ASSERT_TRUE(captureWith.IsOk());
        EXPECT_EQ(captureWith.Unwrap().pixels, captureWithout.Unwrap().pixels);
    }
}

TEST_F(ForwardLocalReflections, BoxOutlinesDistinguishVisibleAndOccludedEdgesWithRotatedCameras) {
    ASSERT_TRUE(PrepareLocal(.5F, DUCT_SHADER_DIR, 1, false, true, true).IsOk());
    auto& device = *setup_->context.device;
    auto pass = duct::render_overlays::WorldLinePass::Create(device, *scene_->shaderLibrary);
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();
    ASSERT_TRUE(scene_->runtime
                    ->ConfigureOverlayPasses({.passes = {{.id = "volume_bounds",
                                                          .readsSceneDepth = true,
                                                          .pass = pass.Unwrap()}}})
                    .IsOk());
    auto evidence = duct::tests::rendering::GpuFailureEvidence::Create("volume-box");
    ASSERT_TRUE(evidence.IsOk());
    ASSERT_TRUE(evidence.Unwrap().MarkCaptureStarted().IsOk());
    for (std::size_t index = 0; const auto eye : {float3{0, 0, 5}, float3{1.1F, .6F, 5}}) {
        SCOPED_TRACE(index);
        auto camera = MakeExternalCameraView().Unwrap();
        camera.cameraPosition = eye;
        camera.viewMatrix = float4x4::TryLookAt(eye, {.2F, .1F, 0}, {0, 1, 0}).Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        auto capture = [&](std::string_view name) {
            const std::vector<duct::render_runtime::ViewRequest> views{
                {.outputId = {"forward_transparency.viewport"},
                 .camera = duct::render_runtime::ViewExternalCamera{camera},
                 .extent = {kCaptureWidth, kCaptureHeight}}};
            auto image = RenderAndReadViewport(
                *setup_->context.platform, device, setup_->context.primaryPresentationTarget,
                *scene_->runtime, *scene_->lifecycle, camera, {}, views);
            if (image.IsOk())
                EXPECT_TRUE(evidence.Unwrap()
                                .WriteRgba8Ppm(
                                    std::filesystem::path("actual") /
                                        (std::to_string(index) + "-" + std::string(name) + ".ppm"),
                                    image.Unwrap().width, image.Unwrap().height,
                                    image.Unwrap().pixels)
                                .IsOk());
            return image;
        };
        ASSERT_TRUE(pass.Unwrap()->SetConfigs({}).IsOk());
        auto baseline = capture("baseline");
        ASSERT_TRUE(baseline.IsOk()) << baseline.GetError().Message();
        std::array configs{duct::render_overlays::WorldLineViewConfig{
            {"forward_transparency.viewport"},
            {{.visibleColor = {1, 0, 1, .4F},
              .occludedColor = {.6F, .2F, .6F, .1F},
              .bounds = {{-.5F, .1F, -.6F}, {.1F, .55F, -.4F}}}}}};
        ASSERT_TRUE(pass.Unwrap()->SetConfigs(configs).IsOk());
        auto behind = capture("behind");
        ASSERT_TRUE(behind.IsOk()) << behind.GetError().Message();
        const auto signal = [&](const ViewportReadback& image) {
            std::uint64_t total = 0;
            for (std::size_t pixel = 0; pixel < image.pixels.size(); pixel += 4)
                for (std::size_t channel = 0; channel < 3; ++channel)
                    total += static_cast<std::uint64_t>(
                        std::abs(std::to_integer<int>(image.pixels[pixel + channel]) -
                                 std::to_integer<int>(baseline.Unwrap().pixels[pixel + channel])));
            return total;
        };
        EXPECT_GT(signal(behind.Unwrap()), 0U) << "Occluded edges must remain faintly visible";
        const duct::math::AABB frontBounds{{-.5F, .1F, .4F}, {.1F, .55F, .6F}};
        configs.front().boxes.front().bounds = frontBounds;
        ASSERT_TRUE(pass.Unwrap()->SetConfigs(configs).IsOk());
        auto front = capture("front");
        ASSERT_TRUE(front.IsOk());
        float minX = kCaptureWidth, minY = kCaptureHeight, maxX = 0, maxY = 0;
        for (unsigned corner = 0; corner < 8; ++corner) {
            const float3 point{corner & 1 ? frontBounds.max.x : frontBounds.min.x,
                               corner & 2 ? frontBounds.max.y : frontBounds.min.y,
                               corner & 4 ? frontBounds.max.z : frontBounds.min.z};
            const auto screen =
                duct::math::TryProjectWorldToScreen(point, camera.viewProjectionMatrix,
                                                    kCaptureWidth, kCaptureHeight)
                    .Unwrap();
            minX = (std::min)(minX, screen.x);
            minY = (std::min)(minY, screen.y);
            maxX = (std::max)(maxX, screen.x);
            maxY = (std::max)(maxY, screen.y);
        }
        std::size_t changed = 0;
        for (std::size_t pixel = 0; pixel < front.Unwrap().pixels.size(); pixel += 4)
            if (!std::equal(front.Unwrap().pixels.begin() + pixel,
                            front.Unwrap().pixels.begin() + pixel + 4,
                            baseline.Unwrap().pixels.begin() + pixel)) {
                ++changed;
                const float x = static_cast<float>((pixel / 4) % kCaptureWidth);
                const float y = static_cast<float>((pixel / 4) / kCaptureWidth);
                EXPECT_GE(x, minX - 2);
                EXPECT_LE(x, maxX + 2);
                EXPECT_GE(y, minY - 2);
                EXPECT_LE(y, maxY + 2);
            }
        EXPECT_GT(changed, 40U) << "The same box in front of the quad must remain visible";
        EXPECT_LT(signal(behind.Unwrap()), signal(front.Unwrap()) * .6)
            << "Occluded edges must be substantially weaker than visible edges";
        configs.front().boxes.front().bounds = {{-1, .1F, -.6F}, {-.4F, .55F, -.4F}};
        ASSERT_TRUE(pass.Unwrap()->SetConfigs(configs).IsOk());
        auto partial = capture("partial");
        ASSERT_TRUE(partial.IsOk());
        std::size_t visiblePixels = 0, occludedPixels = 0;
        for (std::size_t pixel = 0; pixel < partial.Unwrap().pixels.size(); pixel += 4) {
            const int red = std::to_integer<int>(partial.Unwrap().pixels[pixel]);
            const int baseRed = std::to_integer<int>(baseline.Unwrap().pixels[pixel]);
            if (red == baseRed)
                continue;
            const int baseBlue = std::to_integer<int>(baseline.Unwrap().pixels[pixel + 2]);
            if (baseBlue > 20) {
                ++occludedPixels;
                EXPECT_LT(red - baseRed, 60) << "The wall-covered portion must use the faint layer";
            } else {
                ++visiblePixels;
                EXPECT_GT(red - baseRed, 60) << "The exposed portion must use the visible layer";
            }
        }
        EXPECT_GT(visiblePixels, 5U);
        EXPECT_GT(occludedPixels, 5U);
        configs.front().boxes.clear();
        configs.front().segments = {{.visibleColor = {1, 0, 1, .4F},
                                     .occludedColor = {.6F, .2F, .6F, .1F},
                                     .start = {-.75F, .93F, -.55F},
                                     .end = {-.4F, .30F, -.55F}}};
        ASSERT_TRUE(pass.Unwrap()->SetConfigs(configs).IsOk());
        auto line = capture("world-segment");
        ASSERT_TRUE(line.IsOk());
        std::size_t bright = 0, faint = 0;
        for (std::size_t pixel = 0; pixel < line.Unwrap().pixels.size(); pixel += 4) {
            const int red = std::to_integer<int>(line.Unwrap().pixels[pixel]) -
                            std::to_integer<int>(baseline.Unwrap().pixels[pixel]);
            if (red <= 0)
                continue;
            const bool covered = std::to_integer<int>(baseline.Unwrap().pixels[pixel + 2]) > 20;
            if (covered) {
                EXPECT_LT(red, 60);
                ++faint;
            } else {
                EXPECT_GT(red, 60);
                ++bright;
            }
        }
        EXPECT_GT(bright, 5U);
        EXPECT_GT(faint, 5U);
        ASSERT_TRUE(pass.Unwrap()->SetConfigs({}).IsOk());
        auto cleared = capture("cleared");
        ASSERT_TRUE(cleared.IsOk());
        EXPECT_EQ(cleared.Unwrap().pixels, baseline.Unwrap().pixels);
        ++index;
    }
    ASSERT_TRUE(evidence.Unwrap().MarkEvidenceReady().IsOk());
    ASSERT_TRUE(evidence.Unwrap().MarkCompleted().IsOk());
}

TEST_F(ForwardLocalReflections, PreviewSphereSamplesItsOwnCubeAndNeverEntersReflectionCapture) {
    ASSERT_TRUE(PrepareLocal(.5F, DUCT_SHADER_DIR, 1, false, true, true).IsOk());
    // The real editor's grid reads depth after the depth-writing preview pass.
    auto grid = duct::render_overlays::AnalyticGridPass::Create(
        {.device = setup_->context.device.get(), .shaderLibrary = &scene_->shaderLibrary.value()});
    ASSERT_TRUE(grid.IsOk());
    const std::array gridConfigs{duct::render_overlays::AnalyticGridViewConfig{
        {"forward_transparency.viewport"}, {.planeOffset = -1000}}};
    ASSERT_TRUE(grid.Unwrap()->SetConfigs(gridConfigs).IsOk());
    ASSERT_TRUE(
        scene_->runtime
            ->ConfigureOverlayPasses(
                {.passes = {{.id = "grid", .readsSceneDepth = true, .pass = grid.Unwrap()}}})
            .IsOk());
    scene_->world.ForEachEntityWith<duct::scene::EnvironmentComponent>(
        [](auto, auto& environment) { environment.isActive = false; });
    auto target = AddProbe("red.ductreflection", 99);
    ASSERT_TRUE(target.IsOk());
    const auto id = *scene_->scene.GetSceneId(target.Unwrap());
    const auto asset = scene_->world.TryGetComponent<duct::scene::ReflectionProbe>(target.Unwrap())
                           ->reflection.assetId;
    auto path = scene_->assets.GetPath(asset).Unwrap();
    auto handle =
        scene_->resources.FindLoaded<duct::resource::ReflectionProbeResource>(path).Unwrap();
    auto desc = scene_->resources.Get(handle).Unwrap().get().GetDesc();
    // Only +X is red; every other face is black. This is not an expected-value selector.
    const auto bytesPerFace = desc.pixels.size() / 6;
    std::fill(desc.pixels.begin() + bytesPerFace, desc.pixels.end(), std::byte{0});
    auto directional = scene_->resources.RegisterLoaded(
        "/preview/directional", duct::resource::ReflectionProbeResource{std::move(desc)});
    ASSERT_TRUE(directional.IsOk());
    auto& component = *scene_->world.TryGetComponent<duct::scene::ReflectionProbe>(target.Unwrap());
    const AssetId directionalId{0x9201, 99};
    ASSERT_TRUE(
        scene_->assets
            .RegisterAsset(
                directionalId, "/preview/directional",
                duct::resource::Traits<duct::resource::ReflectionProbeResource>::GetTypeHash())
            .IsOk());
    component.reflection.assetId = directionalId;
    // Eight higher-priority candidates exclude this sphere's probe from local shading slots.
    for (std::uint64_t i = 1; i <= 8; ++i)
        ASSERT_TRUE(
            AddProbe("green.ductreflection", i, {-1, -1, -1}, {1, 1, 1}, {}, .1F, 10).IsOk());
    auto camera = MakeExternalCameraView().Unwrap();
    camera.cameraPosition = {4, 0, 0};
    camera.viewMatrix =
        duct::math::float4x4::TryLookAt(camera.cameraPosition, {}, {0, 1, 0}).Unwrap();
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    for (const auto mode : {duct::render::IndirectLightingView::Normal,
                            duct::render::IndirectLightingView::IndirectOff,
                            duct::render::IndirectLightingView::IndirectOnly}) {
        const std::vector<duct::render_runtime::ViewRequest> views{
            {.outputId = {"forward_transparency.viewport"},
             .camera = duct::render_runtime::ViewExternalCamera{camera},
             .indirectLightingView = mode,
             .extent = {kCaptureWidth, kCaptureHeight},
             .clearColor = {.r = .02F, .g = .03F, .b = .04F, .a = 1},
             .reflectionProbePreviews = {id}}};
        auto image = RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                                           setup_->context.primaryPresentationTarget,
                                           *scene_->runtime, *scene_->lifecycle, camera, {}, views);
        ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
        ExpectRgb(image.Unwrap(), 64, 64, {1, 0, 0});
        ExpectRgb(image.Unwrap(), 4, 4, {.02F, .03F, .04F});
    }
    std::vector<duct::render_runtime::ViewRequest> captured{
        {.outputId = {"forward_transparency.viewport"},
         .camera = duct::render_runtime::ViewExternalCamera{camera},
         .extent = {kCaptureWidth, kCaptureHeight},
         .clearColor = {.r = .02F, .g = .03F, .b = .04F, .a = 1},
         .captureReflectionRadiance = true}};
    auto captureWithout =
        RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                              setup_->context.primaryPresentationTarget, *scene_->runtime,
                              *scene_->lifecycle, camera, {}, captured);
    ASSERT_TRUE(captureWithout.IsOk()) << captureWithout.GetError().Message();
    captured[0].reflectionProbePreviews = {id};
    auto captureWith =
        RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                              setup_->context.primaryPresentationTarget, *scene_->runtime,
                              *scene_->lifecycle, camera, {}, captured);
    ASSERT_TRUE(captureWith.IsOk()) << captureWith.GetError().Message();
    EXPECT_EQ(captureWith.Unwrap().pixels, captureWithout.Unwrap().pixels);

    // A complete in-progress snapshot takes precedence over the published red cube.
    auto extracted = duct::scene_renderer::ExtractReflectionProbes(scene_->world, scene_->assets,
                                                                   scene_->resources);
    ASSERT_TRUE(extracted.IsOk());
    auto preview = std::move(extracted).Unwrap();
    const auto green = std::ranges::find(preview, duct::core::SceneEntityId{0x9300, 1},
                                         &duct::scene_renderer::RenderReflectionProbe::sceneEntity);
    const auto targetPreview =
        std::ranges::find(preview, id, &duct::scene_renderer::RenderReflectionProbe::sceneEntity);
    ASSERT_NE(green, preview.end());
    ASSERT_NE(targetPreview, preview.end());
    targetPreview->resource = green->resource;
    captured[0].captureReflectionRadiance = false;
    captured[0].reflectionPreview =
        std::make_shared<const std::vector<duct::scene_renderer::RenderReflectionProbe>>(
            std::move(preview));
    auto progressing =
        RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                              setup_->context.primaryPresentationTarget, *scene_->runtime,
                              *scene_->lifecycle, camera, {}, captured);
    ASSERT_TRUE(progressing.IsOk()) << progressing.GetError().Message();
    ExpectRgb(progressing.Unwrap(), 64, 64, {0, 1, 0});
    // Unbaked shading follows the maintainer's smooth gray-metal reference, not a scene cube.
    auto notBaked = scene_->scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene_->world.AddComponent<duct::scene::ReflectionProbe>(notBaked).IsOk());
    captured[0].reflectionPreview.reset();
    captured[0].reflectionProbePreviews.clear();
    auto withoutMarkers =
        RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                              setup_->context.primaryPresentationTarget, *scene_->runtime,
                              *scene_->lifecycle, camera, {}, captured);
    ASSERT_TRUE(withoutMarkers.IsOk());
    captured[0].reflectionProbePreviews = {*scene_->scene.GetSceneId(notBaked), {0xdead, 0xbeef}};
    auto unavailable =
        RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                              setup_->context.primaryPresentationTarget, *scene_->runtime,
                              *scene_->lifecycle, camera, {}, captured);
    ASSERT_TRUE(unavailable.IsOk()) << unavailable.GetError().Message();
    // Gray-metal reference: soft upper highlight, dark lower-left, weaker bottom bounce.
    // Reference bytes come from the supplied 150x144 image; 20/255 allows its compression
    // and the analytical approximation. Existing cube/background tolerances stay unchanged.
    const std::array referenceSamples{std::array{64, 64, 91}, std::array{64, 57, 224},
                                      std::array{56, 66, 23}, std::array{65, 76, 139}};
    for (const auto& sample : referenceSamples) {
        SCOPED_TRACE(::testing::Message()
                     << "unbaked metal pixel " << sample[0] << ',' << sample[1]);
        const auto pixel = ReadPixel(unavailable.Unwrap(), sample[0], sample[1]);
        // Viewport readback is linear UNorm; the editor displays it through an sRGB target.
        EXPECT_NEAR(255 * duct::math::Color::LinearToSRGB(pixel.r / 255.0F), sample[2], 20);
        EXPECT_NEAR(255 * duct::math::Color::LinearToSRGB(pixel.g / 255.0F), sample[2], 20);
        EXPECT_NEAR(255 * duct::math::Color::LinearToSRGB(pixel.b / 255.0F), sample[2], 20);
    }
    ExpectRgb(unavailable.Unwrap(), 4, 4, {.02F, .03F, .04F});
    // An invalid author volume uses the same placeholder, even with a published red cube.
    auto& invalidProbe =
        *scene_->world.TryGetComponent<duct::scene::ReflectionProbe>(target.Unwrap());
    invalidProbe.blendDistance = -1;
    captured[0].reflectionProbePreviews = {id};
    auto invalid =
        RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                              setup_->context.primaryPresentationTarget, *scene_->runtime,
                              *scene_->lifecycle, camera, {}, captured);
    ASSERT_TRUE(invalid.IsOk()) << invalid.GetError().Message();
    EXPECT_EQ(invalid.Unwrap().pixels, unavailable.Unwrap().pixels);
    invalidProbe.blendDistance = .5F;
    captured[0].reflectionProbePreviews = {{0xdead, 0xbeef}};
    auto missing =
        RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                              setup_->context.primaryPresentationTarget, *scene_->runtime,
                              *scene_->lifecycle, camera, {}, captured);
    ASSERT_TRUE(missing.IsOk()) << missing.GetError().Message();
    EXPECT_EQ(missing.Unwrap().pixels, withoutMarkers.Unwrap().pixels);
    camera.projectionMatrix = duct::math::float4x4::Ortho(-2, 2, -2, 2, .1F, 100);
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    captured[0].camera = duct::render_runtime::ViewExternalCamera{camera};
    captured[0].reflectionProbePreviews = {id};
    auto orthographic =
        RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                              setup_->context.primaryPresentationTarget, *scene_->runtime,
                              *scene_->lifecycle, camera, {}, captured);
    ASSERT_TRUE(orthographic.IsOk()) << orthographic.GetError().Message();
    ExpectRgb(orthographic.Unwrap(), 64, 64, {1, 0, 0});
    ExpectRgb(orthographic.Unwrap(), 4, 4, {.02F, .03F, .04F});
}

TEST_F(ForwardLocalReflections, OverlapSamplesOnlyTheTwoSmallestHighestPriorityBoxes) {
    ASSERT_TRUE(PrepareLocal().IsOk());
    ASSERT_TRUE(
        AddProbe("red.ductreflection", 1, {-.5F, -.5F, -.5F}, {.5F, .5F, .5F}, {}, .1F, -2).IsOk());
    ASSERT_TRUE(
        AddProbe("green.ductreflection", 2, {-.75F, -.75F, -.75F}, {.75F, .75F, .75F}, {}, .1F, -2)
            .IsOk());
    ASSERT_TRUE(
        AddProbe("directions.ductreflection", 3, {-1, -1, -1}, {1, 1, 1}, {}, .1F, -2).IsOk());
    auto image = Capture(duct::render::IndirectLightingView::IndirectOnly);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    ExpectRgb(image.Unwrap(), 64, 64, {.5F, .5F, 0});
    scene_->world.ForEachEntityWith<duct::scene::ReflectionProbe>([](auto, auto& probe) {
        if (probe.reflection.assetId.lo == 1)
            probe.priority = -1;
    });
    image = Capture(duct::render::IndirectLightingView::IndirectOnly);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    ExpectRgb(image.Unwrap(), 64, 64, {1, 0, 0});
}

TEST_F(ForwardLocalReflections, BoxParallaxUsesCapturePositionToAlignDirectionFaces) {
    ASSERT_TRUE(PrepareLocal().IsOk());
    auto added =
        AddProbe("directions.ductreflection", 1, {-1, -1, -.1F}, {1, 1, .1F}, {-.9F, 0, 0}, 0);
    ASSERT_TRUE(added.IsOk());
    auto image = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    ExpectRgb(image.Unwrap(), 64, 64,
              {1, 0, 0}); // Corrected ray hits +X, not the uncorrected blue +Z.
    scene_->world.TryGetComponent<duct::scene::ReflectionProbe>(added.Unwrap())->captureOffset.x =
        .9F;
    image = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    ExpectRgb(image.Unwrap(), 64, 64, {0, 1, 1}); // -X is cyan.
}

TEST_F(ForwardLocalReflections, RoughnessUsesKnownMipColorsWithExplicitLod) {
    for (const auto roughness : {.045F, .5F, 1.0F}) {
        ASSERT_TRUE(PrepareLocal(roughness).IsOk());
        ASSERT_TRUE(AddProbe("roughness.ductreflection", 1).IsOk());
        auto image = Capture(duct::render::IndirectLightingView::Normal);
        ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
        const float3 expected = roughness == .045F ? float3{.91F, .09F, 0}
                                : roughness == .5F ? float3{0, 1, 0}
                                                   : float3{0, 0, 1};
        ExpectRgb(image.Unwrap(), 64, 64, expected);
        ASSERT_TRUE(scene_->Shutdown().IsOk());
    }
}

TEST_F(ForwardLocalReflections, LocalSpecularLeavesGlobalDiffuseIrradianceUnchanged) {
    ASSERT_TRUE(PrepareLocal(.5F, DUCT_SHADER_DIR, 0, true).IsOk());
    ASSERT_TRUE(AddProbe("red.ductreflection", 1).IsOk());
    auto image = Capture(duct::render::IndirectLightingView::IndirectOnly);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    ExpectRgb(image.Unwrap(), 64, 64, {.04F, .96F * 3.140625F / 3.14159265359F, 0});
}

TEST_F(ForwardLocalReflections, SkyVisibilityUsesDirectionRoughnessAndOnlyTheGlobalResidual) {
    using namespace duct;
    for (float roughness : {.045F, .5F, 1.0F}) {
        SCOPED_TRACE(roughness);
        ASSERT_TRUE(PrepareLocal(roughness).IsOk());
        auto& scene = *scene_;
        const core::SceneEntityId volumeId{0x9171, 1};
        const auto entity = scene.scene.CreateEntityWithId(volumeId).Unwrap();
        auto& volume = scene.world.AddComponent<scene::IrradianceVolume>(entity).Unwrap().get();
        ASSERT_TRUE(scene.scene.SetTransform(entity, {.scale = {2, 2, 2}}).IsOk());
        for (bool openForward : {false, true}) {
            auto data = tests::MakeUniformIrradianceVolume(
                volumeId, resource::MakeIrradianceGrid({{-1, -1, -1}, {1, 1, 1}}, 2).Unwrap());
            const auto geometry = resource::MakeIrradianceGeometryLayout(data.grid);
            for (std::uint32_t sample = 0; sample < data.grid.SkyProbeCount(); ++sample)
                for (std::uint32_t y = 0; y < 8; ++y)
                    for (std::uint32_t x = 0; x < 8; ++x) {
                        const auto source = resource::IrradianceBorderSource(x, y, 6);
                        const auto direction = math::UnpackNormalOctahedral(
                            {(source[0] - .5F) / 6, (source[1] - .5F) / 6});
                        const bool visible = openForward ? direction.z > 0 : direction.z < 0;
                        const std::array levels{0.0F, .25F, .75F, 1.0F};
                        for (std::uint32_t level = 0; level < levels.size(); ++level) {
                            const auto px = sample % geometry.columns * 16 + level / 2 * 8 + x;
                            const auto py = sample / geometry.columns * 24 + 16 + y;
                            const auto offset =
                                (py * geometry.columns * 16 + px) * 4 + level % 2 * 2;
                            const auto bits = math::FloatToHalfBits(visible ? levels[level] : 0);
                            data.geometry[offset] = static_cast<std::byte>(bits & 255);
                            data.geometry[offset + 1] = static_cast<std::byte>(bits >> 8);
                        }
                    }
            const auto index = openForward ? 2U : 1U;
            const AssetId asset{0x9172, index};
            const auto path = "/gi/sky_visibility/" + std::to_string(index);
            ASSERT_TRUE(
                scene.resources
                    .RegisterLoaded(path, resource::IrradianceVolumeResource(std::move(data)))
                    .IsOk());
            ASSERT_TRUE(scene.assets
                            .RegisterAsset(
                                asset, path,
                                resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
                            .IsOk());
            volume.irradiance = {.assetId = asset};
            const float visibility = !openForward         ? 0
                                     : roughness == .045F ? .03375F
                                     : roughness == .5F   ? .5F
                                                          : 1.0F;
            auto global = Capture(render::IndirectLightingView::IndirectOnly);
            ASSERT_TRUE(global.IsOk()) << FormatError(global.GetError());
            ExpectRgb(global.Unwrap(), 64, 64, {0, 0, visibility});
            // The receiver is halfway through a local box's fade. Its red cube is already
            // captured lighting; only the remaining blue sky receives geometric occlusion.
            auto local =
                AddProbe("red.ductreflection", index, {-1, -1, -.1F}, {1, 1, .1F}, {}, .2F);
            ASSERT_TRUE(local.IsOk());
            auto mixed = Capture(render::IndirectLightingView::IndirectOnly);
            ASSERT_TRUE(mixed.IsOk()) << FormatError(mixed.GetError());
            ExpectRgb(mixed.Unwrap(), 64, 64, {.5F, 0, .5F * visibility});
            ASSERT_TRUE(scene.scene.DestroyEntity(local.Unwrap()).IsOk());
        }
        ASSERT_TRUE(scene_->Shutdown().IsOk());
    }
}

TEST_F(ForwardLocalReflections, UniformVolumeMatchesGlobalDiffuseWithoutChangingAoOrSpecular) {
    using namespace duct;
    ASSERT_TRUE(PrepareLocal(.5F, DUCT_SHADER_DIR, .25F, true).IsOk());
    auto& scene = *scene_;
    const AssetId aoId{0x9160, 1}, materialId{0x9160, 2};
    ASSERT_TRUE(scene.resources
                    .RegisterLoaded("/gi/ao", resource::TextureResource(
                                                  1, 1, resource::TextureFormat::R8G8B8A8_UNorm,
                                                  {std::byte{128}, std::byte{128}, std::byte{128},
                                                   std::byte{255}}))
                    .IsOk());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(aoId, "/gi/ao",
                                   resource::Traits<resource::TextureResource>::GetTypeHash())
                    .IsOk());
    resource::MaterialTextureSlots textures;
    textures.occlusionMap.texture.assetId = aoId;
    textures.metallicRoughnessMap.texture.assetId = {0x9104, 0};
    ASSERT_TRUE(scene.resources
                    .RegisterLoaded("/gi/material",
                                    MaterialResource({1, 1, 1, 1}, .25F, .5F, 1, {}, textures))
                    .IsOk());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(materialId, "/gi/material",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    scene.world.ForEachEntityWith<scene::MeshRenderer>(
        [&](auto, auto& renderer) { renderer.materials = {{.assetId = materialId}}; });
    const auto entity = scene.scene.CreateEntityWithId({0x9161, 1}).Unwrap();
    auto& volume = scene.world.AddComponent<scene::IrradianceVolume>(entity).Unwrap().get();
    ASSERT_TRUE(
        scene.scene.SetTransform(entity, {.position = {.5F, 0, 0}, .scale = {1, 2, 2}}).IsOk());
    auto data = tests::MakeUniformIrradianceVolume(
        {0x9161, 1}, resource::MakeIrradianceGrid({{0, -1, -1}, {1, 1, 1}}, 2).Unwrap(),
        {0, math::HalfBitsToFloat(0x4248), 0});
    const auto layout =
        resource::MakeIrradianceAtlasLayout(static_cast<std::uint32_t>(data.grid.ProbeCount()));
    const AssetId equalId{0x9162, 1}, blackId{0x9162, 2};
    ASSERT_TRUE(
        scene.resources.RegisterLoaded("/gi/equal", resource::IrradianceVolumeResource(data))
            .IsOk());
    ASSERT_TRUE(
        scene.assets
            .RegisterAsset(equalId, "/gi/equal",
                           resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
            .IsOk());
    for (std::size_t pixel = 0; pixel < layout.SlotCount() * 64; ++pixel)
        for (std::size_t byte = 0; byte < 6; ++byte)
            data.irradiance[pixel * 8 + byte] = std::byte{0};
    ASSERT_TRUE(
        scene.resources
            .RegisterLoaded("/gi/black", resource::IrradianceVolumeResource(std::move(data)))
            .IsOk());
    ASSERT_TRUE(
        scene.assets
            .RegisterAsset(blackId, "/gi/black",
                           resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
            .IsOk());
    const auto lightEntity = scene.scene.CreateEntity().Unwrap();
    auto& light = scene.world.AddComponent<scene::DirectionalLight>(lightEntity).Unwrap().get();
    light.intensity = 0;
    for (bool local : {false, true}) {
        if (local)
            ASSERT_TRUE(AddProbe("red.ductreflection", 1).IsOk());
        for (bool shadows : {false, true}) {
            light.castsShadow = shadows;
            for (auto mode :
                 {render::IndirectLightingView::Normal, render::IndirectLightingView::IndirectOnly,
                  render::IndirectLightingView::IndirectOff,
                  render::IndirectLightingView::AOOnly}) {
                SCOPED_TRACE(local);
                SCOPED_TRACE(shadows);
                SCOPED_TRACE(static_cast<int>(mode));
                volume.irradiance = {};
                auto global = Capture(mode);
                ASSERT_TRUE(global.IsOk()) << global.GetError().Message();
                volume.irradiance = {.assetId = equalId};
                auto equal = Capture(mode);
                ASSERT_TRUE(equal.IsOk()) << equal.GetError().Message();
                for (auto x : {48U, 80U}) {
                    const auto actual = ReadPixel(equal.Unwrap(), x, 64);
                    const auto expected = ReadPixel(global.Unwrap(), x, 64);
                    EXPECT_NEAR(actual.r, expected.r, 1);
                    EXPECT_NEAR(actual.g, expected.g, 1);
                    EXPECT_NEAR(actual.b, expected.b, 1);
                }
                const auto outside = ReadPixel(equal.Unwrap(), 48, 64);
                const auto inside = ReadPixel(equal.Unwrap(), 80, 64);
                EXPECT_NEAR(inside.r, outside.r, 1);
                EXPECT_NEAR(inside.g, outside.g, 1);
                EXPECT_NEAR(inside.b, outside.b, 1);
                if (mode == render::IndirectLightingView::Normal ||
                    mode == render::IndirectLightingView::IndirectOnly) {
                    EXPECT_GT(inside.g, 16);
                    EXPECT_GT(local ? inside.r : inside.b, 8);
                    volume.irradiance = {.assetId = blackId};
                    auto black = Capture(mode);
                    ASSERT_TRUE(black.IsOk()) << black.GetError().Message();
                    const auto dark = ReadPixel(black.Unwrap(), 80, 64);
                    EXPECT_LT(dark.g + 16, inside.g); // Proves the atlas is actually consumed.
                    EXPECT_NEAR(dark.r, inside.r, 1);
                    EXPECT_NEAR(dark.b, inside.b, 1);
                }
            }
        }
    }
}

TEST_F(ForwardLocalReflections, ShadowedProfileAndItsDiagnosticVariantKeepLocalSpecular) {
    ASSERT_TRUE(PrepareLocal().IsOk());
    ASSERT_TRUE(AddProbe("red.ductreflection", 1).IsOk());
    auto light = scene_->scene.CreateEntity();
    ASSERT_TRUE(light.IsOk());
    auto added = scene_->world.AddComponent<duct::scene::DirectionalLight>(light.Unwrap());
    ASSERT_TRUE(added.IsOk());
    added.Unwrap().get().castsShadow = true;
    added.Unwrap().get().intensity = 0;
    for (const auto mode : {duct::render::IndirectLightingView::Normal,
                            duct::render::IndirectLightingView::IndirectOnly}) {
        auto image = Capture(mode);
        ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
        ExpectRgb(image.Unwrap(), 64, 64, {1, 0, 0});
    }
}

TEST_F(ForwardLocalReflections, ClusteredShadowedProfileKeepsProbeAndLightsTransparentReceiver) {
    ASSERT_TRUE(PrepareLocal().IsOk());
    ASSERT_TRUE(AddProbe("red.ductreflection", 1).IsOk());
    auto& scene = *scene_;
    const AssetId meshId{0x9130, 0}, materialId{0x9131, 0};
    RegisterMesh(scene.resources, scene.assets, meshId, "/reflection/transparent.mesh",
                 MakeQuadMesh(.25F, .70F, -.5F, .5F));
    RegisterMaterial(scene.resources, scene.assets, materialId, "/reflection/transparent.material",
                     {1, 1, 1, .5F}, MaterialAlphaMode::Blend);
    AddRenderable(scene.scene, scene.world, meshId, materialId, .15F);
    auto sun = scene.scene.CreateEntity();
    ASSERT_TRUE(sun.IsOk());
    auto directional = scene.world.AddComponent<duct::scene::DirectionalLight>(sun.Unwrap());
    ASSERT_TRUE(directional.IsOk());
    directional.Unwrap().get().castsShadow = true;
    directional.Unwrap().get().intensity = 0;
    auto local = scene.scene.CreateEntity();
    ASSERT_TRUE(local.IsOk());
    ASSERT_TRUE(scene.scene.SetTransform(local.Unwrap(), {.position = {0, 0, 1}}).IsOk());
    auto point = scene.world.AddComponent<duct::scene::PointLight>(local.Unwrap());
    ASSERT_TRUE(point.IsOk());
    point.Unwrap().get().color = {0, 1, 0};
    point.Unwrap().get().range = 5.0F;
    point.Unwrap().get().intensity = 0.0F;
    auto off = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(off.IsOk()) << duct::FormatError(off.GetError());
    point.Unwrap().get().intensity = 2.0F;
    auto on = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(on.IsOk()) << duct::FormatError(on.GetError());
    const auto offPixel = ReadPixel(off.Unwrap(), 64, 64);
    const auto onPixel = ReadPixel(on.Unwrap(), 64, 64);
    EXPECT_GT(offPixel.r, 100);
    EXPECT_EQ(onPixel.r, offPixel.r);
    EXPECT_GT(onPixel.g, offPixel.g + 8);
    EXPECT_EQ(onPixel.b, offPixel.b);
    EXPECT_GT(ReadPixel(on.Unwrap(), 93, 64).g, ReadPixel(off.Unwrap(), 93, 64).g + 8);
    auto indirect = Capture(duct::render::IndirectLightingView::IndirectOnly);
    ASSERT_TRUE(indirect.IsOk()) << duct::FormatError(indirect.GetError());
    EXPECT_EQ(indirect.Unwrap().pixels, off.Unwrap().pixels);
}

TEST_F(ForwardLocalReflections, RectangleMatchesDiffuseAndUnitFresnelSpecularReference) {
    using namespace duct;
    constexpr float roughness = .5F;
    constexpr double halfSize = .35;
    const auto prepared = PrepareLocal(roughness);
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    auto& scene = *scene_;
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(
        scene.scene.SetTransform(lamp, {.position = {0, 0, 1}, .rotation = math::Quat{1, 0, 0, 0}})
            .IsOk());
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::RectangleLight>(
                        lamp, scene::RectangleLight{.luminance = 1,
                                                    .width = 2 * float(halfSize),
                                                    .height = 2 * float(halfSize),
                                                    .range = 10})
                    .IsOk());
    // PrepareLocal's global IBL is blue. Red isolates the local light in all three runs.
    const auto specular = CaptureLinear(1);
    ASSERT_TRUE(specular.IsOk()) << FormatError(specular.GetError());
    const auto setDielectric = [&](float albedo, AssetId id, const char* path) {
        const auto material = scene.resources.RegisterLoaded<MaterialResource>(
            path, MaterialResource({albedo, albedo, albedo, 1}, 0, roughness));
        ASSERT_TRUE(material.IsOk()) << FormatError(material.GetError());
        ASSERT_TRUE(
            scene.assets.RegisterAsset(id, path, resource::Traits<MaterialResource>::GetTypeHash())
                .IsOk());
        scene.world.ForEachEntityWith<scene::MeshRenderer>(
            [&](auto, auto& mesh) { mesh.materials = {{.assetId = id}}; });
    };
    ASSERT_NO_FATAL_FAILURE(setDielectric(1, {0x9130, 1}, "/reflection/white_dielectric"));
    const auto white = CaptureLinear(1);
    ASSERT_TRUE(white.IsOk()) << FormatError(white.GetError());
    ASSERT_NO_FATAL_FAILURE(setDielectric(0, {0x9130, 2}, "/reflection/black_dielectric"));
    const auto black = CaptureLinear(1);
    ASSERT_TRUE(black.IsOk()) << FormatError(black.GetError());

    using Vec = std::array<double, 3>;
    const auto dot = [](Vec a, Vec b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    const auto unit = [&](Vec a) {
        const double scale = 1 / std::sqrt(dot(a, a));
        return Vec{a[0] * scale, a[1] * scale, a[2] * scale};
    };
    const Vec normal = unit({1.0 / 255.0, 1.0 / 255.0, 1.0});
    constexpr double smithK = (1 + roughness) * (1 + roughness) / 8;
    constexpr double a2 = roughness * roughness * roughness * roughness;
    const double pi = std::acos(-1.0);
    constexpr int slices = 96;
    constexpr double step = 2 * halfSize / slices;
    std::vector<std::pair<double, double>> response;
    double sumMeasured = 0, sumReference = 0;
    double peakMeasured = 0, peakReference = 0, maxDiffuseError = 0;
    for (std::uint32_t y = 21; y < 78; y += 7) {
        for (std::uint32_t x = 29; x < 101; x += 9) {
            const double px = 2 * (x + .5) / kExtent.width - 1;
            const double py = 1 - 2 * (y + .5) / kExtent.height;
            const auto view = unit({-px, -py, 5});
            const double nv = dot(normal, view);
            const double gv = nv / (smithK + (1 - smithK) * nv);
            double specRef = 0, diffRef = 0;
            for (int j = 0; j < slices; ++j) {
                for (int i = 0; i < slices; ++i) {
                    const Vec ray{(i + .5) * step - halfSize - px, (j + .5) * step - halfSize - py,
                                  1};
                    const double distanceSq = dot(ray, ray);
                    const auto light = unit(ray);
                    const auto h =
                        unit({view[0] + light[0], view[1] + light[1], view[2] + light[2]});
                    const double nl = dot(normal, light);
                    const double nh = std::clamp(dot(normal, h), 0.0, 1.0);
                    const double denom = (1 - nh * nh) + a2 * nh * nh;
                    const double d = a2 / (pi * denom * denom);
                    const double gl = nl / (smithK + (1 - smithK) * nl);
                    const double vh = std::clamp(dot(view, h), 0.0, 1.0);
                    const double solid = step * step / (distanceSq * std::sqrt(distanceSq));
                    specRef += (d * gv * gl / (4 * nv)) * solid;
                    diffRef += .96 * (1 - std::pow(1 - vh, 5)) * nl / pi * solid;
                }
            }
            const double dx = (std::max)(std::abs(px) - halfSize, 0.0);
            const double dy = (std::max)(std::abs(py) - halfSize, 0.0);
            const double rr = (1 + dx * dx + dy * dy) / 100;
            const double window = (1 - rr * rr) * (1 - rr * rr);
            specRef *= window;
            diffRef *= window;
            const float spec = Sample(specular.Unwrap(), x, y, 0);
            const float diff = Sample(white.Unwrap(), x, y, 0) - Sample(black.Unwrap(), x, y, 0);
            ASSERT_TRUE(std::isfinite(spec) && std::isfinite(diff)) << x << ',' << y;
            EXPECT_GE(spec, 0.F);
            EXPECT_GE(diff, 0.F);
            maxDiffuseError = (std::max)(maxDiffuseError, std::abs(diff / diffRef - 1));
            response.emplace_back(spec, specRef);
            sumMeasured += spec;
            sumReference += specRef;
            peakMeasured = (std::max)(peakMeasured, double(spec));
            peakReference = (std::max)(peakReference, specRef);
        }
    }
    std::vector<double> localError;
    for (const auto [measured, reference] : response)
        if (reference >= .05 * peakReference)
            localError.push_back(std::abs(measured / reference - 1));
    ASSERT_FALSE(localError.empty());
    std::ranges::sort(localError);
    const auto p95 = localError[static_cast<std::size_t>(std::ceil(.95 * localError.size())) - 1];
    std::printf("[Rectangle LTC] unit-Fresnel integrated=%.3f%% peak=%.3f%% P95=%.3f%%; "
                "diffuse max=%.3f%%\n",
                100 * (sumMeasured / sumReference - 1), 100 * (peakMeasured / peakReference - 1),
                100 * p95, 100 * maxDiffuseError);
    EXPECT_NEAR(sumMeasured, sumReference, .08 * sumReference);
    EXPECT_NEAR(peakMeasured, peakReference, .12 * peakReference);
    EXPECT_LE(p95, .10);
    EXPECT_LE(maxDiffuseError, .03);
}

TEST_F(ForwardLocalReflections, ColoredRectangleResponseIsContinuousAcrossTheShadingHorizon) {
    using namespace duct;
    const auto prepared = PrepareLocal(.9F, DUCT_SHADER_DIR, 1, false, true);
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    auto& scene = *scene_;
    // Measure dim local radiance directly instead of subtracting two large FP16 IBL values.
    scene.world.ForEachEntityWith<scene::EnvironmentComponent>(
        [](auto, auto& environment) { environment.isActive = false; });
    const auto sun = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::DirectionalLight>(
                        sun, scene::DirectionalLight{.intensity = 0, .ambientStrength = 0})
                    .IsOk());
    const AssetId normalId{0x9131, 0}, materialId{0x9131, 1};
    const float peak = std::sqrt(1.F - .35F * .35F);
    const std::array normal{math::FloatToHalfBits(.325F), math::FloatToHalfBits(.5F),
                            math::FloatToHalfBits(.5F + .5F * peak), math::FloatToHalfBits(1)};
    const auto bytes = std::as_bytes(std::span{normal});
    const auto loaded = scene.resources.RegisterLoaded<resource::TextureResource>(
        "/reflection/horizon_normal",
        resource::TextureResource(1, 1, resource::TextureFormat::R16G16B16A16_SFloat,
                                  {bytes.begin(), bytes.end()}));
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(normalId, "/reflection/horizon_normal",
                                   resource::Traits<resource::TextureResource>::GetTypeHash())
                    .IsOk());
    resource::MaterialTextureSlots slots;
    slots.metallicRoughnessMap.texture.assetId = {0x9104, 0};
    slots.normalMap.texture.assetId = normalId;
    ASSERT_TRUE(scene.resources
                    .RegisterLoaded<MaterialResource>(
                        "/reflection/horizon_metal",
                        MaterialResource({.9F, .04F, .04F, 1}, 1, .9F, 1, {}, slots))
                    .IsOk());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(materialId, "/reflection/horizon_metal",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    scene.world.ForEachEntityWith<scene::MeshRenderer>(
        [&](auto, auto& mesh) { mesh.materials = {{.assetId = materialId}}; });

    const auto lamp = scene.scene.CreateEntity().Unwrap();
    const float3 center{-.99F, 0, .14F};
    const auto rotation = math::TryFromToRotation({0, 0, 1}, math::Normalize(-center)).Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(lamp, {.position = center, .rotation = rotation}).IsOk());
    auto& light = scene.world
                      .AddComponent<scene::RectangleLight>(
                          lamp, scene::RectangleLight{.luminance = 1, .width = .1F, .height = .1F})
                      .Unwrap()
                      .get();
    std::array<float, 3> previous{};
    for (const auto vz : {.348F, .350F, .352F}) {
        SCOPED_TRACE(vz);
        auto camera = MakeExternalCameraView().Unwrap();
        camera.cameraPosition = 5 * float3{std::sqrt(1 - vz * vz), 0, vz};
        camera.viewMatrix = float4x4::TryLookAt(camera.cameraPosition, {}, {0, 1, 0}).Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        light.enabled = false;
        const auto off = CaptureLinear(0, {}, camera);
        ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
        light.enabled = true;
        const auto on = CaptureLinear(1, {}, camera);
        ASSERT_TRUE(on.IsOk()) << FormatError(on.GetError());
        for (unsigned channel = 0; channel < previous.size(); ++channel) {
            SCOPED_TRACE(channel);
            const float radiance = Sample(on.Unwrap(), 64, 48, channel);
            const float dark = Sample(off.Unwrap(), 64, 48, channel);
            ASSERT_TRUE(std::isfinite(radiance));
            EXPECT_FLOAT_EQ(dark, 0.F);
            EXPECT_GE(radiance, dark);
            EXPECT_LE(radiance - dark, 1.01F); // Unit source luminance and metallic surface.
            if (vz != .348F)
                EXPECT_NEAR(radiance - dark, previous[channel], .2F * previous[channel] + .00001F);
            previous[channel] = radiance - dark;
        }
        EXPECT_GT(previous[0], .00001F);
    }
}

TEST_F(ForwardLocalReflections, AuthoredRectangleContributesWithShadowsReflectionsAndIrradiance) {
    using namespace duct;
    ASSERT_TRUE(PrepareLocal(.4F, DUCT_SHADER_DIR, .5F).IsOk());
    ASSERT_TRUE(AddProbe("red.ductreflection", 1).IsOk());
    auto& scene = *scene_;
    const core::SceneEntityId volumeId{0xa301, 1};
    const auto volumeEntity = scene.scene.CreateEntityWithId(volumeId).Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(volumeEntity, {.scale = {2, 2, 2}}).IsOk());
    auto& volume = scene.world.AddComponent<scene::IrradianceVolume>(volumeEntity).Unwrap().get();
    auto volumeData = tests::MakeUniformIrradianceVolume(
        volumeId, resource::MakeIrradianceGrid({{-1, -1, -1}, {1, 1, 1}}, 2).Unwrap(),
        {.1F, .2F, .3F});
    const AssetId volumeAsset{0xa302, 1};
    ASSERT_TRUE(scene.resources
                    .RegisterLoaded("/rectangle/irradiance",
                                    resource::IrradianceVolumeResource(std::move(volumeData)))
                    .IsOk());
    ASSERT_TRUE(
        scene.assets
            .RegisterAsset(volumeAsset, "/rectangle/irradiance",
                           resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
            .IsOk());
    volume.irradiance = {.assetId = volumeAsset};
    const math::Quat towardReceiver{1, 0, 0, 0};
    auto sun = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(sun, {.rotation = towardReceiver}).IsOk());
    auto& directional = scene.world.AddComponent<scene::DirectionalLight>(sun).Unwrap().get();
    directional.castsShadow = true;
    directional.intensity = .25F;
    auto local = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(local, {.position = {0, 0, 1}, .rotation = towardReceiver})
                    .IsOk());
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::PointLight>(
                        local, scene::PointLight{.color = {0, 1, 0}, .intensity = .1F})
                    .IsOk());
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::SpotLight>(
                        local, scene::SpotLight{.color = {0, 0, 1}, .intensity = .1F})
                    .IsOk());
    auto panel = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(
        scene.scene.SetTransform(panel, {.position = {0, 0, .55F}, .rotation = towardReceiver})
            .IsOk());
    auto& rectangle = scene.world
                          .AddComponent<scene::RectangleLight>(
                              panel,
                              scene::RectangleLight{
                                  .luminance = 2, .width = 1.8F, .height = .6F, .enabled = false})
                          .Unwrap()
                          .get();
    auto off = CaptureLinear(2);
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    ASSERT_FALSE(scene.runtime->GetFrameDiagnostics().reflectionProbes.empty());
    rectangle.enabled = true;
    auto on = CaptureLinear(3);
    ASSERT_TRUE(on.IsOk()) << FormatError(on.GetError());
    auto evidence = tests::rendering::detail::CurrentGpuGateEvidenceRoot();
    ASSERT_TRUE(evidence.IsOk()) << FormatError(evidence.GetError());
    for (unsigned channel = 0; channel < 3; ++channel) {
        const auto before = Sample(off.Unwrap(), 64, 48, channel);
        const auto after = Sample(on.Unwrap(), 64, 48, channel);
        EXPECT_GT(after, before);
        std::printf("Full Forward center HDR channel %u: %.7g -> %.7g\n", channel, before, after);
    }
    if (evidence.Unwrap()) {
        for (const auto* frame : {&off.Unwrap(), &on.Unwrap()}) {
            std::vector<std::byte> packed;
            for (std::uint32_t y = 0; y < kExtent.height; ++y) {
                const auto start = frame->image.begin() + std::size_t(y) * frame->rowPitch;
                packed.insert(packed.end(), start, start + kExtent.width * 8);
            }
            auto written = tests::rendering::detail::WriteEvidenceBytes(
                *evidence.Unwrap(),
                frame == &off.Unwrap() ? "product-full-off.rgba16f" : "product-full-on.rgba16f",
                packed);
            ASSERT_TRUE(written.IsOk()) << FormatError(written.GetError());
        }
    }
    rectangle.enabled = false;
    auto restored = CaptureLinear(2);
    ASSERT_TRUE(restored.IsOk()) << FormatError(restored.GetError());
    EXPECT_EQ(restored.Unwrap().display.pixels, off.Unwrap().display.pixels);
}

TEST_F(ForwardLocalReflections, RepeatedFramesReuseResidencyAndClearingReferenceAllowsUnload) {
    ASSERT_TRUE(PrepareLocal().IsOk());
    auto added = AddProbe("red.ductreflection", 1);
    ASSERT_TRUE(added.IsOk());
    for (int i = 0; i < 4; ++i)
        ASSERT_TRUE(Capture(duct::render::IndirectLightingView::Normal).IsOk());
    const auto before = setup_->context.gpuRuntime->CaptureLedgerSnapshot();
    const auto resident = scene_->runtime->GetFrameDiagnostics().residency.current;
    EXPECT_EQ(resident.environmentCount, 2U);
    for (int i = 0; i < 6; ++i) {
        auto image = Capture(duct::render::IndirectLightingView::Normal);
        ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
        ExpectRgb(image.Unwrap(), 64, 64, {1, 0, 0});
    }
    const auto after = setup_->context.gpuRuntime->CaptureLedgerSnapshot();
    EXPECT_EQ(after.runtimeAllocationLiveCount, before.runtimeAllocationLiveCount);
    EXPECT_EQ(after.descriptorLiveCount, before.descriptorLiveCount);
    EXPECT_EQ(scene_->runtime->GetFrameDiagnostics().residency.current.environmentBytes,
              resident.environmentBytes);
    auto* probe = scene_->world.TryGetComponent<duct::scene::ReflectionProbe>(added.Unwrap());
    probe->reflection = {};
    auto handle = scene_->resources.FindLoaded<duct::resource::ReflectionProbeResource>(
        "/reflection/1.ductreflection");
    ASSERT_TRUE(handle.IsOk());
    ASSERT_TRUE(scene_->resources.Unload(handle.Unwrap()).IsOk());
    auto cleared = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(cleared.IsOk()) << cleared.GetError().Message();
    ExpectRgb(cleared.Unwrap(), 64, 64, {0, 0, 1});
    EXPECT_EQ(scene_->runtime->GetFrameDiagnostics().residency.current.environmentCount, 1U);
}

TEST_F(ForwardLocalReflections, LazyProfileOutlivesTheCreationShaderLibrary) {
    ASSERT_TRUE(PrepareLocal().IsOk());
    scene_->shaderLibrary.reset();
    ASSERT_TRUE(AddProbe("red.ductreflection", 1).IsOk());
    auto image = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    ExpectRgb(image.Unwrap(), 64, 64, {1, 0, 0});
}

TEST_F(ForwardLocalReflections, NotBakedDoesNotChangeAnyPixel) {
    ASSERT_TRUE(PrepareLocal().IsOk());
    auto before = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(before.IsOk());
    auto entity = scene_->scene.CreateEntity();
    ASSERT_TRUE(entity.IsOk());
    ASSERT_TRUE(scene_->world.AddComponent<duct::scene::ReflectionProbe>(entity.Unwrap()).IsOk());
    auto after = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(after.IsOk()) << after.GetError().Message();
    EXPECT_EQ(before.Unwrap().pixels, after.Unwrap().pixels);
    EXPECT_TRUE(scene_->runtime->GetFrameDiagnostics().reflectionProbes.empty());
}

TEST_F(ForwardLocalReflections, GlobalOnlyMatchesVersionedRendererBaseline) {
    const auto path = std::filesystem::path(DUCT_INDIRECT_BASELINE_DIR) /
#if defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
                      "global-only-36121686.d3d12.rgba8";
#else
                      "global-only-36121686.vulkan.rgba8";
#endif
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    ASSERT_TRUE(file.is_open()) << path;
    ASSERT_EQ(file.tellg(), static_cast<std::streamoff>(kCaptureWidth * kCaptureHeight * 4));
    std::vector<std::byte> expected(kCaptureWidth * kCaptureHeight * 4);
    file.seekg(0);
    file.read(reinterpret_cast<char*>(expected.data()), expected.size());
    ASSERT_FALSE(file.fail()) << path;
    ASSERT_TRUE(PrepareLocal().IsOk());
    float exposure = 1.0F;
    scene_->world.ForEachEntityWith<const duct::scene::EnvironmentComponent>(
        [&](auto, const auto& environment) {
            ASSERT_EQ(environment.exposureMode, duct::scene::ExposureMode::Manual);
            ASSERT_FALSE(environment.bloomEnabled);
            exposure = duct::scene::ComputeExposureMultiplier(environment.manualEV,
                                                              environment.compensationEV);
        });
    ASSERT_FALSE(HasFatalFailure());
    using namespace duct;
    TonemapHdrReadback hdr(*setup_->context.device);
    auto image = Capture(
        render::IndirectLightingView::Normal, [&](frame_graph::Graph& graph) -> Result<void> {
            auto& builder = graph.GetBuilder();
            constexpr render::Extent2D extent{kCaptureWidth, kCaptureHeight};
            DUCT_TRY_ASSIGN(auto sceneColor,
                            FindTonemapHdrInput(builder, {"forward_transparency.viewport"}, extent,
                                                "SceneColor"));
            return hdr.Append(builder, *scene_->shaderLibrary, sceneColor, extent, "test IBL HDR");
        });
    auto repeat = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    ASSERT_TRUE(repeat.IsOk()) << repeat.GetError().Message();
    EXPECT_EQ(image.Unwrap().pixels, repeat.Unwrap().pixels);
    const auto readback = hdr.Read();
    ASSERT_TRUE(readback.IsOk()) << FormatError(readback.GetError());
    const auto& linear = hdr.GetImage(0);
    std::vector<std::byte> undithered(expected.size(), std::byte{255});
    for (unsigned y = 0; y < kCaptureHeight; ++y) {
        for (unsigned x = 0; x < kCaptureWidth; ++x) {
            for (unsigned channel = 0; channel < 3; ++channel) {
                const auto radiance = (std::max)(linear.At(x, y, channel) * exposure, 0.0F);
                undithered[(y * kCaptureWidth + x) * 4 + channel] =
                    static_cast<std::byte>(std::lround(AcesByte(radiance)));
            }
        }
    }
    const auto mismatch = std::ranges::mismatch(undithered, expected);
    ASSERT_EQ(undithered, expected)
        << "First different RGBA8 byte: " << (mismatch.in1 - undithered.begin());
}

} // namespace duct::tests::rendering::forward_fixture
