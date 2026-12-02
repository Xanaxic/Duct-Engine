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

class ForwardSponzaVisual : public ForwardRayLightmaps {
  protected:
    auto ViewportFormat() const noexcept -> duct::rhi::Format override {
        return duct::rhi::Format::R16G16B16A16_SFloat;
    }
};

class ForwardSponzaShadowTiming : public ForwardSponzaVisual {
  protected:
    auto GpuBasedValidation() const noexcept -> bool override { return false; }
    auto ShaderRoot() const -> std::filesystem::path override {
        using namespace duct;
        const auto baseline =
            tests::rendering::detail::ReadEnvironmentVariable("DUCT_SHADOW_BASELINE_SHADER_ROOT");
        EXPECT_TRUE(baseline.IsOk()) << FormatError(baseline.GetError());
        if (baseline.IsOk() && baseline.Unwrap())
            return *baseline.Unwrap();
        return ForwardSponzaVisual::ShaderRoot();
    }
};

TEST_F(ForwardSponzaShadowTiming, SponzaDirectionalLightShaftsAt1080p) {
    using namespace duct;
    const auto path =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_SHAFT_SPONZA_PROJECT");
    ASSERT_TRUE(path.IsOk()) << FormatError(path.GetError());
    if (!path.Unwrap())
        GTEST_SKIP() << "Set DUCT_SHAFT_SPONZA_PROJECT to the read-only Sponza project";
    const auto loaded = config::LoadProject(*path.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    const auto& project = loaded.Unwrap();
    ASSERT_TRUE(projectAssets.Open(project, scene.Jobs(), &scene.assets, &scene.vfs).IsOk());
    ASSERT_TRUE(projectAssets.CompleteInitialQuery().IsOk());
    ASSERT_TRUE(scene.vfs.Mount({"/engine", DUCT_ENGINE_RESOURCE_DIR}).IsOk());
    const auto bytes = editor::ReadBinaryFile(project.contentRoot / project.defaultScene);
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    ASSERT_TRUE(serializer.LoadForEditing(scene.scene, bytes.Unwrap()).IsOk());
    scene.world.ForEachEntityWith<scene::IrradianceVolume>(
        [](auto, auto& volume) { volume.irradiance = {}; });
    scene.world.ForEachEntityWith<scene::ReflectionProbe>(
        [](auto, auto& probe) { probe.reflection = {}; });
    scene::EnvironmentComponent* env = nullptr;
    scene.world.ForEachEntityWith<scene::EnvironmentComponent>([&](auto, auto& settings) {
        env = &settings;
        env->skyMode = scene::SkyMode::Physical;
        env->environment = {};
        env->skyAerialPerspective = false;
        env->manualEV = 0.F;
        env->exposureMode = scene::ExposureMode::Manual;
        env->aoEnabled = false;
        env->bloomEnabled = true;
        env->fogDensity = .025F;
    });
    ASSERT_NE(env, nullptr);
    scene::DirectionalLight* sun = nullptr;
    constexpr render::Extent2D extent{1920, 1080};
    constexpr float3 eye{4.3F, 1.20F, 0.2F};
    camera.cameraPosition = eye;
    camera.viewMatrix = float4x4::TryLookAt(eye, {-2.F, 3.1F, 1.8F}, {0, 1, 0}).Unwrap();
    camera.projectionMatrix = float4x4::TryPerspective(1.F, 16.F / 9.F, .1F, 80.F).Unwrap();
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    // Place the solar disk in the roof opening instead of behind the wall.
    const auto direction = camera.viewMatrix.TryInverse().Unwrap() *
                           float4{.16F / camera.projectionMatrix.m[0][0],
                                  -.68F / camera.projectionMatrix.m[1][1], -1.F, 0.F};
    const auto towardLight = math::Normalize(float3{direction.x, direction.y, direction.z});
    scene.world.ForEachEntityWith<scene::DirectionalLight>([&](auto entity, auto& light) {
        sun = &light;
        sun->castsShadow = true;
        sun->lightShaftIntensity = 0.F;
        sun->intensity = 3.F;
        EXPECT_TRUE(
            scene.scene
                .SetTransform(
                    entity, {.rotation = math::TryFromToRotation({0, 0, -1}, towardLight).Unwrap()})
                .IsOk());
    });
    ASSERT_NE(sun, nullptr);
    documentResources.AcquireSceneResources(scene.scene);
    const std::vector<render_runtime::ViewRequest> views{
        {.outputId = {"sponza.shafts"},
         .camera = render_runtime::ViewExternalCamera{camera},
         .extent = extent,
         .enableDepthNormalPrepass = true}};
    const auto timer = app::GpuFrameTimer::Create(Device(), 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    const auto draw = [&] {
        return RenderAndReadViewport(
            *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, camera, {}, views, nullptr, {}, nullptr, {},
            [&](frame_graph::Graph&) -> Result<void> {
                EXPECT_GT(scene.runtime->GetFrameDiagnostics().preparedGeometryCount, 0U);
                return Result<void>::Ok();
            },
            1.F / 60.F, timer.Unwrap().get(), {}, ViewportFormat());
    };
    for (const bool froxel : {false, true}) {
        env->fogEnabled = env->fogVolumetric = froxel;
        sun->lightShaftIntensity = 1.0F;
        std::vector<double> elapsed;
        for (int i = 0; i < 420; ++i) {
            const auto image = draw();
            ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
            if (i < 120)
                continue;
            if (i == 120)
                WriteTemporalEvidence(froxel ? "sponza_froxel_on.rgba16f" : "sponza_on.rgba16f",
                                      image.Unwrap().pixels);
            const auto& timings = timer.Unwrap()->Latest();
            ASSERT_EQ(timings.status, app::GpuTimingStatus::Ready);
            double ns = 0.0;
            unsigned count = 0;
            for (const auto& pass : timings.passes) {
                if (pass.name.starts_with("light_shaft_")) {
                    ++count;
                    ns += pass.gpuNs;
                }
            }
            ASSERT_EQ(count, 4U);
            elapsed.push_back(ns / 1e6);
        }
        // Match the off capture to a warm medium history instead of comparing against
        // the first frames of a newly enabled Froxel volume.
        sun->lightShaftIntensity = 0.F;
        const auto baseline = draw();
        ASSERT_TRUE(baseline.IsOk()) << FormatError(baseline.GetError());
        WriteTemporalEvidence(froxel ? "sponza_froxel_off.rgba16f" : "sponza_off.rgba16f",
                              baseline.Unwrap().pixels);
        std::ranges::sort(elapsed);
        std::printf("[Sponza light shafts] Froxel=%d warmup=120 samples=%zu "
                    "P50=%.4f ms P95=%.4f ms\n",
                    froxel, elapsed.size(), 0.5 * (elapsed[149] + elapsed[150]), elapsed[284]);
    }
}

TEST_F(ForwardSponzaShadowTiming, SponzaDirectionalContactAt1080p) {
    using namespace duct;
    const auto csmProject =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_CSM_SPONZA_PROJECT");
    ASSERT_TRUE(csmProject.IsOk()) << FormatError(csmProject.GetError());
    const auto path =
        csmProject.Unwrap()
            ? csmProject
            : tests::rendering::detail::ReadEnvironmentVariable("DUCT_CONTACT_SPONZA_PROJECT");
    ASSERT_TRUE(path.IsOk()) << FormatError(path.GetError());
    if (!path.Unwrap())
        GTEST_SKIP() << "Set DUCT_CONTACT_SPONZA_PROJECT to the read-only Sponza project";
    const auto loaded = config::LoadProject(*path.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    const auto& project = loaded.Unwrap();
    ASSERT_TRUE(projectAssets.Open(project, scene.Jobs(), &scene.assets, &scene.vfs).IsOk());
    ASSERT_TRUE(projectAssets.CompleteInitialQuery().IsOk());
    ASSERT_TRUE(scene.vfs.Mount({"/engine", DUCT_ENGINE_RESOURCE_DIR}).IsOk());
    const auto bytes = editor::ReadBinaryFile(project.contentRoot / project.defaultScene);
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    ASSERT_TRUE(serializer.LoadForEditing(scene.scene, bytes.Unwrap()).IsOk());
    if (csmProject.Unwrap()) {
        const auto measured = tests::rendering::MeasureSponzaCsm(
            scene.scene, *scene.runtime, camera,
            [&] { documentResources.AcquireSceneResources(scene.scene); },
            [&](const scene::CameraView& view, app::GpuFrameTimer* timer) {
                const render_runtime::ViewRequest request{
                    .outputId = {"sponza.csm"},
                    .camera = render_runtime::ViewExternalCamera{view},
                    .extent = {1920, 1080},
                    .enableDepthNormalPrepass = true};
                return RenderAndReadViewport(
                    *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
                    *scene.runtime, *scene.lifecycle, view, {}, {request}, nullptr, {}, nullptr, {},
                    {}, 1.F / 60.F, timer, {}, ViewportFormat());
            },
            Device());
        ASSERT_TRUE(measured.IsOk()) << FormatError(measured.GetError());
        return;
    }
    auto& world = scene.world;
    world.ForEachEntityWith<scene::IrradianceVolume>(
        [](auto, auto& volume) { volume.irradiance = {}; });
    world.ForEachEntityWith<scene::ReflectionProbe>(
        [](auto, auto& probe) { probe.reflection = {}; });
    scene::EnvironmentComponent* env = nullptr;
    world.ForEachEntityWith<scene::EnvironmentComponent>([&](auto, auto& component) {
        env = &component;
        env->skyMode = scene::SkyMode::Physical;
        env->environment = {};
        env->skyAerialPerspective = false;
        env->fogEnabled = false;
    });
    ASSERT_NE(env, nullptr);
    scene::DirectionalLight* sun = nullptr;
    world.ForEachEntityWith<scene::DirectionalLight>([&](auto entity, auto& light) {
        sun = &light;
        sun->castsShadow = true;
        sun->intensity = 3.0F;
        sun->shadowNormalOffset = 2.F;
        sun->shadowDistance = 40.F;
        EXPECT_TRUE(
            scene.scene
                .SetTransform(
                    entity,
                    {.rotation = math::TryFromToRotation({0, 0, -1}, {-.65F, .75F, .3F}).Unwrap()})
                .IsOk());
    });
    ASSERT_NE(sun, nullptr);
    documentResources.AcquireSceneResources(scene.scene);
    constexpr render::Extent2D extent{1920, 1080};
    const float3 eye{4.3F, 1.10F, 0.2F};
    camera.cameraPosition = eye;
    camera.viewMatrix = float4x4::TryLookAt(eye, {-2.F, .5F, 1.8F}, {0, 1, 0}).Unwrap();
    camera.projectionMatrix = float4x4::TryPerspective(1.F, 16.F / 9.F, .1F, 80.F).Unwrap();
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    const std::vector<render_runtime::ViewRequest> views{
        {.outputId = {"sponza.contact"},
         .camera = render_runtime::ViewExternalCamera{camera},
         .extent = extent,
         .enableDepthNormalPrepass = true}};
    const auto timer = app::GpuFrameTimer::Create(Device(), 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    const auto draw = [&] {
        return RenderAndReadViewport(
            *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, camera, {}, views, nullptr, {}, nullptr, {},
            [&](frame_graph::Graph&) -> Result<void> {
                EXPECT_GT(scene.runtime->GetFrameDiagnostics().preparedGeometryCount, 0U);
                return Result<void>::Ok();
            },
            1.F / 60.F, timer.Unwrap().get(), {}, ViewportFormat());
    };
    env->aoEnabled = false;
    const auto baseline = draw();
    ASSERT_TRUE(baseline.IsOk()) << FormatError(baseline.GetError());
    WriteTemporalEvidence("sponza_csm_only.rgba16f", baseline.Unwrap().pixels);
    sun->contactShadowLength = 0.5F;
    for (const bool ao : {false, true}) {
        env->aoEnabled = ao;
        constexpr int warmup = 120, samples = 300;
        std::vector<double> elapsed;
        for (int i = 0; i < warmup + samples; ++i) {
            const auto image = draw();
            ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
            if (i < warmup)
                continue;
            if (i == warmup)
                WriteTemporalEvidence(ao ? "sponza_contact_ao.rgba16f" : "sponza_contact.rgba16f",
                                      image.Unwrap().pixels);
            const auto& timing = timer.Unwrap()->Latest();
            ASSERT_EQ(timing.status, app::GpuTimingStatus::Ready);
            const auto pass = std::ranges::find(timing.passes, "contact_shadows/sponza.contact",
                                                &app::GpuPassTiming::name);
            ASSERT_NE(pass, timing.passes.end());
            elapsed.push_back(pass->gpuNs / 1e6);
        }
        std::ranges::sort(elapsed);
        const double p50 = 0.5 * (elapsed[149] + elapsed[150]);
        const double p95 = elapsed[284];
        std::printf("[Sponza contact] AO=%d 1080p warmup=%d samples=%zu P50=%.4f ms P95=%.4f ms\n",
                    ao, warmup, elapsed.size(), p50, p95);
    }
}

TEST_F(ForwardSponzaVisual, SponzaFroxelCorridorReadback) {
    using namespace duct;
    const auto path =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_FROXEL_SPONZA_PROJECT");
    ASSERT_TRUE(path.IsOk()) << FormatError(path.GetError());
    if (!path.Unwrap())
        GTEST_SKIP() << "Set DUCT_FROXEL_SPONZA_PROJECT to a scratch Sponza project";
    const auto loaded = config::LoadProject(*path.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    const auto& project = loaded.Unwrap();
    const auto opened = projectAssets.Open(project, scene.Jobs(), &scene.assets, &scene.vfs);
    ASSERT_TRUE(opened.IsOk()) << FormatError(opened.GetError());
    ASSERT_TRUE(projectAssets.CompleteInitialQuery().IsOk());
    ASSERT_TRUE(scene.vfs.Mount({"/engine", DUCT_ENGINE_RESOURCE_DIR}).IsOk());
    const auto bytes = editor::ReadBinaryFile(project.contentRoot / project.defaultScene);
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    ASSERT_TRUE(serializer.LoadForEditing(scene.scene, bytes.Unwrap()).IsOk());
    // Isolate the unbaked fallback from any existing indirect/live preview overrides.
    scene.world.ForEachEntityWith<scene::IrradianceVolume>(
        [](auto, auto& volume) { volume.irradiance = {}; });
    scene.world.ForEachEntityWith<scene::ReflectionProbe>(
        [](auto, auto& probe) { probe.reflection = {}; });
    scene::EnvironmentComponent* environment = nullptr;
    scene.world.ForEachEntityWith<scene::EnvironmentComponent>([&](auto, auto& env) {
        environment = &env;
        env.skyMode = scene::SkyMode::Physical;
        env.environment = {};
        env.skyAerialPerspective = false;
        env.fogEnabled = true;
        env.fogVolumetric = true;
        env.fogDensity = .045F;
        env.fogHeightFalloff = 0.F;
        env.fogColor = {1, 1, 1};
        env.fogVolumetricAnisotropy = .8F;
    });
    ASSERT_NE(environment, nullptr);
    scene.world.ForEachEntityWith<scene::DirectionalLight>([&](auto entity, auto& sun) {
        sun.castsShadow = true;
        sun.intensity = 4.F;
        EXPECT_TRUE(
            scene.scene
                .SetTransform(
                    entity,
                    {.rotation = math::TryFromToRotation({0, 0, -1}, {-.1F, .8F, -.6F}).Unwrap()})
                .IsOk());
    });
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(lamp, {.position = {4.F, 2.25F, 1.45F}}).IsOk());
    ASSERT_TRUE(
        scene.world
            .AddComponent<scene::PointLight>(
                lamp,
                scene::PointLight{.color = {1.F, .55F, .24F}, .intensity = 6.F, .range = 1.7F})
            .IsOk());
    documentResources.AcquireSceneResources(scene.scene);
    constexpr render::Extent2D extent{960, 540};
    const float3 eye{8.F, 1.75F, 2.2F};
    camera.cameraPosition = eye;
    camera.viewMatrix = float4x4::TryLookAt(eye, {-6.F, 2.F, -.5F}, {0, 1, 0}).Unwrap();
    camera.projectionMatrix = float4x4::TryPerspective(1.F, 16.F / 9.F, .1F, 80.F).Unwrap();
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    std::vector<render_runtime::ViewRequest> view{
        {.outputId = {"sponza.froxel"},
         .camera = render_runtime::ViewExternalCamera{camera},
         .extent = extent,
         .enableDepthNormalPrepass = true}};
    auto timer = app::GpuFrameTimer::Create(Device(), 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    const auto draw = [&](bool expectGeometry = true) {
        return RenderAndReadViewport(
            *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, camera, {}, view, nullptr, {}, nullptr, {},
            [&](frame_graph::Graph&) -> Result<void> {
                if (expectGeometry)
                    EXPECT_GT(scene.runtime->GetFrameDiagnostics().preparedGeometryCount, 0U);
                return Result<void>::Ok();
            },
            1.F / 60.F, timer.Unwrap().get(), {}, ViewportFormat());
    };
    auto frame = draw();
    ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    const auto first = frame.Unwrap().pixels;
    for (unsigned i = 0; i < 23; ++i) {
        frame = draw();
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    }
    EXPECT_NE(frame.Unwrap().pixels, first);
    WriteTemporalEvidence("sponza_froxel_steady.rgba16f", frame.Unwrap().pixels);
    const auto indexed = setup.context.gpuRuntime->CaptureLedgerSnapshot();
    const auto next = draw();
    ASSERT_TRUE(next.IsOk()) << FormatError(next.GetError());
    WriteTemporalEvidence("sponza_froxel_steady_next.rgba16f", next.Unwrap().pixels);
    RecordProperty("indexedSelectorUploads", indexed.indexedSelectorUploads);
    RecordProperty("indexedMaterialRowCopies", std::to_string(indexed.indexedMaterialRowCopies));
    const auto stableRows =
        setup.context.gpuRuntime->CaptureLedgerSnapshot().indexedMaterialRowCopies -
        indexed.indexedMaterialRowCopies;
    RecordProperty("stableIndexedMaterialRowCopies", std::to_string(stableRows));
    environment->fogVolumetric = false;
    const auto analytic = draw();
    ASSERT_TRUE(analytic.IsOk()) << FormatError(analytic.GetError());
    EXPECT_NE(analytic.Unwrap().pixels, frame.Unwrap().pixels);
    WriteTemporalEvidence("sponza_fog_analytic.rgba16f", analytic.Unwrap().pixels);

    // Exercise the Editor's TAA/packed-atlas combination while crossing the reference
    // sky-view height, so camera motion must regenerate the aerial atlas and reproject fog.
    environment->fogVolumetric = true;
    environment->skyAerialPerspective = true;
    const auto beforeTaa = setup.context.gpuRuntime->CaptureLedgerSnapshot();
    scene.runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA});
    std::vector<double> movingTemporalMs;
    for (unsigned i = 0; i < 8; ++i) {
        const float step = static_cast<float>(i);
        camera.cameraPosition = eye + float3{-.25F * step, .10F * step, -.12F * step};
        camera.viewMatrix =
            float4x4::TryLookAt(camera.cameraPosition, {-6.F, 2.F, -.5F}, {0, 1, 0}).Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        view.front().camera = render_runtime::ViewExternalCamera{camera};
        const auto moving = draw();
        ASSERT_TRUE(moving.IsOk()) << "Camera step " << i << ": " << FormatError(moving.GetError());
        if (i == 0) {
            const auto afterTaa = setup.context.gpuRuntime->CaptureLedgerSnapshot();
            RecordProperty("firstTaaIndexedMaterialRowCopies",
                           std::to_string(afterTaa.indexedMaterialRowCopies -
                                          beforeTaa.indexedMaterialRowCopies));
        }
        if (i == 7)
            WriteTemporalEvidence("sponza_froxel_moving.rgba16f", moving.Unwrap().pixels);
        if (timer.Unwrap() && i >= 2) {
            const auto& timing = timer.Unwrap()->Latest();
            const auto pass = std::ranges::find_if(timing.passes, [](const auto& row) {
                return row.name.starts_with("volumetric_fog_temporal/");
            });
            if (pass != timing.passes.end())
                movingTemporalMs.push_back(pass->gpuNs / 1.0e6);
        }
    }
    if (!movingTemporalMs.empty()) {
        std::ranges::sort(movingTemporalMs);
        std::printf("[Sponza moving fog] temporal median=%.4f ms samples=%zu\n",
                    movingTemporalMs[movingTemporalMs.size() / 2], movingTemporalMs.size());
    }

    environment->fogEnabled = false;
    environment->skyAerialPerspective = false;
    camera.cameraPosition = {8.F, 22.F, 2.2F};
    camera.viewMatrix =
        float4x4::TryLookAt(camera.cameraPosition,
                            camera.cameraPosition + float3{-.08F, .75F, -.65F}, {0, 1, 0})
            .Unwrap();
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    view.front().camera = render_runtime::ViewExternalCamera{camera};
    view.front().exposureContext.cameraCut = true;
    const auto sky = draw(false);
    ASSERT_TRUE(sky.IsOk()) << FormatError(sky.GetError());
    WriteTemporalEvidence("sponza_physical_sky.rgba16f", sky.Unwrap().pixels);
}

TEST_F(ForwardSponzaShadowTiming, SponzaLocalShadowTimingAt1080p) {
    using namespace duct;
    const auto path =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_SHADOW_PROFILE_PROJECT");
    ASSERT_TRUE(path.IsOk()) << FormatError(path.GetError());
    if (!path.Unwrap())
        GTEST_SKIP() << "Set DUCT_SHADOW_PROFILE_PROJECT to the imported Sponza .ductproj";
    const auto project = config::LoadProject(*path.Unwrap());
    ASSERT_TRUE(project.IsOk()) << FormatError(project.GetError());
    const auto opened =
        projectAssets.Open(project.Unwrap(), scene.Jobs(), &scene.assets, &scene.vfs);
    ASSERT_TRUE(opened.IsOk()) << FormatError(opened.GetError());
    ASSERT_TRUE(projectAssets.CompleteInitialQuery().IsOk());
    ASSERT_TRUE(scene.vfs.Mount({"/engine", DUCT_ENGINE_RESOURCE_DIR}).IsOk());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(scene_renderer::kDefaultEnvironmentAssetId,
                                   scene_renderer::kDefaultEnvironmentVfsPath,
                                   resource::Traits<resource::EnvironmentResource>::GetTypeHash())
                    .IsOk());
    const auto bytes =
        editor::ReadBinaryFile(project.Unwrap().contentRoot / project.Unwrap().defaultScene);
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    const auto loaded = serializer.LoadForEditing(scene.scene, bytes.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    const scene_renderer::RenderSceneEnvironmentFallback environment{
        .environmentAssetId = scene_renderer::kDefaultEnvironmentAssetId};
    documentResources.SetLightingEnvironmentFallback(environment);
    documentResources.AcquireSceneResources(scene.scene);

    auto& world = scene.world;
    world.ForEachEntityWith<scene::PointLight>([](auto, auto& light) { light.enabled = false; });
    world.ForEachEntityWith<scene::SpotLight>([](auto, auto& light) { light.enabled = false; });
    world.ForEachEntityWith<scene::RectangleLight>(
        [](auto, auto& light) { light.enabled = false; });
    world.ForEachEntityWith<scene::DirectionalLight>(
        [](auto, auto& light) { light.castsShadow = false; });
    const auto point = scene.scene.CreateEntity().Unwrap();
    const auto spot = scene.scene.CreateEntity().Unwrap();
    const auto rectangle = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(point, {.position = {3.5F, 2.6F, 0.7F}}).IsOk());
    const auto down = math::Quat::FromAxisAngle({1, 0, 0}, math::kPi / 2.F);
    ASSERT_TRUE(
        scene.scene.SetTransform(spot, {.position = {0, 3.2F, -.8F}, .rotation = down}).IsOk());
    ASSERT_TRUE(scene.scene.SetTransform(rectangle, {.position = {-4, 3.5F, .2F}, .rotation = down})
                    .IsOk());
    ASSERT_TRUE(
        world.AddComponent<scene::PointLight>(point, scene::PointLight{.intensity = 45, .range = 8})
            .IsOk());
    ASSERT_TRUE(
        world.AddComponent<scene::SpotLight>(spot, scene::SpotLight{.intensity = 70, .range = 8})
            .IsOk());
    ASSERT_TRUE(
        world
            .AddComponent<scene::RectangleLight>(
                rectangle,
                scene::RectangleLight{.luminance = 80, .width = .7F, .height = .35F, .range = 8})
            .IsOk());

    constexpr render::Extent2D extent{1920, 1080};
    constexpr float3 eye{10.0F, 1.75F, 0.2F};
    scene::CameraView view;
    view.hasActiveCamera = true;
    view.cameraPosition = eye;
    view.viewMatrix = float4x4::TryLookAt(eye, {-8, 1.5F, 0}, {0, 1, 0}).Unwrap();
    view.projectionMatrix = float4x4::TryPerspective(1.04719755F, 16.0F / 9.0F, .1F, 80.F).Unwrap();
    view.viewProjectionMatrix = view.projectionMatrix * view.viewMatrix;
    auto& device = Device();
    auto timer = app::GpuFrameTimer::Create(device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    using Samples = std::map<std::string, std::vector<double>>;
    std::array<Samples, 2> samples;
    const auto atlasPass = "local_shadow_atlas/";
    const auto draw = [&] {
        return RenderAndReadViewport(
            *setup.context.platform, device, setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, view, {},
            {{.outputId = {"sponza.shadows"},
              .camera = render_runtime::ViewExternalCamera{view},
              .extent = extent,
              .environmentFallback =
                  render_runtime::EnvironmentOverride{environment.environmentAssetId},
              .enableDepthNormalPrepass = true}},
            nullptr, {}, nullptr, {},
            [&](frame_graph::Graph&) -> Result<void> {
                if (scene.runtime->GetFrameDiagnostics().preparedGeometryCount == 0)
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Sponza camera has no prepared geometry",
                                             ErrorSubsystem::Rendering);
                return Result<void>::Ok();
            },
            0.F, timer.Unwrap().get());
    };
    auto& pointLight = *world.TryGetComponent<scene::PointLight>(point);
    auto& spotLight = *world.TryGetComponent<scene::SpotLight>(spot);
    auto& areaLight = *world.TryGetComponent<scene::RectangleLight>(rectangle);
    for (const bool active : {false, true}) {
        pointLight.castsShadow = spotLight.castsShadow = areaLight.castsShadow = active;
        for (int i = 0; i < 30; ++i) {
            const auto drawn = draw();
            ASSERT_TRUE(drawn.IsOk()) << FormatError(drawn.GetError());
            if (i < 6)
                continue;
            if (i == 6 && active)
                WriteTemporalEvidence("sponza_point_spot_pcf_rectangle.raw", drawn.Unwrap().pixels);
            const auto& timing = timer.Unwrap()->Latest();
            ASSERT_EQ(timing.status, app::GpuTimingStatus::Ready);
            ASSERT_FALSE(timing.truncated);
            auto& values = samples[active ? 1 : 0];
            values["total"].push_back(timing.frameGpuNs / 1e6);
            EXPECT_EQ(std::ranges::count_if(
                          timing.passes,
                          [&](const auto& pass) { return pass.name.starts_with(atlasPass); }),
                      active ? 1 : 0);
            for (const auto& pass : timing.passes)
                values[pass.name].push_back(pass.gpuNs / 1e6);
        }
    }
    const auto& lights = world.GetSingleton<scene_renderer::RenderLightingData>().Unwrap().get();
    const scene_renderer::RenderViewData renderView{.hasActiveCamera = true,
                                                    .viewMatrix = view.viewMatrix,
                                                    .projectionMatrix = view.projectionMatrix,
                                                    .viewProjectionMatrix =
                                                        view.viewProjectionMatrix,
                                                    .cameraPosition = view.cameraPosition};
    using namespace render_pipeline_forward;
    const auto plan =
        PlanLocalShadows(*lights.localLights, std::array{LocalShadowView{renderView, extent}});
    ASSERT_TRUE(plan.IsOk()) << FormatError(plan.GetError());
    ASSERT_EQ(plan.Unwrap().grants.size(), 3U);
    EXPECT_EQ(plan.Unwrap().stats.allocatedFaces, 12U);
    for (const auto& grant : plan.Unwrap().grants)
        std::printf("[Sponza shadows] kind=%u faces=%u tile=%u\n",
                    static_cast<unsigned>(grant.key.kind), grant.faceCount, grant.tileSize);
    for (std::size_t active = 0; active < samples.size(); ++active)
        for (auto& [name, values] : samples[active]) {
            std::ranges::sort(values);
            const auto p50 = values[(values.size() - 1) / 2];
            const auto p95 = values[static_cast<std::size_t>(
                                        std::ceil(.95 * static_cast<double>(values.size()))) -
                                    1];
            std::printf("[Sponza shadows] active=%zu pass=%s N=%zu P50=%.3f ms P95=%.3f ms\n",
                        active, name.c_str(), values.size(), p50, p95);
        }
    const double increment = samples[1].at("total")[22] - samples[0].at("total")[22];
    std::printf("[Sponza shadows] P95 increment=%.3f ms\n", increment);
    EXPECT_LE(increment, 4.0);
    const auto baselineShaderRoot =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_SHADOW_BASELINE_SHADER_ROOT");
    ASSERT_TRUE(baselineShaderRoot.IsOk()) << FormatError(baselineShaderRoot.GetError());
    if (baselineShaderRoot.Unwrap())
        return;

    areaLight.enabled = false;
    for (const bool pointOnly : {true, false}) {
        pointLight.enabled = pointOnly;
        spotLight.enabled = !pointOnly;
        auto& radius = pointOnly ? pointLight.sourceRadius : spotLight.sourceRadius;
        std::array<double, 2> p95{};
        for (const int mode : {0, 1}) {
            radius = mode == 0 ? 0.F : 0.2F;
            std::vector<double> elapsed;
            for (int i = 0; i < 80; ++i) {
                const auto rendered = draw();
                ASSERT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
                if (i < 20)
                    continue;
                const auto& timing = timer.Unwrap()->Latest();
                ASSERT_EQ(timing.status, app::GpuTimingStatus::Ready);
                const auto pass = std::ranges::find(timing.passes, "scene_color/sponza.shadows",
                                                    &app::GpuPassTiming::name);
                ASSERT_NE(pass, timing.passes.end());
                elapsed.push_back(pass->gpuNs / 1e6);
            }
            std::ranges::sort(elapsed);
            p95[mode] = elapsed[56];
            std::printf("[Sponza shadows] %s radius=%.2f N=%zu P50=%.4f ms P95=%.4f ms\n",
                        pointOnly ? "Point" : "Spot", radius, elapsed.size(),
                        0.5 * (elapsed[29] + elapsed[30]), p95[mode]);
        }
        std::printf("[Sponza shadows] %s PCSS forward P95 increment=%.4f ms\n",
                    pointOnly ? "Point" : "Spot", p95[1] - p95[0]);
    }
}

TEST_F(ForwardRayLightmaps, PublishedRayIrradianceScaleTiming) {
    using namespace duct;
    const auto path =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_RAY_GI_SCALE_MANIFESTS");
    ASSERT_TRUE(path.IsOk()) << FormatError(path.GetError());
    if (!path.Unwrap())
        GTEST_SKIP() << "Set DUCT_RAY_GI_SCALE_MANIFESTS to an isolated project manifest directory";
    ASSERT_NO_FATAL_FAILURE(AddPublishedRayMeshes(*path.Unwrap(), scene.scene));
    ASSERT_TRUE(Sky(.25F).IsOk());
    const auto volume = scene.scene.CreateEntityWithId({0x6232, 1}).Unwrap();
    ASSERT_TRUE(
        scene.scene.SetTransform(volume, {.position = {0, 4, 0}, .scale = {16, 8, 16}}).IsOk());
    ASSERT_TRUE(
        scene.world
            .AddComponent<scene::IrradianceVolume>(volume, scene::IrradianceVolume{.spacing = 1.F})
            .IsOk());
    documentResources.AcquireSceneResources(scene.scene);

    using tests::rendering::IrradianceEvidenceView;
    const bool bistro = std::filesystem::path(*path.Unwrap()).filename() == "Bistro";
    const std::array views{
        bistro ? IrradianceEvidenceView{"street", {6, 2, 6}, {0, 2, 0}}
               : IrradianceEvidenceView{"atrium", {-8.81F, 1.59F, -.86F}, {-3, 2.76F, .24F}},
    };
    const auto recorded =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_RAY_GI_CAPTURE_FROM");
    ASSERT_TRUE(recorded.IsOk()) << FormatError(recorded.GetError());
    if (recorded.Unwrap()) {
        // The scale bake uses a controlled dim HDRI. Add a viewing light only when
        // replaying the saved DIRV; it cannot influence the measured bake.
        const auto sun = scene.scene.CreateEntity().Unwrap();
        const auto aim = math::TryFromToRotation({0, 0, -1}, {-.38F, .85F, .28F});
        ASSERT_TRUE(aim.IsOk()) << FormatError(aim.GetError());
        ASSERT_TRUE(scene.scene.SetTransform(sun, {.rotation = aim.Unwrap()}).IsOk());
        ASSERT_TRUE(scene.world
                        .AddComponent<scene::DirectionalLight>(
                            sun, scene::DirectionalLight{.intensity = .7F, .ambientStrength = 0})
                        .IsOk());
        const auto evidence = CaptureBakedViews(views, false, recorded.Unwrap());
        ASSERT_TRUE(evidence.IsOk()) << FormatError(evidence.GetError());
        return;
    }

    // The isolated content is adopted by the normal residency transaction. No project-index
    // publication is requested; report this separately from the real project Rebuild All.
    editorRequest.mode = editor::LightingBakeMode::IrradianceOnly;
    const auto began = std::chrono::steady_clock::now();
    const auto request = bake->Request(editorRequest);
    ASSERT_TRUE(request.IsOk()) << FormatError(request.GetError());
    const auto deadline = began + std::chrono::minutes(12);
    std::uint32_t frames = 0;
    std::uint64_t peak = 0;
    const auto memory = [&] {
        std::uint64_t local = 0;
        for (const auto& heap : Device().CaptureMemoryBudget().heaps)
            if (heap.budgetSupported &&
                (heap.domain == rhi::GpuMemoryDomain::DeviceLocal ||
                 heap.domain == rhi::GpuMemoryDomain::DeviceLocalHostVisible))
                local += heap.usageBytes;
        return local;
    };
    const auto initial = memory();
    while (bake->HasWork() && std::chrono::steady_clock::now() < deadline) {
        const auto polled = bake->Poll();
        ASSERT_TRUE(polled.IsOk()) << FormatError(polled.GetError());
        if (bake->HasWork()) {
            const auto draw = Draw();
            ASSERT_TRUE(draw.IsOk()) << FormatError(draw.GetError());
            ++frames;
            peak = (std::max)(peak, memory());
        }
    }
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Complete)
        << bake->StatusText() << " " << bake->Status().diagnostic;
    EXPECT_EQ(bake->Status().worldClones, 1U);
    EXPECT_EQ(bake->Status().raySceneBuilds, 1U);
    EXPECT_EQ(bake->Status().maskAlphaUploads, 1U);
    const auto offered = bake->IrradianceForFrame();
    ASSERT_TRUE(offered);
    const auto* handle =
        std::get_if<resource::Handle<resource::IrradianceVolumeResource>>(offered.get());
    ASSERT_NE(handle, nullptr);
    const auto resource = scene.resources.Get(*handle);
    ASSERT_TRUE(resource.IsOk()) << FormatError(resource.GetError());
    const auto& data = resource.Unwrap().get().GetDesc();
    EXPECT_EQ(data.grid.counts, (std::array<std::uint32_t, 3>{16, 8, 16}));
    std::uint32_t valid = 0;
    for (std::size_t i = 0; i < data.grid.SkyProbeCount(); ++i) {
        std::uint16_t w{};
        std::memcpy(&w, data.probeData.data() + 8 * i + 6, sizeof(w));
        valid += w == math::FloatToHalfBits(1.F);
    }
    const auto output =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_RAY_GI_SCALE_RESULT");
    ASSERT_TRUE(output.IsOk()) << FormatError(output.GetError());
    if (output.Unwrap()) {
        const auto bytes = resource::WriteIrradianceVolumeToBytes(resource.Unwrap().get());
        ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
        const auto saved =
            io::WriteBinaryFileAtomic(std::filesystem::path{*output.Unwrap()}, bytes.Unwrap());
        ASSERT_TRUE(saved.IsOk()) << FormatError(saved.GetError());
    }
    std::printf("[IRRADIANCE_SCALE] authored=%llu padded=%u valid=%u frames=%u wall_s=%.3f "
                "process_heap_initial=%llu process_heap_peak=%llu\n",
                static_cast<unsigned long long>(data.grid.ProbeCount()), data.grid.SkyProbeCount(),
                valid, frames,
                std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(),
                static_cast<unsigned long long>(initial), static_cast<unsigned long long>(peak));
    const auto evidence = CaptureBakedViews(views, false, {});
    ASSERT_TRUE(evidence.IsOk()) << FormatError(evidence.GetError());
}

TEST_F(ForwardRayLightmaps, PublishedRayGeometryBuildBudget) {
    using namespace duct;
    const auto root = tests::rendering::detail::ReadEnvironmentVariable("DUCT_RAY_SCALE_MANIFESTS");
    ASSERT_TRUE(root.IsOk());
    if (!root.Unwrap())
        GTEST_SKIP() << "Set DUCT_RAY_SCALE_MANIFESTS to the copied project manifest directory";
    ASSERT_TRUE(Device().GetFeatureProfile().supportsInlineRayQuery);
    const std::filesystem::path path{*root.Unwrap()};
    ecs::World sourceWorld;
    scene::World geometrySource(sourceWorld);
    ASSERT_TRUE(geometrySource.InitializeSnapshotCodecs().IsOk());
    ASSERT_NO_FATAL_FAILURE(AddPublishedRayMeshes(path, geometrySource));
    std::size_t meshes = 0;
    sourceWorld.ForEachEntityWith<const scene::MeshRenderer>([&](auto, const auto&) { ++meshes; });
    auto frozen = editor::FreezeRayBakeScene(geometrySource, scene.assets, scene.resources);
    ASSERT_TRUE(frozen.IsOk()) << FormatError(frozen.GetError());
    auto packed = editor::PackRayBakeScene(frozen.Unwrap(), std::atomic_bool{false},
                                           render_runtime::RayBakeBackend::Hardware);
    ASSERT_TRUE(packed.IsOk()) << FormatError(packed.GetError());
    auto& data = packed.Unwrap();
    const auto blendMaterials = std::ranges::count_if(frozen.Unwrap().materials, [](const auto& m) {
        return m.second->GetAlphaMode() == MaterialAlphaMode::Blend;
    });
    std::printf("[RAY_MASK_SCALE] materials=%zu triangles=%zu blend_materials=%zu "
                "source_planes=%zu unique_planes=%zu alpha_bytes=%zu aux_bytes=%zu\n",
                data.maskMaterials, data.maskTriangles, static_cast<std::size_t>(blendMaterials),
                data.alphaSourcePlanes, data.alphaUniquePlanes,
                data.maskAlpha.size() * sizeof(std::uint32_t), data.maskAuxBytes);
    std::size_t triangles = 0, geometry = 0;
    for (const auto& instance : data.hardware) {
        std::size_t count = 0;
        for (const auto& range : instance.ranges)
            count += range.indexCount / 3;
        EXPECT_LE(count, render_runtime::kMaxRayBakeBlasPrimitives);
        triangles += count;
        geometry += instance.ranges.size();
    }
    const auto time = [] { return std::chrono::steady_clock::now(); };
    const auto uploadStarted = time();
    auto& gpu = *setup.context.gpuRuntime;
    auto owner = render_runtime::RayBakeGpuScene::CreateHardware(gpu, *scene.runtime, data.scene,
                                                                 data.hardware, 0, data.maskAlpha);
    ASSERT_TRUE(owner.IsOk()) << FormatError(owner.GetError());
    auto& ray = *owner.Unwrap();
    while (!ray.IsHardwarePrepared()) {
        const auto prepared = ray.PrepareHardwareStep();
        ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    }
    const auto uploaded = time();
    const auto initial = ray.HardwareBuildStats();
    const auto resident = [&] {
        const auto report = Device().CaptureResourceLeakReport();
        std::uint64_t bytes = 0;
        std::size_t workspaces = 0;
        for (const auto& block : report.backingResources) {
            bytes += block.bytes;
            workspaces += block.debugName == "ray_bake_scratch_workspace";
        }
        EXPECT_TRUE(std::ranges::none_of(report.committedResources, [](const auto& entry) {
            return entry.debugName == "ray_bake_as_scratch";
        }));
        return std::pair{bytes, workspaces};
    };
    const auto draw = [&](const std::function<Result<void>(frame_graph::Graph&)>& append = {}) {
        return RenderAndReadViewport(*setup.context.platform, Device(),
                                     setup.context.primaryPresentationTarget, *scene.runtime,
                                     *scene.lifecycle, camera, {}, Views(), nullptr, {}, nullptr,
                                     {}, append);
    };
    for (int frame = 0; frame < 6; ++frame) {
        const auto drawn = draw();
        ASSERT_TRUE(drawn.IsOk()) << FormatError(drawn.GetError());
    }
    const auto [baseline, idleWorkspaces] = resident();
    EXPECT_EQ(idleWorkspaces, 0U);
    const auto buildStart = time();
    std::uint64_t peak = baseline;
    std::uint64_t scratchPeak = 0;
    std::size_t scratchAllocations = 0;
    for (std::size_t i = 0; i <= initial.uniqueBlas; ++i) {
        const auto drawn = draw([&](frame_graph::Graph& graph) -> Result<void> {
            DUCT_TRY_ASSIGN(const bool build, ray.AppendHardwareBuild(graph.GetBuilder()));
            EXPECT_TRUE(build);
            return Result<void>::Ok();
        });
        ASSERT_TRUE(drawn.IsOk()) << FormatError(drawn.GetError());
        const auto [bytes, workspaces] = resident();
        EXPECT_LE(workspaces, 1U);
        peak = (std::max)(peak, bytes);
        const auto transient = scene.runtime->GetFrameDiagnostics().transientMemory;
        ASSERT_TRUE(transient);
        EXPECT_GT(transient->scratchRequestedBytes, 0U);
        scratchAllocations += transient->scratchPeakPhysicalGrowthBytes != 0;
        scratchPeak = (std::max)(scratchPeak, transient->scratchPeakPhysicalGrowthBytes);
        ray.RecordBuildSubmission(
            Device().GraphicsRetirementToken(Device().GetLastSubmittedGpuProgress()));
        const auto finished = ray.PollHardwareBuild();
        ASSERT_TRUE(finished.IsOk()) << FormatError(finished.GetError());
        ASSERT_TRUE(finished.Unwrap());
    }
    const auto buildWall = time() - buildStart;
    EXPECT_LE(scratchAllocations, 1U);
    for (int frame = 0; frame < 2; ++frame) {
        const auto drawn = draw();
        ASSERT_TRUE(drawn.IsOk()) << FormatError(drawn.GetError());
    }
    const auto [after, remainingWorkspaces] = resident();
    EXPECT_EQ(remainingWorkspaces, 0U);
    EXPECT_EQ(after, baseline);
    std::printf("[RAY_SCALE_SCRATCH] baseline=%llu peak=%llu end=%llu workspace_peak=%llu "
                "workspace_allocations=%zu\n",
                static_cast<unsigned long long>(baseline), static_cast<unsigned long long>(peak),
                static_cast<unsigned long long>(after),
                static_cast<unsigned long long>(scratchPeak), scratchAllocations);
    const auto stats = ray.HardwareBuildStats();
    EXPECT_GT(stats.blasNs, 0.);
    EXPECT_GT(stats.tlasNs, 0.);
    std::printf("[RAY_SCALE_AS] meshes=%zu triangles=%zu geometry=%zu instances=%zu blas=%zu "
                "blas_bytes=%llu tlas_bytes=%llu scratch_bytes=%llu metadata_bytes=%zu "
                "freeze_ms=%.3f metadata_ms=%.3f upload_ms=%.3f build_wall_ms=%.3f "
                "blas_ms=%.3f max_blas_ms=%.3f tlas_ms=%.3f\n",
                meshes, triangles, geometry, stats.instances, stats.uniqueBlas,
                static_cast<unsigned long long>(stats.blasBytes),
                static_cast<unsigned long long>(stats.tlasBytes),
                static_cast<unsigned long long>(stats.scratchBytes),
                data.scene.size() * sizeof(editor::BakeUint4), frozen.Unwrap().freezeMs,
                data.metadataMs,
                std::chrono::duration<double, std::milli>(uploaded - uploadStarted).count(),
                std::chrono::duration<double, std::milli>(buildWall).count(), stats.blasNs / 1e6,
                stats.maxBlasNs / 1e6, stats.tlasNs / 1e6);
    const auto shutdown = ray.Shutdown();
    ASSERT_TRUE(shutdown.IsOk()) << FormatError(shutdown.GetError());
    gpu.CollectRetired();
    EXPECT_TRUE(std::ranges::none_of(Device().CaptureResourceLeakReport().committedResources,
                                     [](const auto& record) {
                                         return record.handleKind == "AccelerationStructure" ||
                                                record.debugName == "ray_bake_mask_alpha";
                                     }));
}

TEST_F(ForwardRayLightmaps, ImportedProjectMeshPublishesLightmap) {
    using namespace duct;
    const auto admission =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_RAY_SCALE_ADMISSION");
    ASSERT_TRUE(admission.IsOk());
    const auto scaleMesh =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_RAY_SCALE_RECEIVER");
    ASSERT_TRUE(scaleMesh.IsOk());
    const auto pairs = tests::rendering::detail::ReadEnvironmentVariable("DUCT_RAY_SCALE_PAIRS");
    ASSERT_TRUE(pairs.IsOk());
    const auto evidencePath =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_RAY_SCALE_EVIDENCE");
    ASSERT_TRUE(evidencePath.IsOk());
    const auto baseline =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_LIGHTMAP_BASELINE_ONLY");
    const auto density = tests::rendering::detail::ReadEnvironmentVariable("DUCT_LIGHTMAP_DENSITY");
    const auto edge = tests::rendering::detail::ReadEnvironmentVariable("DUCT_LIGHTMAP_PAGE_EDGE");
    const auto persist =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_LIGHTMAP_SAVE_EVIDENCE_PROJECT");
    ASSERT_TRUE(baseline.IsOk() && density.IsOk() && edge.IsOk() && persist.IsOk());
    std::filesystem::path projectPath;
#if defined(_MSC_VER) && defined(_WIN32)
    char* path = nullptr;
    std::size_t length = 0;
    ASSERT_EQ(_dupenv_s(&path, &length, "DUCT_LIGHTMAP_TEST_PROJECT"), 0);
    const std::unique_ptr<char, decltype(&std::free)> storage(path, &std::free);
    if (path)
        projectPath = path;
#else
    if (const auto* path = std::getenv("DUCT_LIGHTMAP_TEST_PROJECT"))
        projectPath = path;
#endif
    if (projectPath.empty())
        GTEST_SKIP() << "Set DUCT_LIGHTMAP_TEST_PROJECT to an imported .ductproj";

    const auto project = config::LoadProject(projectPath);
    ASSERT_TRUE(project.IsOk()) << FormatError(project.GetError());
    const auto opened =
        projectAssets.Open(project.Unwrap(), scene.Jobs(), &scene.assets, &scene.vfs);
    ASSERT_TRUE(opened.IsOk()) << FormatError(opened.GetError());
    const auto adopted = projectAssets.CompleteInitialQuery();
    ASSERT_TRUE(adopted.IsOk()) << FormatError(adopted.GetError());
    ASSERT_TRUE(
        scene.vfs.Mount({.virtualRoot = "/engine", .physicalRoot = DUCT_ENGINE_RESOURCE_DIR})
            .IsOk());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(scene_renderer::kDefaultEnvironmentAssetId,
                                   scene_renderer::kDefaultEnvironmentVfsPath,
                                   resource::Traits<resource::EnvironmentResource>::GetTypeHash())
                    .IsOk());
    const auto bytes =
        editor::ReadBinaryFile(project.Unwrap().contentRoot / project.Unwrap().defaultScene);
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    const auto loaded = serializer.LoadForEditing(scene.scene, bytes.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());

    const auto reportAdmission = [](const auto& frozen, const auto& packed) {
        std::vector<core::ArtifactId> meshes;
        std::size_t geometries = 0;
        for (const auto& instance : packed.ray.hardware) {
            if (std::ranges::find(meshes, instance.geometryKey) == meshes.end())
                meshes.push_back(instance.geometryKey);
            geometries += instance.ranges.size();
        }
        std::printf("[RAY_SCALE_ADMISSION] instances=%zu result=admitted receivers=%zu "
                    "unique_meshes=%zu geometries=%zu\n",
                    frozen.instances.size(), packed.receivers.size(), meshes.size(), geometries);
    };
    if (admission.Unwrap() && !scaleMesh.Unwrap()) {
        const auto frozen = editor::FreezeRayBakeScene(scene.scene, scene.assets, scene.resources);
        ASSERT_TRUE(frozen.IsOk()) << FormatError(frozen.GetError());
        const auto packed = editor::PackLightmapBakeScene(frozen.Unwrap(), std::atomic_bool{false},
                                                          render_runtime::RayBakeBackend::Hardware);
        if (packed.IsErr())
            std::printf("[RAY_SCALE_ADMISSION] instances=%zu result=rejected reason=%s\n",
                        frozen.Unwrap().instances.size(), FormatError(packed.GetError()).c_str());
        else
            reportAdmission(frozen.Unwrap(), packed.Unwrap());
        return;
    }

    if (scaleMesh.Unwrap()) {
        // The copied Bistro project can be empty. Add the published package as an identity
        // placement only when the source scene has no matching authored instance.
        const auto receiverPath = std::filesystem::path{*scaleMesh.Unwrap()};
        const auto manifestBytes =
            editor::ReadBinaryFile(project.Unwrap().contentRoot / receiverPath);
        ASSERT_TRUE(manifestBytes.IsOk()) << FormatError(manifestBytes.GetError());
        const auto manifest = asset_manifest_io::ParseManifestFromJson(manifestBytes.Unwrap());
        ASSERT_TRUE(manifest.IsOk()) << FormatError(manifest.GetError());
        const auto asset = manifest.Unwrap().rootMeshAssetId;
        std::vector<ecs::EntityHandle> unwanted;
        bool found = false;
        scene.world.ForEachEntityWith<scene::MeshRenderer>([&](auto entity, auto& mesh) {
            if (mesh.meshRef.assetId == asset)
                found = true;
            else
                unwanted.push_back(entity);
        });
        for (const auto entity : unwanted)
            ASSERT_TRUE(scene.scene.DestroyEntity(entity).IsOk());
        if (!found) {
            const auto entity = scene.scene.CreateEntityWithId({0x73c4, 1}).Unwrap();
            ASSERT_TRUE(scene.scene.SetName(entity, receiverPath.stem().string()).IsOk());
            scene::MeshRenderer renderer;
            renderer.meshRef.assetId = asset;
            renderer.mobility = scene::MeshMobility::Static;
            for (const auto& entry : manifest.Unwrap().assets) {
                if (entry.kind != resource::asset_kind_ids::kMaterial)
                    continue;
                if (renderer.materials.size() <= entry.slot)
                    renderer.materials.resize(std::size_t{entry.slot} + 1);
                renderer.materials[entry.slot].assetId = entry.assetId;
            }
            ASSERT_TRUE(
                scene.world.AddComponent<scene::MeshRenderer>(entity, std::move(renderer)).IsOk());
        }
        if (!scene.world.HasEntitiesWith<const scene::EnvironmentComponent>()) {
            const auto sky = scene.scene.CreateEntityWithId({0x73c4, 2}).Unwrap();
            ASSERT_TRUE(
                scene.world
                    .AddComponent<scene::EnvironmentComponent>(
                        sky, scene::EnvironmentComponent{.skyMode = scene::SkyMode::Physical})
                    .IsOk());
        }
        ASSERT_TRUE(scene.scene.SetLightmaps(nullptr).IsOk());
        scene.scene.SetBakedLightmapAssetId({});
        std::printf("[RAY_SCALE_RECEIVER] manifest=%s placement=%s\n",
                    receiverPath.generic_string().c_str(), found ? "authored" : "identity");
        const auto handle = resource::LoadMeshArtifact(asset, scene.assets, scene.resources);
        ASSERT_TRUE(handle.IsOk()) << FormatError(handle.GetError());
        const auto& mesh = scene.resources.Get(handle.Unwrap()).Unwrap().get();
        auto bounds = mesh.GetBoundingBox();
        const auto sourcePart =
            tests::rendering::detail::ReadEnvironmentVariable("DUCT_RAY_SCALE_SOURCE_PART");
        ASSERT_TRUE(sourcePart.IsOk());
        if (sourcePart.Unwrap()) {
            const auto ordinal = std::stoul(*sourcePart.Unwrap());
            ASSERT_LT(ordinal, mesh.GetSubMeshes().size());
            const auto& part = mesh.GetSubMeshes()[ordinal];
            const auto indices = mesh.GetIndices().subspan(part.indexOffset, part.indexCount);
            std::vector<std::uint32_t> remap(mesh.GetVertices().size(), UINT32_MAX);
            std::vector<StaticMeshVertex> vertices;
            std::vector<std::uint32_t> reconstructed;
            for (const auto index : indices) {
                if (remap[index] == UINT32_MAX) {
                    remap[index] = static_cast<std::uint32_t>(vertices.size());
                    vertices.push_back(mesh.GetVertices()[index]);
                }
                reconstructed.push_back(remap[index]);
            }
            MeshResource subset(std::move(vertices), std::move(reconstructed));
            bounds = subset.GetBoundingBox();
            constexpr AssetId subsetAsset{0x73c2, 999};
            constexpr core::ArtifactId subsetArtifact{0x73c3, 999};
            const auto serialized = resource::WriteMeshToBytes(subset);
            ASSERT_TRUE(serialized.IsOk()) << FormatError(serialized.GetError());
            ASSERT_TRUE(io::WriteBinaryFileAtomic(fixtures->Subpath("source-submesh.ductmesh"),
                                                  serialized.Unwrap())
                            .IsOk());
            ASSERT_TRUE(scene.assets
                            .RegisterAsset(subsetAsset, "/ray/source-submesh.ductmesh",
                                           resource::Traits<MeshResource>::GetTypeHash(),
                                           subsetArtifact)
                            .IsOk());
            scene.world.ForEachEntityWith<scene::MeshRenderer>([&](auto, auto& renderer) {
                if (renderer.meshRef.assetId != asset)
                    return;
                const auto material = part.materialSlot < renderer.materials.size()
                                          ? renderer.materials[part.materialSlot]
                                          : resource::Ref<MaterialResource>{};
                renderer.meshRef = {.assetId = subsetAsset};
                renderer.materials = {material};
            });
            std::printf("[RAY_SCALE_SUBMESH] ordinal=%lu triangles=%zu original_uv1=1\n", ordinal,
                        indices.size() / 3);
        }
        const auto center = (bounds.min + bounds.max) * .5F;
        const auto span = (std::max)({bounds.max.x - bounds.min.x, bounds.max.y - bounds.min.y,
                                      bounds.max.z - bounds.min.z, 1.F});
        const auto eye = center + float3{.22F, -.06F, .22F} * span;
        camera.cameraPosition = eye;
        camera.viewMatrix = float4x4::TryLookAt(eye, center, {0, 1, 0}).Unwrap();
        camera.projectionMatrix = float4x4::TryPerspective(1.F, 1.6F, .05F, 4 * span).Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        ASSERT_TRUE(scene.resources.Unload(handle.Unwrap()).IsOk());
    } else if (evidencePath.Unwrap()) {
        constexpr float3 eye{4.3F, 1.2F, .2F};
        camera.cameraPosition = eye;
        camera.viewMatrix = float4x4::TryLookAt(eye, {-2.F, 3.1F, 1.8F}, {0, 1, 0}).Unwrap();
        camera.projectionMatrix = float4x4::TryPerspective(1.F, 16.F / 9.F, .1F, 80.F).Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    }

    core::ArtifactId reopenedArtifact{};
    if (!scene.scene.GetBakedLightmapAssetId().IsNull()) {
        const scene_renderer::RenderSceneEnvironmentFallback fallback{
            .environmentAssetId = scene_renderer::kDefaultEnvironmentAssetId};
        editorRequest.environmentFallback = fallback;
        documentResources.SetLightingEnvironmentFallback(fallback);
        documentResources.AcquireSceneResources(scene.scene);
        ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
        reopenedArtifact = scene.scene.GetLightmaps()->artifactId;
        ASSERT_FALSE(reopenedArtifact.IsNull());
    }

    const auto writeEvidence = [&](const std::filesystem::path& folder) {
        const auto capture = [&](std::string_view name, float3 eye, float3 target) {
            auto view = camera;
            view.cameraPosition = eye;
            view.viewMatrix = float4x4::TryLookAt(eye, target, {0, 1, 0}).Unwrap();
            view.viewProjectionMatrix = view.projectionMatrix * view.viewMatrix;
            auto requests = Views();
            requests.front().extent = {1920, 1080};
            requests.front().camera = render_runtime::ViewExternalCamera{view};
            const auto image = RenderAndReadViewport(
                *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
                *scene.runtime, *scene.lifecycle, view, {}, std::move(requests));
            ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
            ASSERT_TRUE(io::WriteBinaryFileAtomic(folder / (std::string(name) + ".rgba8"),
                                                  image.Unwrap().pixels)
                            .IsOk());
            std::printf("[LIGHTMAP_VIEW] name=%.*s width=%u height=%u\n",
                        static_cast<int>(name.size()), name.data(), image.Unwrap().width,
                        image.Unwrap().height);
        };
        ASSERT_NO_FATAL_FAILURE(capture("arcade", {4.3F, 1.2F, .2F}, {-2.F, 3.1F, 1.8F}));
        ASSERT_NO_FATAL_FAILURE(capture("column", {1.5F, -3.7F, -3.0F}, {0.F, -3.9F, 0.F}));
        ASSERT_NO_FATAL_FAILURE(capture("gallery", {6.3F, -.1F, 1.4F}, {3.F, 0.F, -1.F}));
    };

    if (evidencePath.Unwrap() && baseline.Unwrap()) {
        ASSERT_FALSE(reopenedArtifact.IsNull());
        std::printf("[LIGHTMAP_V1_MOUNT] artifact=%s receivers=%zu\n",
                    core::FormatGuid(reopenedArtifact).c_str(),
                    scene.scene.GetLightmaps()->surfaces.size());
        ASSERT_NO_FATAL_FAILURE(writeEvidence(*evidencePath.Unwrap()));
        return;
    }

    // Isolate the surface stage in memory; the copied scene and probe assets stay untouched.
    const auto remove = [&]<typename T>() {
        std::vector<ecs::EntityHandle> entities;
        scene.world.ForEachEntityWith<const T>(
            [&](auto entity, const auto&) { entities.push_back(entity); });
        for (const auto entity : entities)
            ASSERT_TRUE(scene.world.RemoveComponent<T>(entity).IsOk());
    };
    if (!evidencePath.Unwrap()) {
        ASSERT_NO_FATAL_FAILURE(remove.operator()<scene::IrradianceVolume>());
        ASSERT_NO_FATAL_FAILURE(remove.operator()<scene::ReflectionProbe>());
    }

    if (!reopenedArtifact.IsNull() && !evidencePath.Unwrap()) {
        documentResources.AcquireSceneResources(scene.scene);
        ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
        ASSERT_EQ(scene.scene.GetLightmaps()->artifactId, reopenedArtifact);
        auto actualDocument = editor::SceneDocument::Create(
            editor::SceneDocumentSource::ProjectSceneFile(project.Unwrap().contentRoot /
                                                              project.Unwrap().defaultScene,
                                                          project.Unwrap().defaultScene),
            scene.scene, serializer, commands, project.Unwrap().contentRoot, 0, false,
            project.Unwrap().projectRoot, &projectAssets);
        ASSERT_TRUE(actualDocument.IsOk()) << FormatError(actualDocument.GetError());
        editorRequest.document = actualDocument.Unwrap().get();
        ++generation;
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        if (scene.scene.GetLightmaps()->bakeSettings == scene.scene.GetLightmapBakeSettings()) {
            bake->Bake();
            ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
            EXPECT_EQ(bake->StatusText(), "Up to date.");
            EXPECT_FALSE(bake->HasWork());
            EXPECT_FALSE(bake->BakeStartedNs());
        } else {
            EXPECT_TRUE(bake->LightmapsNeedRebake());
            EXPECT_EQ(scene.scene.GetLightmaps()->artifactId, reopenedArtifact);
        }
        std::printf("[LIGHTMAP_PROJECT_REOPEN] artifact=%s receivers=%zu status=%s\n",
                    core::FormatGuid(reopenedArtifact).c_str(),
                    scene.scene.GetLightmaps()->surfaces.size(), bake->StatusText().c_str());
        ASSERT_TRUE(bake->Shutdown().IsOk());
        editorRequest.document = document.get();
        ASSERT_TRUE(scene.scene.SetLightmaps(nullptr).IsOk());
        scene.scene.SetBakedLightmapAssetId({});
    }
    scene.world.ForEachEntityWith<scene::MeshRenderer>(
        [](auto, auto& mesh) { mesh.mobility = scene::MeshMobility::Static; });
    documentResources.AcquireSceneResources(scene.scene);
    editorRequest.quality.lightmapPairs = editor::LightingBakeQuality{}.lightmapPairs;
    if (pairs.Unwrap())
        editorRequest.quality.lightmapPairs =
            static_cast<std::uint32_t>(std::stoul(*pairs.Unwrap()));
    auto settings = scene.scene.GetLightmapBakeSettings();
    if (density.Unwrap())
        settings.texelsPerMeter = std::stof(*density.Unwrap());
    if (edge.Unwrap())
        settings.preferredPageEdge = static_cast<std::uint32_t>(std::stoul(*edge.Unwrap()));
    ASSERT_TRUE(scene.scene.SetLightmapBakeSettings(settings).IsOk());
    if (admission.Unwrap()) {
        const auto frozen = editor::FreezeRayBakeScene(scene.scene, scene.assets, scene.resources);
        ASSERT_TRUE(frozen.IsOk()) << FormatError(frozen.GetError());
        const auto packed = editor::PackLightmapBakeScene(frozen.Unwrap(), std::atomic_bool{false},
                                                          render_runtime::RayBakeBackend::Hardware);
        if (packed.IsErr())
            std::printf("[RAY_SCALE_ADMISSION] instances=%zu result=rejected reason=%s\n",
                        frozen.Unwrap().instances.size(), FormatError(packed.GetError()).c_str());
        else
            reportAdmission(frozen.Unwrap(), packed.Unwrap());
        return;
    }

    std::unique_ptr<editor::SceneDocument> evidenceDocument;
    if (persist.Unwrap()) {
        auto sourceLocation = editor::SceneDocumentSource::ProjectSceneFile(
            project.Unwrap().contentRoot / project.Unwrap().defaultScene,
            project.Unwrap().defaultScene);
        auto actualDocument = editor::SceneDocument::Create(
            std::move(sourceLocation), scene.scene, serializer, commands,
            project.Unwrap().contentRoot, 0, false, project.Unwrap().projectRoot, &projectAssets);
        ASSERT_TRUE(actualDocument.IsOk()) << FormatError(actualDocument.GetError());
        evidenceDocument = std::move(actualDocument).Unwrap();
        editorRequest.document = evidenceDocument.get();
        ++generation;
    }
    const auto run =
        Bake(evidencePath.Unwrap().has_value(),
             evidencePath.Unwrap() ? std::chrono::minutes{12} : std::chrono::minutes{3});
    ASSERT_TRUE(run.IsOk()) << FormatError(run.GetError());
    const auto& set = *scene.scene.GetLightmaps();
    const auto& atlas = scene.resources.Get(set.atlas).Unwrap().get().GetDesc();
    const auto pitch = 8ULL * atlas.pageWidth;
    std::vector<std::byte> row(pitch);
    std::uint64_t valid = 0;
    for (std::uint32_t page = 0; page < atlas.pageCount; ++page)
        for (std::uint32_t y = 0; y < atlas.pageHeight; ++y) {
            const auto read = atlas.ReadPlaneRows(page, 0, y, 1, row, pitch);
            ASSERT_TRUE(read.IsOk()) << FormatError(read.GetError());
            for (std::size_t alpha = 6; alpha < row.size(); alpha += 8) {
                std::uint16_t word;
                std::memcpy(&word, row.data() + alpha, sizeof(word));
                valid += math::HalfBitsToFloat(word) > 0.F;
            }
        }
    std::printf("[LIGHTMAP_PROJECT] %u x %u, pages=%u, receivers=%zu, valid texels=%llu\n",
                atlas.pageWidth, atlas.pageHeight, atlas.pageCount, set.surfaces.size(),
                static_cast<unsigned long long>(valid));
    EXPECT_GT(valid, 0U);
    if (evidencePath.Unwrap()) {
        const std::filesystem::path output{*evidencePath.Unwrap()};
        if (!evidenceDocument) {
            const auto dumped = resource::WriteLightmapFile(output / "atlas.ductlightmap", atlas,
                                                            std::atomic_bool{false});
            ASSERT_TRUE(dumped.IsOk()) << FormatError(dumped.GetError());
        }
        ASSERT_NO_FATAL_FAILURE(writeEvidence(output));
        if (evidenceDocument) {
            const auto saved = evidenceDocument->Save();
            ASSERT_TRUE(saved.IsOk()) << FormatError(saved.GetError());
        }
    }
}

TEST_F(ForwardRayLightmaps, SponzaPhysicalSkyRebuildAll) {
    using namespace duct;
    const auto path = tests::rendering::detail::ReadEnvironmentVariable("DUCT_SPONZA_BAKE_PROJECT");
    ASSERT_TRUE(path.IsOk()) << FormatError(path.GetError());
    if (!path.Unwrap())
        GTEST_SKIP() << "Set DUCT_SPONZA_BAKE_PROJECT to a disposable imported Sponza .ductproj; "
                        "Rebuild All writes lighting assets.";
    const auto loadedProject = config::LoadProject(*path.Unwrap());
    ASSERT_TRUE(loadedProject.IsOk()) << FormatError(loadedProject.GetError());
    const auto& project = loadedProject.Unwrap();
    const auto opened = projectAssets.Open(project, scene.Jobs(), &scene.assets, &scene.vfs);
    ASSERT_TRUE(opened.IsOk()) << FormatError(opened.GetError());
    const auto adopted = projectAssets.CompleteInitialQuery();
    ASSERT_TRUE(adopted.IsOk()) << FormatError(adopted.GetError());
    ASSERT_TRUE(scene.vfs.Mount({"/engine", DUCT_ENGINE_RESOURCE_DIR}).IsOk());

    const auto scenePath = project.contentRoot / project.defaultScene;
    const auto bytes = editor::ReadBinaryFile(scenePath);
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    const auto loaded = serializer.LoadForEditing(scene.scene, bytes.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    bool physicalSky = false;
    scene.world.ForEachEntityWith<scene::EnvironmentComponent>([&](auto, auto& sky) {
        sky.skyMode = scene::SkyMode::Physical;
        sky.environment = {};
        physicalSky = true;
    });
    ASSERT_TRUE(physicalSky);
    scene.world.ForEachEntityWith<scene::MeshRenderer>(
        [](auto, auto& mesh) { mesh.mobility = scene::MeshMobility::Static; });
    std::vector<ecs::EntityHandle> volumes, probes;
    scene.world.ForEachEntityWith<scene::IrradianceVolume>([&](auto entity, auto& volume) {
        // Imported Sponza copies can contain irradiance from an older resource schema.
        volume.irradiance = {};
        volumes.push_back(entity);
    });
    scene.world.ForEachEntityWith<const scene::ReflectionProbe>(
        [&](auto entity, const auto&) { probes.push_back(entity); });
    ASSERT_FALSE(volumes.empty());
    ASSERT_FALSE(probes.empty());

    auto documentSource =
        editor::SceneDocumentSource::ProjectSceneFile(scenePath, project.defaultScene);
    const auto metadata = asset_database::LoadSourceMeta(scenePath);
    ASSERT_TRUE(metadata.IsOk()) << FormatError(metadata.GetError());
    documentSource.sourceAssetId = metadata.Unwrap().assetId;
    auto actualDocument = editor::SceneDocument::Create(documentSource, scene.scene, serializer,
                                                        commands, project.contentRoot, 0, false,
                                                        project.projectRoot, &projectAssets);
    ASSERT_TRUE(actualDocument.IsOk()) << FormatError(actualDocument.GetError());
    document = std::move(actualDocument).Unwrap();
    editorRequest.document = document.get();
    editorRequest.quality = {};
    documentResources.AcquireSceneResources(scene.scene);

    camera.cameraPosition = {10.F, 1.75F, .2F};
    camera.viewMatrix =
        float4x4::TryLookAt(camera.cameraPosition, {-8, 1.5F, 0}, {0, 1, 0}).Unwrap();
    camera.projectionMatrix = float4x4::TryPerspective(math::kPi / 3.F, 1.F, .1F, 80.F).Unwrap();
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    using tests::rendering::IrradianceEvidenceView;
    constexpr std::array views{
        IrradianceEvidenceView{"courtyard", {10, 1.75F, .2F}, {-8, 2.2F, 0}},
        IrradianceEvidenceView{"arcade", {1, 1.75F, 3.7F}, {-6, 1.8F, 0}},
        IrradianceEvidenceView{"inside-wall", {-6, 1.7F, 4.7F}, {-4, 1.6F, 3.1F}},
        IrradianceEvidenceView{"north-corridor", {1.5F, -3.7F, -3.F}, {-3, -2.9F, 1.5F}},
        IrradianceEvidenceView{"up-to-upper-vault", {.1F, -4.9F, .6F}, {-1, 3.7F, -4.6F}},
        IrradianceEvidenceView{"upper-arcade", {6.3F, -.1F, 1.4F}, {-5, 0, 3.3F}},
        IrradianceEvidenceView{"sun-patch-corridor", {6.3F, .65F, -4.3F}, {-4, .45F, -4.F}},
    };
    const auto recorded =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_RAY_GI_CAPTURE_FROM");
    ASSERT_TRUE(recorded.IsOk()) << FormatError(recorded.GetError());
    if (recorded.Unwrap()) {
        const auto evidence = CaptureBakedViews(views, true, recorded.Unwrap());
        ASSERT_TRUE(evidence.IsOk()) << FormatError(evidence.GetError());
        return;
    }

    std::size_t preparedGeometry = 0;
    const auto warm = RenderAndReadViewport(
        *setup.context.platform, Device(), setup.context.primaryPresentationTarget, *scene.runtime,
        *scene.lifecycle, camera, {}, Views(), nullptr, {}, nullptr, {},
        [&](frame_graph::Graph&) -> Result<void> {
            preparedGeometry = scene.runtime->GetFrameDiagnostics().preparedGeometryCount;
            return Result<void>::Ok();
        });
    ASSERT_TRUE(warm.IsOk()) << FormatError(warm.GetError());
    ASSERT_GT(preparedGeometry, 0U);
    const auto observe = [&] {
        return bake->Observe(editorRequest, false, projectAssets,
                             document->CommandStack().EditSequence());
    };
    const auto observed = observe();
    ASSERT_TRUE(observed.IsOk()) << FormatError(observed.GetError());
    std::printf("[Sponza Rebuild All] geometry draws=%zu; irradiance volumes=%zu; "
                "reflection probes=%zu\n",
                preparedGeometry, volumes.size(), probes.size());
    std::fflush(stdout);
    bake->RebuildAll();
    std::uint64_t catalogRevision = 0;
    bool capturedGi = false, capturedReflection = false, bakedLightmaps = false;
    std::optional<editor::LightingBakeStage> lastStage;
    const auto end = std::chrono::steady_clock::now() + std::chrono::minutes(18);
    while (bake->HasWork() && std::chrono::steady_clock::now() < end) {
        ASSERT_TRUE(projectAssets.Poll().IsOk()) << projectAssets.Diagnostic();
        if (const auto snapshot = projectAssets.Snapshot();
            snapshot && snapshot->revision != catalogRevision) {
            catalogRevision = snapshot->revision;
            if (!snapshot->reboundAssets.empty()) {
                documentResources.AcquireSceneResources(scene.scene);
                bake->NotifyAssetsChanged(snapshot->reboundAssets);
            }
        }
        const auto advanced = observe();
        ASSERT_TRUE(advanced.IsOk()) << FormatError(advanced.GetError());
        const auto status = bake->Status();
        if (lastStage != status.stage) {
            std::printf("[Sponza Rebuild All] %s\n", bake->StatusText().c_str());
            std::fflush(stdout);
            lastStage = status.stage;
        }
        capturedGi |= status.stage == editor::LightingBakeStage::IrradianceFinal &&
                      status.completedProbes > 0;
        if (bake->Capture())
            capturedReflection |= status.stage == editor::LightingBakeStage::Reflections;
        bakedLightmaps |= status.stage == editor::LightingBakeStage::Lightmaps;
        const auto frame = Draw();
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    }
    ASSERT_FALSE(bake->HasWork()) << bake->StatusText();
    ASSERT_TRUE(bake->Status().published) << bake->StatusText();
    EXPECT_TRUE(capturedGi);
    EXPECT_EQ(bake->Status().worldClones, 1U);
    EXPECT_EQ(bake->Status().raySceneBuilds, 1U);
    EXPECT_EQ(bake->Status().maskAlphaUploads, 1U);
    EXPECT_TRUE(capturedReflection);
    EXPECT_TRUE(bakedLightmaps);
    for (const auto volume : volumes)
        EXPECT_FALSE(
            scene.world.TryGetComponent<scene::IrradianceVolume>(volume)->irradiance.IsNull());
    EXPECT_TRUE(std::ranges::any_of(probes, [&](const auto probe) {
        return !scene.world.TryGetComponent<scene::ReflectionProbe>(probe)->reflection.IsNull();
    }));
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
    EXPECT_FALSE(scene.scene.GetLightmaps()->artifactId.IsNull());
    const auto output =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_RAY_GI_SCALE_RESULT");
    ASSERT_TRUE(output.IsOk()) << FormatError(output.GetError());
    if (output.Unwrap()) {
        ASSERT_EQ(volumes.size(), 1U) << "Numerical pairing requires one fixed volume";
        const auto& ref =
            scene.world.TryGetComponent<scene::IrradianceVolume>(volumes.front())->irradiance;
        const auto artifact = scene.assets.GetPath(ref.assetId);
        ASSERT_TRUE(artifact.IsOk()) << FormatError(artifact.GetError());
        const auto irradianceBytes = scene.vfs.ReadBinary(artifact.Unwrap());
        ASSERT_TRUE(irradianceBytes.IsOk()) << FormatError(irradianceBytes.GetError());
        const auto checked = resource::Traits<resource::IrradianceVolumeResource>::LoadFromBytes(
            irradianceBytes.Unwrap());
        ASSERT_TRUE(checked.IsOk()) << FormatError(checked.GetError());
        const auto saved = io::WriteBinaryFileAtomic(std::filesystem::path{*output.Unwrap()},
                                                     irradianceBytes.Unwrap());
        ASSERT_TRUE(saved.IsOk()) << FormatError(saved.GetError());
    }
    const auto evidence = CaptureBakedViews(views, true, {});
    ASSERT_TRUE(evidence.IsOk()) << FormatError(evidence.GetError());
    std::printf("[Sponza Rebuild All] irradiance volumes=%zu; reflection probes=%zu; "
                "lightmap receivers=%zu\n",
                volumes.size(), probes.size(), scene.scene.GetLightmaps()->surfaces.size());
}

} // namespace duct::tests::rendering::forward_fixture
