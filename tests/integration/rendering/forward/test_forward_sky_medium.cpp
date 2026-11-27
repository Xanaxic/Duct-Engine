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

TEST_F(ForwardGtao, DirectionalShaftsPublishSceneEnergyBeforeLaterPasses) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, true, {}, 0x3800, true, {0.04F, 0.04F, 0.04F}).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    std::puts("[Light shafts] GPU fixture prepared");
    std::fflush(stdout);
    HideSeedMesh();
    constexpr render::Extent2D extent{321, 181};
    const auto camera = Camera(true, extent, {0, 0, 5});
    auto view = View(camera, extent);
    view.outputId = {"shafts.fixture"};
    view.indirectLightingView = render::IndirectLightingView::Normal;
    auto& environment = Environment();
    environment.skyMode = scene::SkyMode::Physical;
    environment.environment = {};
    environment.skyAerialPerspective = false;
    environment.aoEnabled = false;
    environment.bloomEnabled = false;
    scene::DirectionalLight* sun = nullptr;
    ecs::EntityHandle sunEntity;
    scene_->world.ForEachEntityWith<scene::DirectionalLight>([&](auto entity, auto& light) {
        sun = &light;
        sunEntity = entity;
        light.castsShadow = false;
        light.intensity = 3.F;
        EXPECT_TRUE(scene_->scene
                        .SetTransform(entity, {.rotation = math::TryFromToRotation(
                                                               {0, 0, -1},
                                                               math::Normalize(float3{0, .23F, -1}))
                                                               .Unwrap()})
                        .IsOk());
    });
    ASSERT_NE(sun, nullptr);
    const auto read = [&](const render_runtime::ViewRequest& settings, std::string_view texture,
                          unsigned count, bool medium = false) {
        return Read({settings}, false, texture, 0, {}, {}, [&](const auto& graph) {
            const auto& passes = graph.GetDeclarations();
            const auto order = [&](std::string_view prefix) {
                return std::ranges::find_if(
                    passes, [&](const auto& pass) { return pass.name.starts_with(prefix); });
            };
            const auto passCount = std::ranges::count_if(
                passes, [](const auto& pass) { return pass.name.starts_with("light_shaft_"); });
            EXPECT_EQ(passCount, count);
            const auto resources =
                std::ranges::count_if(graph.GetResourceDeclarations(), [](const auto& resource) {
                    return resource.name.starts_with("LightShaft");
                });
            EXPECT_EQ(resources, count);
            if (count != 0) {
                const auto mask = order("light_shaft_mask/");
                const auto fine = order("light_shaft_radial_fine/");
                const auto coarse = order("light_shaft_radial_coarse/");
                const auto composite = order("light_shaft_composite/");
                EXPECT_LT(order("scene_color/"), mask);
                if (medium) {
                    ASSERT_NE(order("atmosphere_composite/"), passes.end());
                    EXPECT_LT(order("atmosphere_composite/"), mask);
                }
                EXPECT_LT(mask, fine);
                EXPECT_LT(fine, coarse);
                EXPECT_LT(coarse, composite);
                if (const auto blend = order("scene_transparent/"); blend != passes.end())
                    EXPECT_LT(composite, blend);
                if (const auto taa = order("taa_resolve/"); taa != passes.end())
                    EXPECT_LT(composite, taa);
            }
        });
    };
    const auto compare = [&](const auto& before, const auto& after) {
        ASSERT_EQ(before.size(), after.size());
        if (before == after)
            return;
        // Count byte differences rather than dumping two large images on failure.
        EXPECT_EQ(std::inner_product(before.begin(), before.end(), after.begin(), 0U, std::plus{},
                                     std::not_equal_to{}),
                  0U);
    };
    const auto skyOff = read(view, "SceneColor", 0);
    ASSERT_TRUE(skyOff.IsOk()) << FormatError(skyOff.GetError());
    std::puts("[Light shafts] sky baseline recorded");
    std::fflush(stdout);
    sun->lightShaftIntensity = 1.F;
    const auto skyOn = read(view, "LightShaftColor", 4);
    ASSERT_TRUE(skyOn.IsOk()) << FormatError(skyOn.GetError());
    compare(skyOff.Unwrap().viewport.pixels, skyOn.Unwrap().viewport.pixels);
    const auto skyFine = read(view, "LightShaftRadialFine", 4);
    ASSERT_TRUE(skyFine.IsOk()) << FormatError(skyFine.GetError());
    EXPECT_GT(skyFine.Unwrap().pixels[20 * 161 + 80].green, 0.02F);
    std::puts("[Light shafts] sky-only identity checked");
    std::fflush(stdout);

    const auto wall = Surface({0x2b50, 1}, "/shafts/wall.mesh", MakeQuadMesh(-10, 10, -10, 10));
    sun->lightShaftIntensity = 0.F;
    const auto closedOff = read(view, "SceneColor", 0);
    ASSERT_TRUE(closedOff.IsOk()) << FormatError(closedOff.GetError());
    sun->lightShaftIntensity = 1.F;
    const auto closedOn = read(view, "LightShaftColor", 4);
    ASSERT_TRUE(closedOn.IsOk()) << FormatError(closedOn.GetError());
    compare(closedOff.Unwrap().viewport.pixels, closedOn.Unwrap().viewport.pixels);
    constexpr AssetId emissive{0x2b54, 1};
    ASSERT_TRUE(scene_->resources
                    .RegisterLoaded("/shafts/emissive.mat",
                                    MaterialResource({0, 0, 0, 1}, 0, 1, 1, {.2F, 4.F, .1F}, {}))
                    .IsOk());
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(emissive, "/shafts/emissive.mat",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    scene_->world.TryGetComponent<scene::MeshRenderer>(wall)->materials = {{emissive}};
    const auto emissiveOn = read(view, "LightShaftColor", 4);
    ASSERT_TRUE(emissiveOn.IsOk()) << FormatError(emissiveOn.GetError());
    sun->lightShaftIntensity = 0.F;
    const auto emissiveOff = read(view, "SceneColor", 0);
    ASSERT_TRUE(emissiveOff.IsOk()) << FormatError(emissiveOff.GetError());
    compare(emissiveOff.Unwrap().viewport.pixels, emissiveOn.Unwrap().viewport.pixels);
    std::puts("[Light shafts] closed scene and emissive identity checked");
    std::fflush(stdout);
    ASSERT_TRUE(scene_->scene.DestroyEntity(wall).IsOk());

    Surface({0x2b50, 2}, "/shafts/receiver.mesh", MakeQuadMesh(-10, 10, -10, .18F));
    for (unsigned i = 0; i < 4; ++i) {
        const float x = -2.4F + 1.5F * float(i);
        Surface({0x2b51, i + 1}, ("/shafts/frame" + std::to_string(i) + ".mesh").c_str(),
                MakeQuadMesh(x, x + .52F, 0, 5));
    }
    sun->lightShaftIntensity = 1.F;
    const auto mask = read(view, "LightShaftMask", 4);
    ASSERT_TRUE(mask.IsOk()) << FormatError(mask.GetError());
    EXPECT_EQ(mask.Unwrap().pixels.size(), 161 * 91U);
    const auto radial = read(view, "LightShaftRadial", 4);
    ASSERT_TRUE(radial.IsOk()) << FormatError(radial.GetError());
    const auto fine = read(view, "LightShaftRadialFine", 4);
    ASSERT_TRUE(fine.IsOk()) << FormatError(fine.GetError());
    // Evaluate each dispatch against its actual quantized input texture. The
    // multiplicative 144-tap expansion is checked separately in the CPU unit test.
    constexpr int halfWidth = 161, halfHeight = 91;
    const auto toward = math::Normalize(float3{0, .23F, -1});
    const auto clip = camera.viewProjectionMatrix * float4{toward.x, toward.y, toward.z, 0};
    const float sx = .5F * (clip.x / clip.w + 1.F), sy = .5F * (clip.y / clip.w + 1.F);
    const auto compareRadial = [&](const Capture& input, const Capture& output, bool coarse) {
        const auto donor = [&](double u, double v) {
            if (u < 0 || u >= 1 || v < 0 || v >= 1)
                return 0.0;
            const double x = u * halfWidth - .5, y = v * halfHeight - .5;
            const auto x0 = static_cast<int>(std::floor(x));
            const auto y0 = static_cast<int>(std::floor(y));
            const auto texel = [&](int i, int j) {
                return i >= 0 && i < halfWidth && j >= 0 && j < halfHeight
                           ? double{input.pixels[j * halfWidth + i].green}
                           : 0.0;
            };
            return std::lerp(std::lerp(texel(x0, y0), texel(x0 + 1, y0), x - x0),
                             std::lerp(texel(x0, y0 + 1), texel(x0 + 1, y0 + 1), x - x0), y - y0);
        };
        const double stride = coarse ? 12.0 : 1.0;
        const double decay = std::pow(.05, stride / 144.0);
        const double norm = (1.0 - decay) / (1.0 - std::pow(decay, 12));
        float maxError = 0.F;
        unsigned nonzero = 0;
        for (int y = 0; y < halfHeight; y += 3) {
            for (int x = 0; x < halfWidth; x += 3) {
                double expected = 0.0;
                for (int i = 0; i < 12; ++i) {
                    const double a = std::pow(.5, (stride * i + (coarse ? 0.0 : .5)) / 144.0);
                    expected += norm * std::pow(decay, i) * a * a *
                                donor(sx + a * ((x + .5) / halfWidth - sx),
                                      sy + a * ((y + .5) / halfHeight - sy));
                }
                const auto actual = output.pixels[y * halfWidth + x].green;
                maxError = (std::max)(maxError, static_cast<float>(std::abs(actual - expected)));
                nonzero += expected > .02 ? 1U : 0U;
                EXPECT_NEAR(actual, expected, .002 + .001 * expected)
                    << coarse << ':' << x << ',' << y;
            }
        }
        EXPECT_GT(nonzero, 0U);
        std::printf("[Light shafts] %s radial max error=%g\n", coarse ? "coarse" : "fine",
                    maxError);
    };
    compareRadial(mask.Unwrap(), fine.Unwrap(), false);
    compareRadial(fine.Unwrap(), radial.Unwrap(), true);
    const auto withShafts = read(view, "LightShaftColor", 4);
    ASSERT_TRUE(withShafts.IsOk()) << FormatError(withShafts.GetError());
    const auto repeated = read(view, "LightShaftColor", 4);
    ASSERT_TRUE(repeated.IsOk()) << FormatError(repeated.GetError());
    compare(withShafts.Unwrap().viewport.pixels, repeated.Unwrap().viewport.pixels);
    sun->lightShaftIntensity = 0.F;
    const auto withoutShafts = read(view, "SceneColor", 0);
    ASSERT_TRUE(withoutShafts.IsOk()) << FormatError(withoutShafts.GetError());
    float gain = 0.F, loss = 0.F;
    for (std::size_t i = 0; i < withShafts.Unwrap().pixels.size(); ++i) {
        const float delta =
            withShafts.Unwrap().pixels[i].green - withoutShafts.Unwrap().pixels[i].green;
        gain = (std::max)(gain, delta);
        loss = (std::min)(loss, delta);
    }
    EXPECT_GT(gain, 0.005F);
    EXPECT_LT(loss, -0.005F);
    WriteTemporalEvidence("window_off.rgba8", withoutShafts.Unwrap().viewport.pixels);
    WriteTemporalEvidence("window_on.rgba8", withShafts.Unwrap().viewport.pixels);
    constexpr AssetId glassMaterial{0x2b54, 2};
    RegisterMaterial(scene_->resources, scene_->assets, glassMaterial, "/shafts/glass.mat",
                     {0, 0, 0, .60F}, MaterialAlphaMode::Blend, true);
    const auto glass = Surface({0x2b50, 3}, "/shafts/glass.mesh", MakeQuadMesh(-10, 10, -10, 10),
                               {.position = {0, 0, 2}});
    scene_->world.TryGetComponent<scene::MeshRenderer>(glass)->materials = {{glassMaterial}};
    const auto glassOff = read(view, "SceneColor", 0);
    ASSERT_TRUE(glassOff.IsOk()) << FormatError(glassOff.GetError());
    sun->lightShaftIntensity = 1.F;
    const auto glassOn = read(view, "LightShaftColor", 4);
    ASSERT_TRUE(glassOn.IsOk()) << FormatError(glassOn.GetError());
    float glassGain = 0.F;
    for (std::size_t i = 0; i < glassOn.Unwrap().pixels.size(); ++i)
        glassGain = (std::max)(glassGain, glassOn.Unwrap().pixels[i].green -
                                              glassOff.Unwrap().pixels[i].green);
    EXPECT_NEAR(glassGain, .4F * gain, .002F);
    std::printf("[Light shafts] window gain=%g loss=%g glass gain=%g\n", gain, loss, glassGain);
    std::fflush(stdout);
    ASSERT_TRUE(scene_->scene.DestroyEntity(glass).IsOk());

    environment.fogEnabled = true;
    environment.fogDensity = .02F;
    sun->lightShaftIntensity = 1.F;
    const auto analytic = read(view, "LightShaftColor", 4, true);
    ASSERT_TRUE(analytic.IsOk()) << FormatError(analytic.GetError());
    environment.fogVolumetric = true;
    environment.bloomEnabled = true;
    const auto froxel = read(view, "LightShaftColor", 4, true);
    ASSERT_TRUE(froxel.IsOk()) << FormatError(froxel.GetError());
    sun->lightShaftIntensity = 0.F;
    const auto froxelOff = read(view, "AtmosphereColor", 0, true);
    ASSERT_TRUE(froxelOff.IsOk()) << FormatError(froxelOff.GetError());
    const auto luminance = [](const auto& pixels) {
        double sum = 0;
        for (const auto& pixel : pixels) {
            const auto rgb = pixel.Color();
            sum += .2126 * rgb[0] + .7152 * rgb[1] + .0722 * rgb[2];
        }
        return sum;
    };
    const auto baselineEnergy = luminance(froxelOff.Unwrap().pixels);
    const auto shaftEnergy = luminance(froxel.Unwrap().pixels);
    EXPECT_LE(shaftEnergy, 1.01 * baselineEnergy);
    const auto peak = [](const auto& pixels) {
        float value = 0.F;
        for (const auto& pixel : pixels) {
            const auto rgb = pixel.Color();
            value = (std::max)(value, .2126F * rgb[0] + .7152F * rgb[1] + .0722F * rgb[2]);
        }
        return value;
    };
    EXPECT_LE(peak(froxel.Unwrap().pixels), peak(froxelOff.Unwrap().pixels));
    std::printf("[Light shafts] scene-linear energy delta=%g%% peak=%g -> %g\n",
                (shaftEnergy / baselineEnergy - 1.0) * 100.0, peak(froxelOff.Unwrap().pixels),
                peak(froxel.Unwrap().pixels));
    std::fflush(stdout);
    environment.fogEnabled = false;
    environment.bloomEnabled = false;
    // Isolate shaft-induced changes from the ordinary temporal resolve of the window frame.
    // Each timeline gets a fresh output, so both members of a pair begin at the same TAA phase.
    std::array<int, 2> trackedShift{};
    for (const bool taa : {false, true}) {
        scene_->runtime->SetTemporalAntiAliasing(
            {.antiAliasing = taa ? config::AntiAliasingMode::TAA : config::AntiAliasingMode::Off,
             .taaSharpness = .3F});
        std::array<std::array<ViewportReadback, 2>, 2> frames;
        for (const bool enabled : {false, true}) {
            sun->lightShaftIntensity = enabled ? 1.F : 0.F;
            auto moving = view;
            moving.outputId.value += std::to_string(taa) + std::to_string(enabled);
            for (int i = 0; i <= 8; ++i) {
                const auto turned = Camera(true, extent, {0, 0, 5}, {.026F * i, 0, 0});
                moving.camera = render_runtime::ViewExternalCamera{turned};
                auto image = read(moving, "", enabled ? 4 : 0);
                ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
                if (i == 0 || i == 8)
                    frames[enabled][i / 8] = std::move(image).Unwrap().viewport;
            }
        }
        std::array<std::array<int, extent.width>, 2> profile{};
        for (std::size_t endpoint = 0; endpoint < profile.size(); ++endpoint) {
            for (unsigned x = 0; x < extent.width; ++x) {
                for (unsigned y = 22; y <= 65; ++y) {
                    const int pixelGain = int(ReadPixel(frames[1][endpoint], x, y).g) -
                                          int(ReadPixel(frames[0][endpoint], x, y).g);
                    profile[endpoint][x] += (std::max)(0, pixelGain);
                }
            }
        }
        std::int64_t best = 0;
        for (int delta = -20; delta <= 20; ++delta) {
            std::int64_t correlation = 0;
            for (int x = 24; x < static_cast<int>(extent.width) - 24; ++x)
                correlation += std::int64_t{profile[0][x]} * profile[1][x + delta];
            if (correlation > best) {
                best = correlation;
                trackedShift[taa] = delta;
            }
        }
        EXPECT_GT(best, 0) << "TAA " << taa;
    }
    EXPECT_NE(trackedShift[0], 0);
    EXPECT_GT(trackedShift[0] * trackedShift[1], 0);
    EXPECT_NEAR(trackedShift[1], trackedShift[0], 3);
    std::printf("[Light shafts] window pan tracked shift: TAA off=%d px, on=%d px\n",
                trackedShift[0], trackedShift[1]);
    std::fflush(stdout);
    sun->lightShaftIntensity = 1.F;
    scene_->runtime->SetTemporalAntiAliasing({});
    for (const auto mode :
         {render::IndirectLightingView::AOOnly, render::IndirectLightingView::IndirectOnly,
          render::IndirectLightingView::IndirectOff}) {
        auto excluded = view;
        excluded.indirectLightingView = mode;
        const auto result = read(excluded, "", 0);
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    }
    for (int i = 0; i < 3; ++i) {
        auto excluded = view;
        if (i == 0)
            excluded.enableDepthNormalPrepass = false;
        if (i == 1)
            excluded.captureReflectionRadiance = true;
        if (i == 2)
            excluded.camera = render_runtime::ViewExternalCamera{Camera(false, extent)};
        const auto result = read(excluded, "", 0);
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    }
    ASSERT_TRUE(scene_->world.RemoveComponent<scene::DirectionalLight>(sunEntity).IsOk());
    const auto fallback = read(view, "", 0);
    ASSERT_TRUE(fallback.IsOk()) << FormatError(fallback.GetError());
}

class ForwardPhysicalSky : public ForwardTaa {
  protected:
    auto SetupSky() -> duct::Result<void> {
        using namespace duct;
        DUCT_TRY(Prepare(255, false, {}, 0, true));
        DUCT_TRY(SetupReadback());
        HideSeedMesh();
        ecs::EntityHandle seedLight;
        scene_->world.ForEachEntityWith<const scene::DirectionalLight>(
            [&](auto entity, const auto&) { seedLight = entity; });
        DUCT_TRY(scene_->world.RemoveComponent<scene::DirectionalLight>(seedLight));
        auto& sky = Environment();
        sky.skyMode = scene::SkyMode::Physical;
        sky.environment = {};
        sky.aoEnabled = false;
        sky.skyAerialPerspective = false; // Isolate the disk, sky and IBL behavior.
        sky.bloomEnabled = false;
        return Result<void>::Ok();
    }

    auto Direction(float degrees) const -> float3 {
        const auto rad = degrees * duct::math::kPi / 180.0F;
        return {0, std::sin(rad), -std::cos(rad)};
    }

    auto Aim(float degrees, duct::render::Extent2D extent, float height = 2.F)
        -> duct::scene::CameraView {
        const float3 pos{0.F, height, 3.F};
        return Camera(true, extent, pos, pos + Direction(degrees),
                      degrees == 90.F ? float3{0, 0, 1} : float3{0, 1, 0});
    }
};

TEST_F(ForwardPhysicalSky, FiniteSkyAtDayTwilightAndAboveTheAtmosphere) {
    using namespace duct;
    const auto prepared = SetupSky();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    constexpr render::Extent2D extent{65, 65};
    auto& sky = Environment();
    sky.skyShowSunDisk = false;
    const auto capture = [&](float aim, float height = 2.F) {
        return Read({LitView(Aim(aim, extent, height), extent)}, false, "SceneColor");
    };
    const auto finite = [&](const auto& img) {
        for (const auto& pixel : img.pixels)
            for (float value : pixel.Color())
                if (!std::isfinite(value) || value < 0.0F) {
                    ADD_FAILURE() << "Invalid scene-linear sky channel " << value;
                    return;
                }
    };
    const auto fallback = capture(90.F, -10.F);
    ASSERT_TRUE(fallback.IsOk()) << FormatError(fallback.GetError());
    finite(fallback.Unwrap());
    auto fallbackZenith = fallback.Unwrap().pixels[32 * 65 + 32].Color();
    EXPECT_GT(fallbackZenith[2], fallbackZenith[0]);
    EXPECT_GT(fallbackZenith[2], .01F);
    const auto above = capture(90.F, 110000.F);
    ASSERT_TRUE(above.IsOk()) << FormatError(above.GetError());
    finite(above.Unwrap());
    EXPECT_EQ(above.Unwrap().pixels[32 * 65 + 32].Color(), (std::array<float, 3>{}));
    const auto entity = scene_->scene.CreateEntity().Unwrap();
    auto& light = scene_->world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    light.castsShadow = false;
    auto artifacts = tests::rendering::GpuFailureEvidence::Create("physical-sky-elevations");
    ASSERT_TRUE(artifacts.IsOk());
    ASSERT_TRUE(artifacts.Unwrap().MarkCaptureStarted().IsOk());
    for (const auto degrees : {60.F, 10.F, 0.F, -3.F, -12.F}) {
        SCOPED_TRACE(degrees);
        ASSERT_TRUE(
            scene_->scene
                .SetTransform(
                    entity,
                    {.rotation = math::TryFromToRotation({0, 0, -1}, Direction(degrees)).Unwrap()})
                .IsOk());
        const auto frame = capture(20);
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        finite(frame.Unwrap());
        const auto& preview = frame.Unwrap().viewport;
        ASSERT_TRUE(artifacts.Unwrap()
                        .WriteRgba8Ppm("sky-" + std::to_string(static_cast<int>(degrees)) + ".ppm",
                                       preview.width, preview.height, preview.pixels)
                        .IsOk());
        const auto rgb = frame.Unwrap().pixels[32 * 65 + 32].Color();
        std::printf("[Physical Sky] elevation=%g scene-linear RGB=%g %g %g\n", degrees, rgb[0],
                    rgb[1], rgb[2]);
        if (degrees == -12.F)
            EXPECT_LT((std::ranges::max)(rgb), .01F);
    }
    sky.skyHaze = 0.F;
    sky.skyOzone = 0.F;
    const auto clean = capture(20);
    ASSERT_TRUE(clean.IsOk()) << FormatError(clean.GetError());
    finite(clean.Unwrap());
    ASSERT_TRUE(artifacts.Unwrap().MarkEvidenceReady().IsOk());
    ASSERT_TRUE(artifacts.Unwrap().MarkCompleted().IsOk());
}

TEST_F(ForwardPhysicalSky, DiskToggleAndTwoViewSteadyStateDoNotRegenerateIbl) {
    using namespace duct;
    const auto prepared = SetupSky();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    constexpr render::Extent2D extent{129, 129};
    constexpr std::size_t center = 64 * 129 + 64;
    const auto eye = float3{0, 2, 3};
    const auto direction = float3{.5F, .866025404F, 0.F};
    auto main = LitView(Camera(true, extent, eye, eye + direction), extent);
    auto second = LitView(Aim(20, extent, 1200), extent);
    second.outputId.value = "sky.second";
    const auto draw = [&](bool dirty, std::vector<render_runtime::ViewRequest> views) {
        return Read(std::move(views), false, "SceneColor", 0, 0, false, [&](const auto& graph) {
            const auto passes = std::ranges::count_if(graph.GetDeclarations(), [](const auto& p) {
                return p.name.starts_with("physical_sky/");
            });
            EXPECT_EQ(passes, dirty ? 8 : 0);
        });
    };
    const auto visible = draw(true, {main, second});
    ASSERT_TRUE(visible.IsOk()) << FormatError(visible.GetError());
    const auto disk = visible.Unwrap().pixels[center].Color()[0];
    EXPECT_TRUE(std::isfinite(disk));
    EXPECT_GT(disk, 1000.F);
    EXPECT_LE(disk, 65024.F);
    const auto live = TaaResources("physical_sky_");
    Environment().skyShowSunDisk = false;
    const auto hidden = draw(false, {main, second});
    ASSERT_TRUE(hidden.IsOk()) << FormatError(hidden.GetError());
    EXPECT_LT(hidden.Unwrap().pixels[center].Color()[0], 10.F);
    EXPECT_EQ(live, TaaResources("physical_sky_"));
    const auto one = draw(false, {main});
    ASSERT_TRUE(one.IsOk()) << FormatError(one.GetError());
    EXPECT_LT(TaaResources("physical_sky_").size(), live.size());

    constexpr render::Extent2D resizedExtent{131, 97};
    main.extent = resizedExtent;
    main.camera =
        render_runtime::ViewExternalCamera{Camera(true, resizedExtent, eye, eye + direction)};
    const auto resized = draw(false, {main});
    ASSERT_TRUE(resized.IsOk()) << FormatError(resized.GetError());
    const auto index = (resizedExtent.height / 2) * resizedExtent.width + resizedExtent.width / 2;
    const auto rotatedSky = resized.Unwrap().pixels[index].Color();
    EXPECT_GT(rotatedSky[2], .01F);
    auto& settings = Environment();
    settings.skyMode = scene::SkyMode::Hdri;
    settings.environment.assetId = scene_renderer::kDefaultEnvironmentAssetId;
    const auto hdri = draw(false, {main});
    ASSERT_TRUE(hdri.IsOk()) << FormatError(hdri.GetError());
    EXPECT_EQ(hdri.Unwrap().pixels[index].Color(), (std::array<float, 3>{}));
    settings.skyMode = scene::SkyMode::Physical;
    settings.environment = {};
    const auto back = draw(false, {main});
    ASSERT_TRUE(back.IsOk()) << FormatError(back.GetError());
    EXPECT_EQ(back.Unwrap().pixels[index].Color(), rotatedSky);
}

TEST_F(ForwardPhysicalSky, SkyIntensityScalesIblButNotDirectSun) {
    using namespace duct;
    const auto prepared = SetupSky();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    scene_->world.ForEachEntityWith<scene::MeshRenderer>(
        [](auto, auto& seed) { seed.visible = true; });
    const auto entity = scene_->scene.CreateEntity().Unwrap();
    auto& light = scene_->world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    light.castsShadow = false;
    const auto aimSun = [&](float elevation) {
        const auto rad = elevation * math::kPi / 180.F;
        return scene_->scene.SetTransform(
            entity,
            {.rotation =
                 math::TryFromToRotation({0, 0, -1}, {0, std::sin(rad), std::cos(rad)}).Unwrap()});
    };
    ASSERT_TRUE(aimSun(60).IsOk());
    constexpr render::Extent2D extent{65, 65};
    auto view = LitView(Camera(true, extent), extent);
    const auto measure = [&](render::IndirectLightingView indirect) -> float {
        view.indirectLightingView = indirect;
        const auto frame = Read({view}, false, "SceneColor");
        EXPECT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        return frame.IsOk() ? frame.Unwrap().pixels[32 * 65 + 32].Color()[0] : 0;
    };
    const auto direct = measure(render::IndirectLightingView::IndirectOff);
    const auto indirect = measure(render::IndirectLightingView::IndirectOnly);
    ASSERT_GT(direct, .01F);
    ASSERT_GT(indirect, .001F);
    Environment().skyIntensity = 2;
    EXPECT_NEAR(measure(render::IndirectLightingView::IndirectOff), direct, .001F);
    EXPECT_NEAR(measure(render::IndirectLightingView::IndirectOnly), 2 * indirect, .002F);
    light.intensity *= 2;
    EXPECT_NEAR(measure(render::IndirectLightingView::IndirectOff), 2 * direct, .002F);
    EXPECT_NEAR(measure(render::IndirectLightingView::IndirectOnly), 4 * indirect, .004F);
    ASSERT_TRUE(aimSun(-3).IsOk());
    EXPECT_LE(measure(render::IndirectLightingView::IndirectOff), .001F);
}

class ForwardCameraMedium : public ForwardTaa {
  protected:
    static constexpr duct::render::Extent2D kMediumExtent{65, 65};
    static constexpr std::size_t kCenter = 32 * 65 + 32;

    auto PrepareMedium(float3 emissive = {}, std::uint16_t irradiance = 0) -> duct::Result<void> {
        DUCT_TRY(Prepare(255, false, emissive, irradiance, true));
        DUCT_TRY(SetupReadback());
        auto& environment = Environment();
        environment.aoEnabled = false;
        environment.bloomEnabled = false;
        environment.skyAerialPerspective = false;
        environment.fogColor = {1.F, .6F, .2F};
        return duct::Result<void>::Ok();
    }

    auto LookAtWall(bool perspective, float nearDistance = 100.1F, float farPlane = 150.F,
                    float height = 0.F) -> duct::scene::CameraView {
        auto camera = Camera(perspective, kMediumExtent, {0, height, nearDistance}, {0, height, 0});
        camera.projectionMatrix =
            perspective ? float4x4::TryPerspective(.78539816F, 1.F, .1F, farPlane).Unwrap()
                        : float4x4::Ortho(-1.2F, 1.2F, -1.2F, 1.2F, .1F, farPlane);
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        return camera;
    }
};

TEST_F(ForwardCameraMedium, HdriFogMatchesAnalyticOpacityAndDisabledPathIsExact) {
    using namespace duct;
    const auto prepared = PrepareMedium();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    auto view = LitView(LookAtWall(false), kMediumExtent);
    const auto observe = [&](bool fog) {
        return [fog](const frame_graph::Builder& graph) {
            const auto find = [&](std::string_view prefix) {
                return std::ranges::count_if(graph.GetDeclarations(), [&](const auto& pass) {
                    return pass.name.starts_with(prefix);
                });
            };
            EXPECT_EQ(find("atmosphere_composite/"), fog ? 1 : 0);
            EXPECT_EQ(find("atmosphere_aerial/"), 0);
        };
    };
    const auto off = Read({view}, false, "SceneColor", 0, 0, false, observe(false));
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    EXPECT_EQ(off.Unwrap().pixels[kCenter].Color(), (std::array<float, 3>{}));
    EXPECT_TRUE(TaaResources("camera_medium_").empty());
    Environment().fogEnabled = true;
    const auto on = Read({view}, false, "AtmosphereColor", 0, 0, false, observe(true));
    ASSERT_TRUE(on.IsOk()) << FormatError(on.GetError());
    const auto rgb = on.Unwrap().pixels[kCenter].Color();
    EXPECT_NEAR(rgb[0], .39346934F, .0005F);
    EXPECT_NEAR(rgb[1], .6F * .39346934F, .0005F);
    EXPECT_NEAR(rgb[2], .2F * .39346934F, .0005F);
    // Top-left ray starts above the reference plane; the center ray starts at y = 0.
    const float topHeight = 1.2F * (1.F - 1.F / 65.F);
    const float skyTau = .005F * 149.9F * std::exp(-.01F * topHeight);
    EXPECT_NEAR(on.Unwrap().pixels[0].Color()[0], 1.F - std::exp(-skyTau), .001F);
    Environment().fogEnabled = false;
    const auto disabled = Read({view}, false, "SceneColor", 0, 0, false, observe(false));
    ASSERT_TRUE(disabled.IsOk()) << FormatError(disabled.GetError());
    EXPECT_EQ(disabled.Unwrap().viewport.pixels, off.Unwrap().viewport.pixels);
}

TEST_F(ForwardCameraMedium, BlendedSurfacesFogAtTheirOwnDepthWithoutChangingAlpha) {
    using namespace duct;
    const auto prepared = PrepareMedium();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    const AssetId meshId{0xca31, 1}, glassId{0xca31, 2}, leavesId{0xca31, 3};
    const AssetId maskTexture{0xca31, 4}, clearGlass{0xca31, 5}, solidGlass{0xca31, 6};
    RegisterMesh(scene_->resources, scene_->assets, meshId, "/fog/quad.mesh",
                 MakeQuadMesh(-.65F, .65F, -.65F, .65F));
    RegisterMaterial(scene_->resources, scene_->assets, glassId, "/fog/glass.mat", {0, 0, 0, .5F},
                     MaterialAlphaMode::Blend);
    RegisterMaterial(scene_->resources, scene_->assets, clearGlass, "/fog/clear.mat", {0, 0, 0, 0},
                     MaterialAlphaMode::Blend);
    RegisterMaterial(scene_->resources, scene_->assets, solidGlass, "/fog/solid.mat", {0, 0, 0, 1},
                     MaterialAlphaMode::Blend);
    using B = std::byte;
    ASSERT_TRUE(
        scene_->resources
            .RegisterLoaded("/fog/leaf-alpha.texture",
                            resource::TextureResource(
                                2, 1, resource::TextureFormat::R8G8B8A8_UNorm,
                                {B{255}, B{255}, B{255}, B{0}, B{255}, B{255}, B{255}, B{255}}, 1))
            .IsOk());
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(maskTexture, "/fog/leaf-alpha.texture",
                                   resource::Traits<resource::TextureResource>::GetTypeHash())
                    .IsOk());
    resource::MaterialTextureSlots leafTextures;
    leafTextures.baseColorMap.texture.assetId = maskTexture;
    leafTextures.baseColorMap.sampling.sampler.minFilter = resource::TextureMinFilter::Nearest;
    leafTextures.baseColorMap.sampling.sampler.magFilter = resource::TextureFilter::Nearest;
    ASSERT_TRUE(scene_->resources
                    .RegisterLoaded("/fog/leaves.mat",
                                    MaterialResource({0, 0, 0, 1}, 0, 1, 1, {}, leafTextures,
                                                     MaterialAlphaMode::Mask, .5F))
                    .IsOk());
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(leavesId, "/fog/leaves.mat",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    const auto place = [&](AssetId mat, float depth) {
        const auto entity = scene_->scene.CreateEntity().Unwrap();
        EXPECT_TRUE(scene_->scene.SetTransform(entity, {.position = {0, 0, depth}}).IsOk());
        auto& mesh = scene_->world.AddComponent<scene::MeshRenderer>(entity).Unwrap().get();
        mesh.meshRef.assetId = meshId;
        mesh.materials = {{.assetId = mat}};
        return entity;
    };
    const auto front = place(glassId, 75.F);
    place(glassId, 40.F);
    place(leavesId, 60.F);
    Environment().fogEnabled = true;
    Environment().fogHeightFalloff = 0;
    const auto camera = LookAtWall(false);
    const auto draw = [&] {
        return Read({LitView(camera, kMediumExtent)}, false, "AtmosphereColor");
    };
    const auto result = draw();
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto opacity = [](float d) { return 1.F - std::exp(-.005F * d); };
    constexpr auto throughHole = 32 * 65 + 29;
    constexpr auto throughLeaf = 32 * 65 + 36;
    const auto behind = .5F * opacity(60) + .5F * opacity(100);
    EXPECT_NEAR(result.Unwrap().pixels[throughHole].Color()[0], .5F * (opacity(25) + behind),
                .0015F);
    EXPECT_NEAR(result.Unwrap().pixels[throughLeaf].Color()[0], .5F * (opacity(25) + opacity(40)),
                .0015F);
    auto& material = scene_->world.TryGetComponent<scene::MeshRenderer>(front)->materials[0];
    material = {.assetId = clearGlass};
    const auto clear = draw();
    ASSERT_TRUE(clear.IsOk()) << FormatError(clear.GetError());
    EXPECT_NEAR(clear.Unwrap().pixels[throughHole].Color()[0], behind, .0015F);
    material = {.assetId = solidGlass};
    const auto solid = draw();
    ASSERT_TRUE(solid.IsOk()) << FormatError(solid.GetError());
    EXPECT_NEAR(solid.Unwrap().pixels[throughHole].Color()[0], opacity(25), .0015F);

    auto evidence = tests::rendering::GpuFailureEvidence::Create("camera-medium-layers");
    ASSERT_TRUE(evidence.IsOk());
    ASSERT_TRUE(evidence.Unwrap().MarkCaptureStarted().IsOk());
    const auto& screenshot = result.Unwrap().viewport;
    ASSERT_TRUE(evidence.Unwrap()
                    .WriteRgba8Ppm("fog-glass-mask.ppm", screenshot.width, screenshot.height,
                                   screenshot.pixels)
                    .IsOk());
    ASSERT_TRUE(evidence.Unwrap().MarkEvidenceReady().IsOk());
    ASSERT_TRUE(evidence.Unwrap().MarkCompleted().IsOk());
}

TEST_F(ForwardCameraMedium, AerialExtinctionIsChromaticAndReusesAtlasWithoutCameraMotion) {
    using namespace duct;
    const auto prepared = PrepareMedium({.5F, .5F, .5F});
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    auto& environment = Environment();
    environment.skyMode = scene::SkyMode::Physical;
    environment.environment = {};
    environment.skyIntensity = 0; // Isolate chromatic transmittance from air light and IBL.
    environment.skyShowSunDisk = false;
    const auto view = LitView(LookAtWall(true, 1000.F, 2000.F), kMediumExtent);
    const auto off = Read({view}, false, "SceneColor");
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    environment.skyAerialPerspective = true;
    const auto draw = [&](bool dirty) {
        return Read(
            {view}, false, "AtmosphereColor", 0, 0, false, [&](const frame_graph::Builder& graph) {
                EXPECT_EQ(std::ranges::count_if(graph.GetDeclarations(),
                                                [](const auto& p) {
                                                    return p.name.starts_with("atmosphere_aerial/");
                                                }),
                          dirty ? 1 : 0);
            });
    };
    const auto on = draw(true);
    ASSERT_TRUE(on.IsOk()) << FormatError(on.GetError());
    const auto rgb = on.Unwrap().pixels[kCenter].Color();
    EXPECT_LT(rgb[0], off.Unwrap().pixels[kCenter].Color()[0]);
    EXPECT_GT(rgb[0], rgb[1]);
    EXPECT_GT(rgb[1], rgb[2]);
    EXPECT_GE(rgb[2], .45F);
    const auto still = draw(false);
    ASSERT_TRUE(still.IsOk()) << FormatError(still.GetError());
    EXPECT_EQ(on.Unwrap().pixels, still.Unwrap().pixels);
    environment.fogEnabled = true;
    environment.fogHeightFalloff = 0.F;
    environment.fogDensity = .00025F;
    const auto both = draw(false);
    ASSERT_TRUE(both.IsOk()) << FormatError(both.GetError());
    const float fog = 1.F - std::exp(-.25F);
    EXPECT_NEAR(both.Unwrap().pixels[kCenter].Color()[0], fog + (1.F - fog) * rgb[0], .001F);
    const auto noMediumPasses = [](const frame_graph::Builder& graph) {
        EXPECT_EQ(std::ranges::count_if(
                      graph.GetDeclarations(),
                      [](const auto& pass) { return pass.name.starts_with("atmosphere_"); }),
                  0);
    };
    auto debug = view;
    for (const auto mode :
         {render::IndirectLightingView::IndirectOff, render::IndirectLightingView::IndirectOnly,
          render::IndirectLightingView::AOOnly}) {
        SCOPED_TRACE(static_cast<unsigned>(mode));
        debug.indirectLightingView = mode;
        const auto bypass = Read({debug}, false, "SceneColor", 0, 0, false, noMediumPasses);
        ASSERT_TRUE(bypass.IsOk()) << FormatError(bypass.GetError());
        if (mode == render::IndirectLightingView::IndirectOff)
            EXPECT_EQ(bypass.Unwrap().pixels, off.Unwrap().pixels);
    }
    debug.shading = render_runtime::ViewWireframeShading{{1, 1, 1, 1}};
    const auto wire = Read({debug}, false, "SceneColor", 0, 0, false, noMediumPasses);
    ASSERT_TRUE(wire.IsOk()) << FormatError(wire.GetError());
    const auto back = draw(false);
    ASSERT_TRUE(back.IsOk()) << FormatError(back.GetError());
    EXPECT_EQ(back.Unwrap().pixels, both.Unwrap().pixels);
}

TEST_F(ForwardCameraMedium, OrthographicAtlasUsesPixelOriginsAndIgnoresTemporalJitter) {
    using namespace duct;
    const auto prepared = PrepareMedium({.5F, .5F, .5F});
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    HideSeedMesh();
    Surface({0xca32, 1}, "/aerial/wall.mesh", MakeQuadMesh(-1000, 1000, -200, 2400));
    auto& sky = Environment();
    sky.skyMode = scene::SkyMode::Physical;
    sky.environment = {};
    sky.skyIntensity = 0;
    sky.skyAerialPerspective = true;
    auto camera = Camera(false, kMediumExtent, {0, 1000, 1000}, {0, 1000, 0});
    camera.projectionMatrix = float4x4::Ortho(-300, 300, -960, 960, .1F, 2000.F);
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    auto view = LitView(camera, kMediumExtent);
    const auto draw = [&](std::vector<render_runtime::ViewRequest> views, int regenerations) {
        return Read(std::move(views), false, "AtmosphereColor", 0, 0, std::nullopt,
                    [&](const frame_graph::Builder& graph) {
                        EXPECT_EQ(std::ranges::count_if(graph.GetDeclarations(),
                                                        [](const auto& pass) {
                                                            return pass.name.starts_with(
                                                                "atmosphere_aerial/");
                                                        }),
                                  regenerations);
                    });
    };
    const auto first = draw({view}, 1);
    ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
    constexpr auto top = 7 * 65 + 21, bottom = 58 * 65 + 21;
    const auto upper = first.Unwrap().pixels[top].Color()[2];
    const auto lower = first.Unwrap().pixels[bottom].Color()[2];
    EXPECT_GT(upper, lower + .002F);

    scene_->runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA});
    auto subsoilCamera = LookAtWall(true, 1000.F, 20000.F, -15.F);
    auto second = LitView(subsoilCamera, kMediumExtent);
    second.outputId.value = "medium.second_view";
    const auto pair = draw({view, second}, 1);
    ASSERT_TRUE(pair.IsOk()) << FormatError(pair.GetError());
    EXPECT_NEAR(pair.Unwrap().pixels[top].Color()[2], upper, .001F);
    EXPECT_NEAR(pair.Unwrap().pixels[bottom].Color()[2], lower, .001F);
    ASSERT_TRUE(draw({view, second}, 0).IsOk());
    ASSERT_TRUE(draw({view, second}, 0).IsOk());
    const auto live = TaaResources("camera_medium_");
    ASSERT_TRUE(draw({view, second}, 0).IsOk());
    EXPECT_EQ(TaaResources("camera_medium_"), live);
    constexpr render::Extent2D resized{81, 81}; // Same projection and AP sampling grid.
    view.extent = resized;
    auto resizeAndRetire = draw({view}, 0);
    ASSERT_TRUE(resizeAndRetire.IsOk()) << FormatError(resizeAndRetire.GetError());
    EXPECT_LT(TaaResources("camera_medium_").size(), live.size());
}

TEST_F(ForwardCameraMedium, FroxelRadialExtinctionFallbackAndHistory) {
    using namespace duct;
    const auto prepared = PrepareMedium({.5F, .5F, .5F});
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    auto& environment = Environment();
    environment.fogEnabled = true;
    environment.fogVolumetric = true;
    environment.fogDensity = .01F;
    environment.fogColor = {};
    environment.fogHeightFalloff = 0.F;
    environment.fogSunInscattering = 0.F;
    const auto frame = [&](bool perspective, float distance, bool expectVolume,
                           bool expectHistory) {
        return Read({LitView(LookAtWall(perspective, distance), kMediumExtent)}, false,
                    "AtmosphereColor", 0, 0, false, [&](const frame_graph::Builder& graph) {
                        const auto count = [&](std::string_view prefix) {
                            return std::ranges::count_if(
                                graph.GetDeclarations(),
                                [&](const auto& pass) { return pass.name.starts_with(prefix); });
                        };
                        EXPECT_EQ(count("volumetric_fog_"), expectVolume ? 3 : 0);
                        EXPECT_EQ(std::ranges::count_if(graph.GetResourceDeclarations(),
                                                        [](const auto& r) {
                                                            return r.name == "Froxel history read";
                                                        }),
                                  expectHistory ? 1 : 0);
                    });
    };
    const auto on = frame(true, 64.F, true, false);
    ASSERT_TRUE(on.IsOk()) << FormatError(on.GetError());
    EXPECT_NEAR(on.Unwrap().pixels[kCenter].Color()[0], .5F * std::exp(-.64F), .001F);
    const auto steady = frame(true, 64.F, true, true);
    ASSERT_TRUE(steady.IsOk()) << FormatError(steady.GetError());
    const auto warmedImages = TaaResources("froxel");
    const auto warmedBindings = TaaResources("volumetric_fog_");
    EXPECT_EQ(warmedImages.size(), 4U);
    EXPECT_FALSE(warmedBindings.empty());
    const auto across = frame(true, 64.25F, true, true);
    ASSERT_TRUE(across.IsOk()) << FormatError(across.GetError());
    EXPECT_EQ(TaaResources("froxel"), warmedImages);
    EXPECT_EQ(TaaResources("volumetric_fog_"), warmedBindings);
    EXPECT_NEAR(across.Unwrap().pixels[kCenter].Color()[0], .5F * std::exp(-.6425F), .001F);

    const auto ortho = frame(false, 64.25F, false, false);
    ASSERT_TRUE(ortho.IsOk()) << FormatError(ortho.GetError());
    environment.fogVolumetric = false;
    const auto analytic = frame(false, 64.25F, false, false);
    ASSERT_TRUE(analytic.IsOk()) << FormatError(analytic.GetError());
    EXPECT_EQ(ortho.Unwrap().pixels, analytic.Unwrap().pixels);

    environment.fogVolumetric = true;
    environment.fogDensity = 0.F;
    const auto zero = frame(true, 64.F, true, false);
    ASSERT_TRUE(zero.IsOk()) << FormatError(zero.GetError());
    EXPECT_NEAR(zero.Unwrap().pixels[kCenter].Color()[0], .5F, .001F);
}

TEST_F(ForwardCameraMedium, FroxelReadsInitializedShadowFallbackAfterCameraTurnsAway) {
    using namespace duct;
    namespace fg = frame_graph;
    const auto prepared = PrepareMedium({.5F, .5F, .5F});
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    scene_->world.ForEachEntityWith<scene::DirectionalLight>(
        [](auto, auto& sun) { sun.castsShadow = true; });
    auto& fog = Environment();
    fog.fogEnabled = fog.fogVolumetric = true;
    fog.fogDensity = .02F;
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene_->scene.SetTransform(lamp, {.position = {.5F, 0, 2}}).IsOk());
    ASSERT_TRUE(scene_->world
                    .AddComponent<scene::PointLight>(
                        lamp, scene::PointLight{.intensity = 20, .range = 3, .castsShadow = true})
                    .IsOk());

    rhi::TextureHandle fallback;
    const auto draw = [&](float3 target, bool clear, bool readFallback) {
        return Read(
            {LitView(Camera(true, kMediumExtent, {0, 0, 10}, target), kMediumExtent)}, false,
            "AtmosphereColor", 0, std::nullopt, std::nullopt, [&](const fg::Builder& graph) {
                const auto& resources = graph.GetResourceDeclarations();
                const auto depth = std::ranges::find(resources, "shadow_fallback_depth",
                                                     &fg::Builder::ResourceDeclaration::name);
                ASSERT_NE(depth, resources.end());
                if (clear) {
                    fallback = depth->texture;
                    ASSERT_TRUE(fallback.IsValid());
                } else {
                    EXPECT_EQ(depth->texture, fallback);
                }
                const auto& passes = graph.GetDeclarations();
                EXPECT_EQ(std::ranges::count(passes, "shadow_fallback_clear",
                                             &fg::Builder::PassDeclaration::name),
                          clear ? 1 : 0);
                const auto inject = std::ranges::find_if(passes, [](const auto& pass) {
                    return pass.name.starts_with("volumetric_fog_inject/");
                });
                ASSERT_NE(inject, passes.end());
                EXPECT_EQ(
                    std::ranges::count(inject->uses, depth->handle, &fg::ResourceUse::resource),
                    readFallback ? 1 : 0);
                if (clear) {
                    EXPECT_FALSE(std::ranges::any_of(passes, [&](const auto& pass) {
                        return std::ranges::any_of(pass.uses, [&](const auto& use) {
                            return use.resource == depth->handle &&
                                   use.intent == fg::FrameAccessIntent::Read;
                        });
                    }));
                }
            });
    };
    const auto first = draw({}, true, false);
    ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
    const auto away = draw({0, 0, 20}, false, true);
    ASSERT_TRUE(away.IsOk()) << FormatError(away.GetError());
    const auto back = draw({}, false, false);
    ASSERT_TRUE(back.IsOk()) << FormatError(back.GetError());
}

TEST_F(ForwardCameraMedium, FroxelPackedAerialMatchesUnpackedAtZeroFogDensity) {
    using namespace duct;
    const auto prepared = PrepareMedium({.5F, .5F, .5F});
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    auto& environment = Environment();
    environment.skyMode = scene::SkyMode::Physical;
    environment.environment = {};
    environment.skyAerialPerspective = true;
    environment.skyShowSunDisk = false;
    environment.fogEnabled = true;
    environment.fogDensity = 0.F;
    const auto view = LitView(LookAtWall(true, 1000.F, 2000.F), kMediumExtent);
    const auto analytic = Read({view}, false, "AtmosphereColor");
    ASSERT_TRUE(analytic.IsOk()) << FormatError(analytic.GetError());
    environment.fogVolumetric = true;
    const auto packed = Read({view}, false, "AtmosphereColor");
    ASSERT_TRUE(packed.IsOk()) << FormatError(packed.GetError());
    for (const auto i :
         {kCenter, kCenter - 1, kCenter + 1, std::size_t{0}, std::size_t{65 * 65 - 1}}) {
        const auto a = analytic.Unwrap().pixels[i].Color();
        const auto b = packed.Unwrap().pixels[i].Color();
        for (unsigned channel = 0; channel < 3; ++channel)
            EXPECT_NEAR(a[channel], b[channel], .002F);
    }
}

TEST_F(ForwardCameraMedium, FroxelGlassSamplesItsOwnRadialDepth) {
    using namespace duct;
    const auto prepared = PrepareMedium({.4F, .4F, .4F});
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    const AssetId glassId{0xca34, 1}, meshId{0xca34, 2};
    ASSERT_TRUE(scene_->resources
                    .RegisterLoaded("/froxel/half.mat",
                                    MaterialResource({0, 0, 0, .5F}, 0.F, 1.F, 1.F, {.2F, .2F, .2F},
                                                     {}, MaterialAlphaMode::Blend))
                    .IsOk());
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(glassId, "/froxel/half.mat",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    RegisterMesh(scene_->resources, scene_->assets, meshId, "/froxel/layer.mesh",
                 MakeQuadMesh(-10.F, 10.F, -10.F, 10.F));
    auto& environment = Environment();
    environment.fogEnabled = environment.fogVolumetric = true;
    environment.fogColor = {1, 1, 1};
    environment.fogHeightFalloff = 0.F;
    environment.fogSunInscattering = 0.F;
    const auto view = LitView(LookAtWall(true, 75.F), kMediumExtent);
    const auto draw = [&] { return Read({view}, false, "AtmosphereColor"); };
    const auto wall = draw();
    ASSERT_TRUE(wall.IsOk()) << FormatError(wall.GetError());
    const auto place = [&](float z) {
        const auto entity = scene_->scene.CreateEntity().Unwrap();
        EXPECT_TRUE(scene_->scene.SetTransform(entity, {.position = {0, 0, z}}).IsOk());
        auto& mesh = scene_->world.AddComponent<scene::MeshRenderer>(entity).Unwrap().get();
        mesh.meshRef.assetId = meshId;
        mesh.materials = {{.assetId = glassId}};
    };
    place(60.F);
    const auto one = draw();
    ASSERT_TRUE(one.IsOk()) << FormatError(one.GetError());
    place(30.F);
    const auto two = draw();
    ASSERT_TRUE(two.IsOk()) << FormatError(two.GetError());
    const float front = .2F * std::exp(-.005F * 15.F);
    const float rear = .2F * std::exp(-.005F * 45.F);
    const float background = wall.Unwrap().pixels[kCenter].Color()[0];
    EXPECT_NEAR(one.Unwrap().pixels[kCenter].Color()[0], .5F * front + .5F * background, .002F);
    EXPECT_NEAR(two.Unwrap().pixels[kCenter].Color()[0],
                .5F * front + .25F * rear + .25F * background, .002F);
}

TEST_F(ForwardCameraMedium, FroxelBakedPointSpotAndSingleSidedRectangle) {
    using namespace duct;
    const auto prepared = PrepareMedium();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    auto& env = Environment();
    env.fogEnabled = env.fogVolumetric = true;
    env.fogColor = {1, 1, 1};
    env.fogDensity = .05F;
    env.fogHeightFalloff = 0.F;
    env.fogSunInscattering = 0.F;
    env.fogVolumetricAnisotropy = 0.F;
    const auto view = LitView(LookAtWall(true, 10.F), kMediumExtent);
    const auto light = [&](float3 position) {
        auto entity = scene_->scene.CreateEntity().Unwrap();
        EXPECT_TRUE(scene_->scene.SetTransform(entity, {.position = position}).IsOk());
        return entity;
    };
    const auto pointEntity = light({.8F, 0, 6});
    auto& point = scene_->world
                      .AddComponent<scene::PointLight>(
                          pointEntity,
                          scene::PointLight{
                              .color = {1, 0, 0}, .intensity = 40.F, .range = 8.F, .baked = true})
                      .Unwrap()
                      .get();
    const auto spotEntity = light({.2F, 0, 5});
    auto& spot = scene_->world
                     .AddComponent<scene::SpotLight>(
                         spotEntity,
                         scene::SpotLight{
                             .color = {0, 1, 0}, .intensity = 40.F, .range = 8.F, .baked = true})
                     .Unwrap()
                     .get();
    // Separate the emitter plane from the wall's partial terminal slice so this checks
    // the single-sided emitter, not an integral interpolated across the coplanar edge.
    const auto rectangleEntity = light({0, 0, -.25F});
    auto& rectangle = scene_->world
                          .AddComponent<scene::RectangleLight>(
                              rectangleEntity, scene::RectangleLight{.color = {0, 0, 1},
                                                                     .luminance = 100.F,
                                                                     .width = 2.F,
                                                                     .height = 2.F,
                                                                     .range = 5.F,
                                                                     .baked = true})
                          .Unwrap()
                          .get();
    const auto draw = [&] { return Read({view}, false, "AtmosphereColor"); };
    const auto lit = draw();
    ASSERT_TRUE(lit.IsOk()) << FormatError(lit.GetError());
    const auto fwd = lit.Unwrap().pixels[kCenter].Color();
    point.volumetricScattering = spot.volumetricScattering = 0.F;
    ASSERT_TRUE(
        scene_->scene
            .SetTransform(rectangleEntity,
                          {.position = {0, 0, -.25F},
                           .rotation = math::TryFromToRotation({0, 0, 1}, {0, 0, -1}).Unwrap()})
            .IsOk());
    const auto unlit = draw();
    ASSERT_TRUE(unlit.IsOk()) << FormatError(unlit.GetError());
    const auto back = unlit.Unwrap().pixels[kCenter].Color();
    for (unsigned c = 0; c < 3; ++c)
        EXPECT_GT(fwd[c], back[c] + .01F);
    rectangle.volumetricScattering = 0.F;
    const auto disabled = draw();
    ASSERT_TRUE(disabled.IsOk()) << FormatError(disabled.GetError());
    EXPECT_NEAR(disabled.Unwrap().pixels[kCenter].Color()[2], back[2], .001F);
}

TEST_F(ForwardCameraMedium, FroxelUsesIndoorProbeRadianceAndRebindsOnPublication) {
    using namespace duct;
    const auto prepared = PrepareMedium({}, 0x3c00); // Unit sky irradiance, black sky radiance.
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    HideSeedMesh();
    auto& fog = Environment();
    fog.fogEnabled = fog.fogVolumetric = true;
    fog.fogDensity = .05F;
    fog.fogColor = {1, 1, 1};
    fog.fogHeightFalloff = 0.F;
    fog.fogSunInscattering = 0.F;
    const auto view = LitView(LookAtWall(true, 10.F, 10.F), kMediumExtent);
    const auto draw = [&](bool probes, bool history) {
        return Read(
            {view}, false, "AtmosphereColor", 0, 0, false, [&](const frame_graph::Builder& graph) {
                const auto count = [&](std::string_view name) {
                    return std::ranges::count_if(graph.GetResourceDeclarations(),
                                                 [name](const auto& r) { return r.name == name; });
                };
                EXPECT_EQ(count("Forward irradiance atlas"), probes ? 3 : 0);
                EXPECT_EQ(count("Froxel history read"), history ? 1 : 0);
            });
    };
    const auto outdoor = draw(false, false);
    ASSERT_TRUE(outdoor.IsOk()) << FormatError(outdoor.GetError());
    const auto open = outdoor.Unwrap().pixels[kCenter].Color()[0];
    ASSERT_GT(open, .10F);
    auto& scene = *scene_;
    const core::SceneEntityId regionId{0x9164, 1};
    const auto region = scene.scene.CreateEntityWithId(regionId).Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(region, {.scale = {40, 40, 40}}).IsOk());
    auto& volume = scene.world.AddComponent<scene::IrradianceVolume>(region).Unwrap().get();
    const auto publish = [&](AssetId id, const char* path, float energy, bool valid = true) {
        auto desc = tests::MakeUniformIrradianceVolume(
            regionId, resource::MakeIrradianceGrid({{-20, -20, -20}, {20, 20, 20}}, 8).Unwrap(),
            {energy, energy, energy});
        if (!valid)
            std::ranges::fill(desc.probeData, std::byte{});
        ASSERT_TRUE(scene.resources
                        .RegisterLoaded(path, resource::IrradianceVolumeResource(std::move(desc)))
                        .IsOk());
        ASSERT_TRUE(
            scene.assets
                .RegisterAsset(id, path,
                               resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
                .IsOk());
        volume.irradiance = {.assetId = id};
    };
    ASSERT_NO_FATAL_FAILURE(publish({0x9165, 1}, "/fog/indoor", .06F));
    const auto indoor = draw(true, false);
    ASSERT_TRUE(indoor.IsOk()) << FormatError(indoor.GetError());
    const auto dark = indoor.Unwrap().pixels[kCenter].Color()[0];
    EXPECT_NEAR(dark / open, .06F, .003F);
    ASSERT_TRUE(draw(true, true).IsOk());
    const auto images = TaaResources("froxel");
    const auto groups = TaaResources("volumetric_fog_");
    ASSERT_EQ(images.size(), 4U);
    ASSERT_FALSE(groups.empty());
    ASSERT_TRUE(draw(true, true).IsOk());
    EXPECT_EQ(TaaResources("froxel"), images);
    EXPECT_EQ(TaaResources("volumetric_fog_"), groups);
    ASSERT_NO_FATAL_FAILURE(publish({0x9165, 2}, "/fog/bounced", .6F));
    const auto bounced = draw(true, false);
    ASSERT_TRUE(bounced.IsOk()) << FormatError(bounced.GetError());
    EXPECT_NEAR(bounced.Unwrap().pixels[kCenter].Color()[0] / open, .6F, .01F);
    ASSERT_NO_FATAL_FAILURE(publish({0x9165, 3}, "/fog/invalid", 0.F, false));
    const auto invalid = draw(true, false);
    ASSERT_TRUE(invalid.IsOk()) << FormatError(invalid.GetError());
    EXPECT_NEAR(invalid.Unwrap().pixels[kCenter].Color()[0], open, .001F);
    std::printf("[Froxel indoor] open=%.5f indoor=%.5f (%.1f%% of sky)\n", open, dark,
                100.F * dark / open);
}

TEST_F(ForwardCameraMedium, FroxelPreservesThinInscatterUnlessOpacityIsZero) {
    using namespace duct;
    const auto prepared = PrepareMedium({}, 0x3c00);
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    HideSeedMesh();
    auto& fog = Environment();
    fog.fogVolumetric = true;
    fog.fogDensity = 1.0e-5F; // exp(-1e-4) rounds to 1 in the integrated RGBA16F image.
    fog.fogColor = {1, 1, 1};
    fog.fogHeightFalloff = 0.F;
    const auto view = LitView(LookAtWall(true, 10.F, 10.F), kMediumExtent);
    const auto off = Read({view}, false, "SceneColor");
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    fog.fogEnabled = true;
    fog.fogMaxOpacity = 1.F;
    const auto thin = Read({view}, false, "AtmosphereColor");
    ASSERT_TRUE(thin.IsOk()) << FormatError(thin.GetError());
    const float scattering =
        thin.Unwrap().pixels[kCenter].Color()[0] - off.Unwrap().pixels[kCenter].Color()[0];
    EXPECT_NEAR(scattering, 1.0e-4F / math::kPi, 5.0e-6F);
    fog.fogMaxOpacity = 0.F;
    const auto capped = Read({view}, false, "AtmosphereColor");
    ASSERT_TRUE(capped.IsOk()) << FormatError(capped.GetError());
    EXPECT_EQ(capped.Unwrap().pixels, off.Unwrap().pixels);
    std::printf("[Froxel thin] positive inscatter=%.8f\n", scattering);
}

TEST_F(ForwardCameraMedium, FroxelSideLitShadowConvergesOnAStaticCamera) {
    using namespace duct;
    const auto prepared = PrepareMedium({}, 0x3400);
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    HideSeedMesh();
    Surface({0xca36, 1}, "/fog/roof.mesh", MakeQuadMesh(.13F, 6, -8, 8),
            {.position = {0, 1, 5},
             .rotation = math::TryFromToRotation({0, 0, 1}, {0, 1, 0}).Unwrap()});
    scene_->world.ForEachEntityWith<scene::DirectionalLight>([&](auto entity, auto& sun) {
        sun.intensity = 5.F;
        sun.castsShadow = true;
        EXPECT_TRUE(
            scene_->scene
                .SetTransform(entity,
                              {.rotation = math::TryFromToRotation({0, 0, -1}, {0, 1, 0}).Unwrap()})
                .IsOk());
    });
    auto& fog = Environment();
    fog.fogEnabled = fog.fogVolumetric = true;
    fog.fogDensity = .05F;
    fog.fogColor = {1, 1, 1};
    fog.fogHeightFalloff = 0.F;
    fog.fogSunInscattering = 0.F;
    fog.fogVolumetricAnisotropy = .8F;
    constexpr render::Extent2D extent{256, 160};
    auto camera = Camera(true, extent, {0, 0, 10}, {});
    camera.projectionMatrix = float4x4::TryPerspective(.78539816F, 1.6F, .1F, 10.F).Unwrap();
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    auto view = LitView(camera, extent);
    view.exposureContext.cameraCut = true;
    const auto draw = [&] { return Read({view}, false, "AtmosphereColor"); };
    auto image = draw();
    ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    const auto edgeFlicker = [](const auto& before, const auto& after) {
        double sum = 0.0;
        for (unsigned y = 67; y < 91; ++y)
            for (unsigned x = 117; x < 139; ++x) {
                const auto pixel = y * extent.width + x;
                sum += std::abs(before[pixel].Color()[0] - after[pixel].Color()[0]);
            }
        return sum / (24 * 22);
    };
    const auto first = image.Unwrap().pixels;
    image = draw();
    ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    const auto initial = edgeFlicker(first, image.Unwrap().pixels);
    view.exposureContext.cameraCut = false;
    for (unsigned i = 2; i < 24; ++i) {
        image = draw();
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    }
    const auto& pixels = image.Unwrap().pixels;
    const auto mean = [&](unsigned x0) {
        float value = 0.0F;
        for (unsigned y = 75; y < 85; ++y)
            for (unsigned x = x0; x < x0 + 16; ++x)
                value += pixels[y * extent.width + x].Color()[0];
        return value / 160.F;
    };
    const float lit = mean(54), shaded = mean(185);
    const auto next = draw();
    ASSERT_TRUE(next.IsOk()) << FormatError(next.GetError());
    const auto steady = edgeFlicker(pixels, next.Unwrap().pixels);
    EXPECT_GT(lit, 3.F * shaded);
    EXPECT_GT(lit - shaded, .03F);
    ASSERT_GT(initial, .0001);
    EXPECT_LT(steady, .6 * initial);
    std::printf("[Froxel side light] sun=%.5f shadow=%.5f edge flicker=%.6f -> %.6f\n", lit, shaded,
                initial, steady);
    WriteTemporalEvidence("froxel_side_light.rgba8", image.Unwrap().viewport.pixels);
}

class ForwardCameraMediumTiming : public ForwardCameraMedium {
  protected:
    auto GpuBasedValidation() const noexcept -> bool override { return false; }
};

TEST_F(ForwardCameraMediumTiming, FroxelCostAt1080p) {
    using namespace duct;
    const auto enabled =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_FROXEL_GPU_TIMING");
    ASSERT_TRUE(enabled.IsOk());
    if (!enabled.Unwrap())
        GTEST_SKIP() << "Set DUCT_FROXEL_GPU_TIMING to measure 20 samples per mode";
    const auto prepared = PrepareMedium();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    HideSeedMesh();
    auto& environment = Environment();
    environment.fogEnabled = true;
    Surface({0xca35, 1}, "/froxel/timing-wall.mesh", MakeQuadMesh(-24, 24, -15, 15),
            {.position = {0, 0, -25}});
    Surface({0xca35, 2}, "/froxel/timing-caster.mesh", MakeQuadMesh(-2, 2, -3, 3),
            {.position = {1, 0, -10}});
    scene_->world.ForEachEntityWith<scene::DirectionalLight>([&](auto entity, auto& sun) {
        sun.intensity = 2.F;
        sun.castsShadow = true;
        EXPECT_TRUE(
            scene_->scene
                .SetTransform(
                    entity,
                    {.rotation = math::TryFromToRotation({0, 0, -1}, {-.6F, -.4F, 1.F}).Unwrap()})
                .IsOk());
    });
    for (const float x : {-3.F, 3.F}) {
        const auto entity = scene_->scene.CreateEntity().Unwrap();
        ASSERT_TRUE(scene_->scene.SetTransform(entity, {.position = {x, 2, -11}}).IsOk());
        ASSERT_TRUE(
            scene_->world
                .AddComponent<scene::PointLight>(
                    entity,
                    scene::PointLight{.intensity = 50.F, .range = 12.F, .castsShadow = true})
                .IsOk());
    }
    auto& ctx = setup_->context;
    auto timer = app::GpuFrameTimer::Create(*ctx.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    constexpr render::Extent2D extent{1920, 1080};
    const auto camera = Camera(true, extent, {0, 0, 3}, {0, 0, -20});
    const auto view = LitView(camera, extent);
    constexpr std::array<std::string_view, 5> labels{
        "volumetric_fog_inject", "volumetric_fog_temporal", "volumetric_fog_integrate",
        "atmosphere_composite", "total"};
    std::array<std::array<std::array<double, 20>, labels.size()>, 2> samples{};
    for (std::size_t mode = 0; mode < samples.size(); ++mode) {
        environment.fogVolumetric = mode == 1;
        for (unsigned i = 0; i < 24; ++i) {
            const auto frame =
                RenderAndReadViewport(*ctx.platform, *ctx.device, ctx.primaryPresentationTarget,
                                      *scene_->runtime, *scene_->lifecycle, camera, {}, {view},
                                      nullptr, {}, nullptr, {}, {}, 0.F, timer.Unwrap().get());
            ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
            if (i < 4)
                continue;
            const auto& timing = timer.Unwrap()->Latest();
            ASSERT_EQ(timing.status, app::GpuTimingStatus::Ready);
            ASSERT_FALSE(timing.truncated);
            for (const auto& pass : timing.passes)
                for (unsigned k = 0; k < labels.size() - 1; ++k)
                    if (pass.name.starts_with(labels[k]))
                        samples[mode][k][i - 4] = pass.gpuNs / 1.0e6;
            EXPECT_EQ(samples[mode][0][i - 4] > 0.0, mode == 1);
            samples[mode].back()[i - 4] = timing.frameGpuNs / 1.0e6;
        }
    }
    const auto& lighting =
        scene_->world.GetSingleton<scene_renderer::RenderLightingData>().Unwrap().get();
    ASSERT_TRUE(lighting.localLights);
    const scene_renderer::RenderViewData renderView{.hasActiveCamera = true,
                                                    .viewMatrix = camera.viewMatrix,
                                                    .projectionMatrix = camera.projectionMatrix,
                                                    .viewProjectionMatrix =
                                                        camera.viewProjectionMatrix,
                                                    .cameraPosition = camera.cameraPosition};
    using namespace render_pipeline_forward;
    const auto shadows =
        PlanLocalShadows(*lighting.localLights, std::array{LocalShadowView{renderView, extent}});
    ASSERT_TRUE(shadows.IsOk()) << FormatError(shadows.GetError());
    std::printf("[Froxel 1080p] lights=%zu shadowGrants=%zu samples=20 per mode\n",
                lighting.localLights->size(), shadows.Unwrap().grants.size());
    EXPECT_EQ(shadows.Unwrap().grants.size(), 2U);
    for (std::size_t k = 0; k < labels.size(); ++k) {
        std::array<double, 20> increments{};
        for (std::size_t i = 0; i < increments.size(); ++i)
            increments[i] = samples[1][k][i] - samples[0][k][i];
        std::ranges::sort(increments);
        const auto p50 = .5 * (increments[9] + increments[10]);
        std::printf("[Froxel 1080p] %s delta P50=%.3f ms P95=%.3f ms\n", labels[k].data(), p50,
                    increments[18]);
        if (k == labels.size() - 1)
            EXPECT_LE(p50, 1.20);
    }
}

TEST_F(ForwardCameraMediumTiming, TimestampClassesAt1080p) {
    using namespace duct;
    const auto enabled =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_MEDIUM_GPU_TIMING");
    ASSERT_TRUE(enabled.IsOk());
    if (!enabled.Unwrap())
        GTEST_SKIP() << "Set DUCT_MEDIUM_GPU_TIMING for the 1080p timestamp fixture";
    const auto prepared = PrepareMedium();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    HideSeedMesh();
    Surface({0xca33, 1}, "/aerial/timing-wall.mesh", MakeQuadMesh(-25, 25, -20, 20),
            {.position = {0, 2, -25}});
    auto& environment = Environment();
    environment.skyMode = scene::SkyMode::Physical;
    environment.environment = {};
    environment.skyAerialPerspective = true;
    environment.fogEnabled = true;
    ecs::EntityHandle sunlight;
    scene_->world.ForEachEntityWith<scene::DirectionalLight>([&](auto entity, auto& sun) {
        sunlight = entity;
        sun.intensity = 1.F;
        sun.castsShadow = false;
    });
    const auto rotateSun = [&](float degrees) {
        const auto a = degrees * math::kPi / 180.F;
        return scene_->scene.SetTransform(
            sunlight,
            {.rotation =
                 math::TryFromToRotation({0, 0, -1}, {0, std::sin(a), -std::cos(a)}).Unwrap()});
    };
    ASSERT_TRUE(rotateSun(30.F).IsOk());
    auto& ctx = setup_->context;
    ASSERT_TRUE(ctx.adapter.has_value());
    auto timer = app::GpuFrameTimer::Create(*ctx.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    constexpr render::Extent2D extent{1920, 1080};
    constexpr std::array labels{"static", "move and turn incl. AP", "drag sun incl. AP and IBL"};
    for (std::size_t type = 0; type < labels.size(); ++type) {
        std::vector<double> times;
        for (int i = 0; i < 24; ++i) {
            const auto x = .1F * static_cast<float>(type == 1 ? i : 0);
            if (type == 2)
                ASSERT_TRUE(rotateSun(15.F + static_cast<float>(i)).IsOk());
            auto camera = Camera(true, extent, {x, 2.F, 3.F}, {0.F, 1.75F, -10.F});
            auto view = LitView(camera, extent);
            const auto frame =
                RenderAndReadViewport(*ctx.platform, *ctx.device, ctx.primaryPresentationTarget,
                                      *scene_->runtime, *scene_->lifecycle, camera, {}, {view},
                                      nullptr, {}, nullptr, {}, {}, 0.F, timer.Unwrap().get());
            ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
            if (i < 4)
                continue;
            const auto& latest = timer.Unwrap()->Latest();
            ASSERT_EQ(latest.status, app::GpuTimingStatus::Ready);
            double total = 0.0;
            bool integrated = false;
            for (const auto& pass : latest.passes) {
                integrated |= pass.name.starts_with("atmosphere_aerial/");
                if (pass.name.starts_with("atmosphere_") ||
                    pass.name.starts_with("physical_sky/") ||
                    pass.name == "scene_color/taa.fixture" ||
                    pass.name == "scene_depth_normal/taa.fixture")
                    total += pass.gpuNs / 1.0e6;
            }
            EXPECT_EQ(integrated, type != 0);
            ASSERT_GT(total, 0.0);
            times.push_back(total);
        }
        std::ranges::sort(times);
        std::printf("[Camera medium 1080p] %s %s: P50=%.3f ms P95=%.3f ms\n",
                    ctx.adapter->name.c_str(), labels[type], .5 * (times[9] + times[10]),
                    times[18]);
    }
}

class ForwardPhysicalSkyTiming : public ForwardPhysicalSky {
  protected:
    auto GpuBasedValidation() const noexcept -> bool override { return false; }
};

TEST_F(ForwardPhysicalSkyTiming, TimestampClassesAt1080p) {
    using namespace duct;
    const auto enabled = tests::rendering::detail::ReadEnvironmentVariable("DUCT_SKY_GPU_TIMING");
    ASSERT_TRUE(enabled.IsOk());
    if (!enabled.Unwrap())
        GTEST_SKIP() << "Set DUCT_SKY_GPU_TIMING to measure GPU timestamp distributions";
    const auto prepared = SetupSky();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    auto& context = setup_->context;
    const auto timer = app::GpuFrameTimer::Create(*context.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    const auto entity = scene_->scene.CreateEntity().Unwrap();
    auto& sunlight = scene_->world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    sunlight.castsShadow = false;
    constexpr render::Extent2D extent{1920, 1080};
    constexpr std::array names{"static", "turn camera", "drag sun incl. IBL", "change haze"};
    for (std::size_t series = 0; series < names.size(); ++series) {
        std::vector<double> samples;
        for (int i = 0; i < 24; ++i) {
            const auto step = static_cast<float>(i);
            if (series == 2)
                ASSERT_TRUE(
                    scene_->scene
                        .SetTransform(entity, {.rotation = math::TryFromToRotation(
                                                               {0, 0, -1}, Direction(20.F + step))
                                                               .Unwrap()})
                        .IsOk());
            if (series == 3)
                Environment().skyHaze = .5F + step * .02F;
            const auto camera = Aim(series == 1 ? 20.F + .25F * step : 20.F, extent);
            auto view = LitView(camera, extent);
            view.enableDepthNormalPrepass = false;
            const auto result = RenderAndReadViewport(
                *context.platform, *context.device, context.primaryPresentationTarget,
                *scene_->runtime, *scene_->lifecycle, camera, {}, {view}, nullptr, {}, nullptr, {},
                {}, 0.F, timer.Unwrap().get());
            ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
            if (i < 4)
                continue;
            const auto& latest = timer.Unwrap()->Latest();
            ASSERT_EQ(latest.status, app::GpuTimingStatus::Ready);
            double total = 0.0;
            for (const auto& pass : latest.passes)
                if (pass.name.starts_with("physical_sky/") ||
                    pass.name == "scene_color/taa.fixture")
                    total += pass.gpuNs / 1.0e6;
            ASSERT_GT(total, 0.0);
            samples.push_back(total);
        }
        std::ranges::sort(samples);
        std::printf("[Physical Sky 1080p] %s %s: P50=%.3f ms P95=%.3f ms\n",
                    context.adapter->name.c_str(), names[series], .5 * (samples[9] + samples[10]),
                    samples[18]);
    }
}

} // namespace duct::tests::rendering::forward_fixture
