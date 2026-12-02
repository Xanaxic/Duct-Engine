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

auto TemporalResources(const duct::gpu_runtime::Runtime& gpu) {
    const auto report = gpu.CaptureLeakReport();
    std::vector<std::tuple<std::string, std::uint32_t, std::uint32_t>> ids;
    for (const auto* category : {&report.poolAllocations, &report.descriptorAllocations})
        for (const auto& record : *category)
            if (record.debugName.starts_with("motion_") || record.debugName.starts_with("gtao_") ||
                record.debugName == "dynamic_motion")
                ids.emplace_back(record.debugName, record.handleIndex, record.handleGeneration);
    std::ranges::sort(ids);
    return ids;
}

template <class Pixels> void WriteMotionEvidence(const char* name, const Pixels& pixels) {
    std::vector<std::array<float, 2>> velocities;
    velocities.reserve(pixels.size());
    for (const auto& pixel : pixels)
        velocities.push_back({std::bit_cast<float>(pixel.depth), pixel.green});
    ASSERT_NO_FATAL_FAILURE(WriteTemporalEvidence(name, std::as_bytes(std::span{velocities})));
}

TEST_F(ForwardGtao, CameraMotionProjectsGeometryAndSkyInLogicalUv) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, true, {}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    Surface({0xa22c, 1}, "/motion/plane.mesh", MakeQuadMesh(-.7F, .7F, -.55F, .65F),
            {.position = {.08F, .19F, 0}});
    constexpr render::Extent2D extent{113, 87};
    const auto initial = Camera(true, extent);
    auto view = View(initial, extent);
    const auto zero = [&](const auto& request) {
        const auto captured = Read({request}, false, "SceneMotion", 0, std::nullopt, false);
        ASSERT_TRUE(captured.IsOk()) << FormatError(captured.GetError());
        for (const auto value : captured.Unwrap().pixels) {
            EXPECT_NEAR(std::bit_cast<float>(value.depth), 0.0F, 1e-4F);
            EXPECT_NEAR(value.green, 0.0F, 1e-4F);
        }
    };
    ASSERT_NO_FATAL_FAILURE(zero(view)); // First frame.
    ASSERT_NO_FATAL_FAILURE(zero(view)); // Stationary camera.

    constexpr float3 translation{.17F, -.24F, .36F};
    const auto previous = Camera(true, extent, initial.cameraPosition + translation, translation);
    view.camera = render_runtime::ViewExternalCamera{previous};
    const auto translated = Read({view}, false, "SceneMotion", 0, std::nullopt, false);
    ASSERT_TRUE(translated.IsOk()) << FormatError(translated.GetError());
    std::size_t skyPixels = 0;
    bool geometryMoved = false;
    for (const auto& value : translated.Unwrap().pixels) {
        const auto x = std::bit_cast<float>(value.depth);
        if ((value.normal >> 24U) == 0) {
            ++skyPixels;
            EXPECT_EQ(x, 0.0F);
            EXPECT_EQ(value.green, 0.0F);
        } else {
            geometryMoved |= std::abs(x) > .01F || std::abs(value.green) > .01F;
        }
    }
    EXPECT_GT(skyPixels, 100U);
    EXPECT_TRUE(geometryMoved);

    const auto next = Camera(true, extent, {.14F, -.21F, 3.17F}, {.28F, .32F, 0.0F});
    view.camera = render_runtime::ViewExternalCamera{next};
    const auto aborted = Read({view}, true, "SceneMotion", 0, std::nullopt, false);
    ASSERT_TRUE(aborted.IsErr());
    ASSERT_EQ(aborted.GetError().Code(), ErrorCode::OperationCancelled);
    const auto captured = Read({view}, false, "SceneMotion", 0, std::nullopt, false);
    ASSERT_TRUE(captured.IsOk()) << FormatError(captured.GetError());
    const auto inverse = next.viewProjectionMatrix.TryInverse().Unwrap();
    std::array<std::size_t, 2> counts{};
    float maxError = 0;
    for (std::uint32_t y = 3; y + 3 < extent.height; ++y) {
        for (std::uint32_t x = 3; x + 3 < extent.width; ++x) {
            const auto value = captured.Unwrap().pixels[y * extent.width + x];
            const bool covered = (value.normal >> 24U) != 0;
            const math::float2 uv{(float(x) + .5F) / float(extent.width),
                                  (float(y) + .5F) / float(extent.height)};
            const auto farPoint = inverse * float4{uv.x * 2 - 1, uv.y * 2 - 1, 1, 1};
            auto world = farPoint / farPoint.w;
            float4 clip;
            if (covered) {
                const auto eye = next.cameraPosition;
                const auto offset = world - float4{eye.x, eye.y, eye.z, 1};
                world -= offset * (world.z / offset.z);
                clip = previous.viewProjectionMatrix * world;
            } else {
                // A pinhole ray has w=0; its previous projection cannot see camera translation.
                const float tanHalfFov = std::tan(0.785398163F * .5F);
                const float aspect = float(extent.width) / float(extent.height);
                const float3 ray{(uv.x * 2 - 1) * tanHalfFov * aspect, (1 - uv.y * 2) * tanHalfFov,
                                 -1};
                const auto& r = next.viewMatrix.m;
                const float4 direction{r[0][0] * ray.x + r[0][1] * ray.y + r[0][2] * ray.z,
                                       r[1][0] * ray.x + r[1][1] * ray.y + r[1][2] * ray.z,
                                       r[2][0] * ray.x + r[2][1] * ray.y + r[2][2] * ray.z, 0};
                clip = previous.viewProjectionMatrix * direction;
            }
            const math::float2 expected{uv.x - (.5F + .5F * clip.x / clip.w),
                                        uv.y - (.5F + .5F * clip.y / clip.w)};
            const float vx = std::bit_cast<float>(value.depth);
            ASSERT_TRUE(std::isfinite(vx) && std::isfinite(value.green));
            maxError = (std::max)({maxError, std::abs(vx - expected.x),
                                   std::abs(value.green - expected.y)});
            ++counts[covered];
        }
    }
    EXPECT_GT(counts[0], 100U);
    EXPECT_GT(counts[1], 100U);
    EXPECT_LE(maxError, 2e-3F);
    ASSERT_NO_FATAL_FAILURE(WriteMotionEvidence("motion_camera.f32", captured.Unwrap().pixels));
    std::printf("[Motion camera] geometry=%zu sky=%zu maxError=%g UV\n", counts[1], counts[0],
                maxError);
    view.exposureContext.cameraCut = true;
    ASSERT_NO_FATAL_FAILURE(zero(view));
    view.exposureContext.cameraCut = false;
    view.extent = {117, 91};
    ASSERT_NO_FATAL_FAILURE(zero(view));
}

TEST_F(ForwardGtao, MovingOpaqueAndMaskedDrawsOverwriteCameraVelocityAtEqualDepth) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, true, {}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    constexpr AssetId mask{0xa22c, 4};
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(mask, "/motion/mask.mat",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    ASSERT_TRUE(scene_->resources
                    .RegisterLoaded(
                        "/motion/mask.mat",
                        MaterialResource{
                            {1, 1, 1, 1}, 0, .7F, 1, {}, {}, MaterialAlphaMode::Mask, .5F, true})
                    .IsOk());
    const auto quad = [] { return MakeQuadMesh(-.29F, .29F, -.35F, .35F); };
    const auto opaque =
        Surface({0xa22c, 2}, "/motion/opaque.mesh", quad(), {.position = {-.6F, 0, 0}});
    const auto maskQuad = quad();
    const auto source = maskQuad.GetVertices();
    std::vector<StaticMeshVertex> vertices(source.begin(), source.end());
    for (auto& vertex : vertices)
        vertex.color.w = vertex.position.x > 0.0F ? 1.0F : 0.0F;
    const auto masked = Surface({0xa22c, 3}, "/motion/masked.mesh",
                                MeshResource(std::move(vertices), {0, 1, 2, 0, 2, 3},
                                             std::vector<MeshResource::SubMesh>{{0, 6, 0}}),
                                {.position = {.6F, 0, 0}});
    scene_->world.TryGetComponent<scene::MeshRenderer>(masked)->materials = {{mask}};
    constexpr render::Extent2D extent{128, 96};
    const auto camera = Camera(false, extent);
    const auto view = View(camera, extent);
    auto baseline = Read({view}, false, "SceneMotion", 0, std::nullopt, false);
    ASSERT_TRUE(baseline.IsOk()) << FormatError(baseline.GetError());
    const auto rotation = math::Quat::FromEuler(0, 0, .2F);
    ASSERT_TRUE(
        scene_->scene.SetTransform(opaque, {.position = {-.47F, .17F, 0}, .rotation = rotation})
            .IsOk());
    ASSERT_TRUE(
        scene_->scene.SetTransform(masked, {.position = {.49F, -.16F, 0}, .rotation = rotation})
            .IsOk());
    const auto result = Read({view}, false, "SceneMotion", 0, std::nullopt, true);
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto inverse = camera.viewProjectionMatrix.TryInverse().Unwrap();
    std::array<std::size_t, 2> counts{};
    std::size_t cutoutPixels = 0;
    float maxError = 0;
    for (std::uint32_t y = 0; y < extent.height; ++y) {
        for (std::uint32_t x = 0; x < extent.width; ++x) {
            const auto p = result.Unwrap().pixels[y * extent.width + x];
            const auto vx = std::bit_cast<float>(p.depth);
            const math::float2 uv{(float(x) + .5F) / float(extent.width),
                                  (float(y) + .5F) / float(extent.height)};
            const auto world = inverse * float4{uv.x * 2 - 1, uv.y * 2 - 1, 0, 1};
            const bool right = world.x > 0;
            const float3 translation = right ? float3{.49F, -.16F, 0} : float3{-.47F, .17F, 0};
            const float3 local =
                rotation.Conjugate().RotateVector(float3{world.x, world.y, 0} - translation);
            if (right && local.x > -.27F && local.x < -.02F && std::abs(local.y) < .33F) {
                EXPECT_EQ(p.normal >> 24U, 0U);
                ++cutoutPixels;
            }
            if ((p.normal >> 24U) == 0U) {
                EXPECT_NEAR(vx, 0.0F, 1e-4F);
                EXPECT_NEAR(p.green, 0.0F, 1e-4F);
                continue;
            }
            const auto clip =
                camera.viewProjectionMatrix * float4{local.x + (right ? .6F : -.6F), local.y, 0, 1};
            const math::float2 expected{uv.x - (.5F + .5F * clip.x), uv.y - (.5F + .5F * clip.y)};
            ASSERT_TRUE(std::isfinite(vx) && std::isfinite(p.green));
            maxError =
                (std::max)({maxError, std::abs(vx - expected.x), std::abs(p.green - expected.y)});
            ++counts[right];
        }
    }
    EXPECT_GT(counts[0], 100U);
    EXPECT_GT(counts[1], 100U);
    EXPECT_GT(cutoutPixels, 100U);
    EXPECT_LE(maxError, 2e-3F);
    ASSERT_NO_FATAL_FAILURE(WriteMotionEvidence("motion_dynamic.f32", result.Unwrap().pixels));
    std::printf("[Motion dynamic] opaque=%zu mask=%zu maxError=%g UV\n", counts[0], counts[1],
                maxError);
    auto& gpu = *setup_->context.gpuRuntime;
    auto warmed = TemporalResources(gpu);
    std::array<rhi::TextureHandle, 2> motionTextures{};
    for (int i = 0; i < 6; ++i) {
        const float x = i % 2 == 0 ? -.55F : -.47F;
        ASSERT_TRUE(
            scene_->scene.SetTransform(opaque, {.position = {x, .17F, 0}, .rotation = rotation})
                .IsOk());
        const auto moved = Read({view}, false, "SceneMotion", 0, 1, true);
        ASSERT_TRUE(moved.IsOk()) << FormatError(moved.GetError());
        gpu.CollectRetired();
        if (i == 1)
            warmed = TemporalResources(gpu);
        if (i < 2)
            motionTextures[i] = moved.Unwrap().sampledTexture;
        if (i > 1)
            EXPECT_EQ(TemporalResources(gpu), warmed);
        EXPECT_EQ(moved.Unwrap().sampledTexture, motionTextures[i % 2]);
    }
}

TEST_F(ForwardGtao, TemporalHistoryStabilizesContactAndReleasesViewSlots) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, true, {}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    Surface({0xa22c, 5}, "/temporal/receiver.mesh", MakeQuadMesh(0, 3, -3, 3));
    const auto wall = Surface({0xa22c, 6}, "/temporal/wall.mesh", MakeQuadMesh(-.9F, 0, -3, 3),
                              {.rotation = math::TryFromToRotation({0, 0, 1}, {1, 0, 0}).Unwrap()});
    constexpr render::Extent2D extent{203, 159};
    const auto camera = Camera(false, extent, {1.2F, 0, 3}, {.35F, 0, 0});
    auto view = View(camera, extent);
    view.exposureContext.cameraCut = true;
    const auto spatial = Read({view}, false, "SpatialGTAO", 0, 1);
    ASSERT_TRUE(spatial.IsOk()) << FormatError(spatial.GetError());
    const auto first = Read({view}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
    EXPECT_EQ(first.Unwrap().pixels, spatial.Unwrap().pixels);
    view.exposureContext.cameraCut = false;
    auto& gpu = *setup_->context.gpuRuntime;
    const auto& baseline = first.Unwrap();
    const auto noise = [&](const Capture& image) {
        std::size_t count = 0;
        double sum = 0, sumSquares = 0;
        for (std::uint32_t y = 12; y + 12 < extent.height; ++y) {
            for (std::uint32_t x = 4; x + 4 < extent.width; ++x) {
                const auto i = y * extent.width + x;
                const auto a = Byte(baseline.pixels[i]);
                if (a < 12 || a >= 245 || (baseline.pixels[i].normal >> 24U) == 0)
                    continue;
                const double next = Byte(image.pixels[i + extent.width]);
                const double prev = Byte(image.pixels[i - extent.width]);
                const double hp = double(Byte(image.pixels[i])) - (prev + next) * .5;
                sum += hp;
                sumSquares += hp * hp;
                ++count;
            }
        }
        EXPECT_GT(count, 100U);
        const auto n = double((std::max)(count, std::size_t{1}));
        return std::sqrt((std::max)(0., sumSquares / n - (sum / n) * (sum / n)));
    };
    std::optional<gpu_runtime::LedgerSnapshot> warmed;
    const auto temporalHandles = [&] { return TemporalResources(gpu); };
    auto handles = temporalHandles();
    auto last = first.Unwrap();
    std::array<rhi::TextureHandle, 2> aoTextures{};
    for (int i = 0; i < 12; ++i) {
        auto result = Read({view}, false, "SceneGTAO", 0, 1);
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        last = std::move(result).Unwrap();
        gpu.CollectRetired();
        const auto ledger = gpu.CaptureLedgerSnapshot();
        if (i == 2 || i == 3)
            aoTextures[i % 2] = last.sampledTexture;
        if (i == 3) {
            warmed = ledger;
            handles = temporalHandles();
            EXPECT_FALSE(handles.empty());
        }
        if (i > 3) {
            EXPECT_EQ(ledger.runtimeAllocationLiveCount, warmed->runtimeAllocationLiveCount);
            EXPECT_EQ(ledger.descriptorLiveCount, warmed->descriptorLiveCount);
            EXPECT_EQ(temporalHandles(), handles);
            EXPECT_EQ(last.sampledTexture, aoTextures[i % 2]);
        }
    }
    const auto singleNoise = noise(first.Unwrap());
    const auto stableNoise = noise(last);
    std::printf("[GTAO temporal] contact high-pass sigma=%g -> %g levels\n", singleNoise,
                stableNoise);
    EXPECT_GT(singleNoise, 0.0);
    EXPECT_LE(stableNoise, .65 * singleNoise);
    std::vector<std::uint8_t> aoPixels;
    aoPixels.reserve(last.pixels.size());
    for (const auto& p : last.pixels)
        aoPixels.push_back(static_cast<std::uint8_t>(Byte(p)));
    ASSERT_NO_FATAL_FAILURE(
        WriteTemporalEvidence("gtao_temporal.r8", std::as_bytes(std::span{aoPixels})));

    // More than 5% along view Z: comparing current and previous linear Z directly rejects
    // the whole receiver. A correctly reprojected view still differs from its space-only result.
    const auto axis = math::Normalize(camera.cameraPosition - float3{.35F, 0, 0});
    view.camera = render_runtime::ViewExternalCamera{
        Camera(false, extent, camera.cameraPosition + axis * .4F, {.35F, 0, 0})};
    const auto moved = Read({view}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(moved.IsOk()) << FormatError(moved.GetError());
    view.exposureContext.cameraCut = true;
    const auto reset = Read({view}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(reset.IsOk()) << FormatError(reset.GetError());
    EXPECT_NE(moved.Unwrap().pixels, reset.Unwrap().pixels);

    view.exposureContext.cameraCut = false;
    scene_->world.TryGetComponent<scene::MeshRenderer>(wall)->visible = false;
    const auto exposed = Read({view}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(exposed.IsOk()) << FormatError(exposed.GetError());
    const auto darkest = (std::ranges::min)(exposed.Unwrap().pixels | std::views::transform(Byte));
    EXPECT_GE(darkest, 253U);
    const auto activeHistories = [&] {
        return std::ranges::count_if(temporalHandles(), [](const auto& key) {
            return std::get<0>(key).ends_with("_history");
        });
    };
    EXPECT_EQ(activeHistories(), 4);
    auto second = view;
    second.outputId.value = "gtao.aux";
    second.extent = {67, 59};
    const auto twoViews = Read({view, second}, false, "SceneGTAO", 0, 2);
    ASSERT_TRUE(twoViews.IsOk()) << FormatError(twoViews.GetError());
    EXPECT_EQ(activeHistories(), 8);
    const auto abortedDetach = Read({view}, true, "SceneGTAO", 0, 1);
    ASSERT_TRUE(abortedDetach.IsErr());
    EXPECT_EQ(abortedDetach.GetError().Code(), ErrorCode::OperationCancelled);
    gpu.CollectRetired();
    EXPECT_EQ(activeHistories(), 8);
    view.extent = {131, 109};
    const auto resized = Read({view}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(resized.IsOk()) << FormatError(resized.GetError());
    gpu.CollectRetired();
    EXPECT_EQ(activeHistories(), 4);
    const auto expectNoMotion = [](const frame_graph::Builder& builder) {
        EXPECT_EQ(std::ranges::count_if(
                      builder.GetDeclarations(),
                      [](const auto& pass) { return pass.name.starts_with("motion_"); }),
                  0);
    };
    Environment().aoEnabled = false;
    const auto disabled = Read({view}, false, {}, 0, 0, false, expectNoMotion);
    ASSERT_TRUE(disabled.IsOk()) << FormatError(disabled.GetError());
    Environment().aoEnabled = true;
    Environment().aoIntensity = 0;
    const auto zeroIntensity = Read({view}, false, {}, 0, 0, false, expectNoMotion);
    ASSERT_TRUE(zeroIntensity.IsOk()) << FormatError(zeroIntensity.GetError());
    gpu.CollectRetired();
    EXPECT_EQ(activeHistories(), 0);
    ASSERT_TRUE(scene_->Shutdown().IsOk());
    gpu.CollectRetired();
    EXPECT_TRUE(temporalHandles().empty());
}

class ForwardTemporalPerformance : public ForwardGtao {
  protected:
    auto GpuBasedValidation() const noexcept -> bool override { return false; }
};

TEST_F(ForwardTemporalPerformance, MotionAndTemporalAoAt1080p) {
    using namespace duct;
#if defined(_MSC_VER) && defined(_WIN32)
    char* value = nullptr;
    std::size_t length = 0;
    ASSERT_EQ(_dupenv_s(&value, &length, "DUCT_TEMPORAL_GPU_TIMING"), 0);
    const std::unique_ptr<char, decltype(&std::free)> enabled(value, &std::free);
    if (!enabled)
#else
    if (!std::getenv("DUCT_TEMPORAL_GPU_TIMING"))
#endif
        GTEST_SKIP() << "Set DUCT_TEMPORAL_GPU_TIMING for the 1080p timestamp fixture";
    ASSERT_TRUE(Prepare(255, true, {}, 0, true).IsOk());
    HideSeedMesh();
    Surface({0xa22c, 7}, "/timing/receiver.mesh", MakeQuadMesh(-3, 3, -3, 3));
    auto& context = setup_->context;
    ASSERT_TRUE(context.adapter.has_value());
    std::printf("[Temporal timing adapter] %s\n", context.adapter->name.c_str());
    const auto timer = app::GpuFrameTimer::Create(*context.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    constexpr render::Extent2D extent{1920, 1080};
    const auto camera = Camera(true, extent);
    const auto view = View(camera, extent);
    std::array<std::vector<double>, 2> samples;
    for (int i = 0; i < 24; ++i) {
        const auto result = RenderAndReadViewport(
            *context.platform, *context.device, context.primaryPresentationTarget, *scene_->runtime,
            *scene_->lifecycle, camera, {}, {view}, nullptr, {}, nullptr, {}, {}, 0.F,
            timer.Unwrap().get());
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        if (i < 4)
            continue;
        const auto& latest = timer.Unwrap()->Latest();
        ASSERT_EQ(latest.status, app::GpuTimingStatus::Ready);
        for (std::uint32_t passIndex = 0; passIndex < samples.size(); ++passIndex) {
            const auto pass = std::ranges::find(
                latest.passes,
                std::string(passIndex == 0 ? "motion_camera/" : "gtao_temporal/") +
                    view.outputId.value,
                &app::GpuPassTiming::name);
            ASSERT_NE(pass, latest.passes.end());
            samples[passIndex].push_back(pass->gpuNs / 1.0e6);
        }
    }
    for (auto& values : samples)
        std::ranges::sort(values);
    std::printf("[Temporal timing 1080p] MotionCamera P50=%.3f ms P95=%.3f ms; "
                "GtaoTemporal P50=%.3f ms P95=%.3f ms\n",
                .5 * (samples[0][9] + samples[0][10]), samples[0][18],
                .5 * (samples[1][9] + samples[1][10]), samples[1][18]);
}

TEST_F(ForwardTaa, CasConsumesResolvedColorWithoutFeedingItBack) {
    using namespace duct;
    namespace fg = frame_graph;
    ASSERT_TRUE(Prepare(255, false, {.78F, .78F, .78F}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    Surface({0xa33d, 1}, "/cas/diagonal.mesh", MakeQuadMesh(-.53F, .53F, -.60F, .60F),
            {.position = {.10F, .09F, 0}, .rotation = math::Quat::FromEuler(0, 0, .37F)});
    constexpr render::Extent2D extent{173, 127};
    auto view = LitView(Camera(false, extent), extent);
    view.clearColor = {.22F, .22F, .22F, 1.F};
    auto& runtime = *scene_->runtime;
    runtime.SetTemporalAntiAliasing({config::AntiAliasingMode::TAA, 0.F, 0.F});
    for (int i = 0; i < 12; ++i) {
        const auto frame =
            Read({view}, false, "ResolvedSceneColor", 0, {}, {}, [](const fg::Builder& builder) {
                EXPECT_FALSE(std::ranges::any_of(builder.GetDeclarations(), [](const auto& pass) {
                    return pass.name.starts_with("cas_sharpen/");
                }));
            });
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    }
    runtime.SetTemporalAntiAliasing({config::AntiAliasingMode::TAA, .50F, 0.F});
    const auto graph = [&](const fg::Builder& builder) {
        const auto& passes = builder.GetDeclarations();
        const auto resolve = std::ranges::find(passes, "taa_resolve/taa.fixture",
                                               &fg::Builder::PassDeclaration::name);
        const auto cas = std::ranges::find(passes, "cas_sharpen/taa.fixture",
                                           &fg::Builder::PassDeclaration::name);
        const auto tonemap =
            std::ranges::find(passes, "tonemap/taa.fixture", &fg::Builder::PassDeclaration::name);
        ASSERT_NE(resolve, passes.end());
        ASSERT_NE(cas, passes.end());
        ASSERT_NE(tonemap, passes.end());
        EXPECT_LT(resolve, cas);
        EXPECT_LT(cas, tonemap);
        ASSERT_EQ(cas->uses.size(), 2U);
        EXPECT_EQ(builder.FindResourceDeclarationFor(cas->uses[0].resource)->name,
                  "ResolvedSceneColor");
        EXPECT_EQ(builder.FindResourceDeclarationFor(cas->uses[1].resource)->name,
                  "SharpenedSceneColor");
        EXPECT_TRUE(std::ranges::any_of(
            tonemap->uses, [&](const auto& use) { return use.resource == cas->uses[1].resource; }));
    };
    const auto sharpened = Read({view}, false, "ResolvedSceneColor", 0, {}, {}, graph);
    ASSERT_TRUE(sharpened.IsOk()) << FormatError(sharpened.GetError());
    ASSERT_NO_FATAL_FAILURE(WriteTemporalEvidence(
        "cas_tonemap.rgba8", std::as_bytes(std::span{sharpened.Unwrap().viewport.pixels})));
}

TEST_F(ForwardTaa, CasIncreasesLocalContrastWithinNeighborhoodBounds) {
    using namespace duct;
    namespace fg = frame_graph;
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    constexpr render::Extent2D extent{31, 23};
    constexpr auto usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    constexpr auto format = rhi::Format::R16G16B16A16_SFloat;
    const auto view = LitView(Camera(false, extent), extent);
    auto& gpu = *setup_->context.gpuRuntime;
    auto& device = gpu.GetDevice();
    const auto source = gpu.CreateTexture(
        {.width = extent.width, .height = extent.height, .format = format, .usage = usage});
    ASSERT_TRUE(source.IsOk()) << FormatError(source.GetError());
    postprocess::CasPass cas;
    // Exact FP16 input levels for a softened repeating edge. Keep the finite test region
    // separate from the corrupt/HDR texel.
    constexpr std::array<float, 10> levels{.25F, .375F, .40625F, .59375F, .625F,
                                           .75F, .625F, .59375F, .40625F, .375F};
    constexpr std::array<std::uint16_t, 10> half{0x3400, 0x3600, 0x3680, 0x38c0, 0x3900,
                                                 0x3a00, 0x3900, 0x38c0, 0x3680, 0x3600};
    const auto result = [&]() -> Result<Capture> {
        using Rgba16 = std::array<std::uint16_t, 4>;
        const Rgba16 grey{0x3800U, 0x3800U, 0x3800U, 0x3c00U};
        std::vector<Rgba16> pixels(extent.width * extent.height, grey);
        pixels[extent.width * 8 + 9] = {0x7e00U, 0x7c00U, 0x7bffU, 0x3c00U};
        for (std::size_t y = 12; y < extent.height; ++y)
            for (std::size_t x = 0; x < extent.width; ++x) {
                const auto value = half[x % half.size()];
                pixels[y * extent.width + x] = {value, value, value, 0x3c00U};
            }
        DUCT_TRY_ASSIGN(auto upload,
                        gpu.UploadTexture2D({.dst = source.Unwrap(),
                                             .width = extent.width,
                                             .height = extent.height,
                                             .format = format,
                                             .data = std::as_bytes(std::span{pixels})}));
        DUCT_TRY(gpu.ConsumeUpload(upload));
        const auto append = [&](fg::Graph& graph) -> Result<void> {
            auto color = *scene_->runtime->GetPublishedSceneColor(view.outputId);
            color.texture.resource = graph.GetBuilder().ImportTexture(
                "CasHdrFixture", source.Unwrap(),
                {.width = extent.width,
                 .height = extent.height,
                 .usage = usage,
                 .format = format,
                 .initialState = rhi::ResourceState::ShaderRead,
                 .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                 .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                 .outputKind = fg::FrameOutputKind::Offscreen,
                 .outputPolicy = fg::FrameOutputPolicy::SameFrame});
            DUCT_TRY_ASSIGN(const auto frame, device.GetFrameResourceContext());
            DUCT_TRY_ASSIGN([[maybe_unused]] const auto sharpened,
                            cas.Append(gpu, *scene_->shaderLibrary, graph, color, frame, 1.F));
            return Result<void>::Ok();
        };
        return Read({view}, false, "SharpenedSceneColor", 0, {}, {}, {}, append);
    }();
    device.WaitIdle();
    const auto token =
        device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics, "cas_fixture_shutdown");
    ASSERT_TRUE(token.IsOk()) << FormatError(token.GetError());
    EXPECT_TRUE(cas.Destroy(gpu, token.Unwrap()).IsOk());
    EXPECT_TRUE(gpu.RetireTexture(source.Unwrap(), token.Unwrap()).IsOk());
    gpu.CollectRetired();
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    for (const auto& pixel : result.Unwrap().pixels)
        for (float channel : pixel.Color()) {
            EXPECT_TRUE(std::isfinite(channel));
            EXPECT_GE(channel, 0.F);
            EXPECT_LE(channel, 65000.F);
        }
    EXPECT_EQ(result.Unwrap().pixels.front().Color(), (std::array{.5F, .5F, .5F}));
    constexpr std::size_t row = 17 * extent.width;
    double before = 0, after = 0;
    for (std::size_t x = 1; x <= 20; ++x) {
        const float value = result.Unwrap().pixels[row + x].Color()[0];
        const float neighbor = result.Unwrap().pixels[row + x + 1].Color()[0];
        const float d = levels[(x - 1) % levels.size()];
        const float e = levels[x % levels.size()];
        const float f = levels[(x + 1) % levels.size()];
        EXPECT_GE(value, (std::min)({d, e, f}) - .001F);
        EXPECT_LE(value, (std::max)({d, e, f}) + .001F);
        before += (e - f) * (e - f);
        after += (value - neighbor) * (value - neighbor);
    }
    std::printf("[CAS edge] resolved=%g sharpened=%g\n", before, after);
    EXPECT_GT(after, before * 1.04);
}

TEST_F(ForwardTaa, MaterialMipBiasDoesNotLeakIntoOtherViewsAndReleasesOnDisable) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    const auto mesh =
        Surface({0xa33e, 1}, "/mip-bias/quad.mesh", MakeQuadMesh(-.48F, .48F, -.48F, .48F));
    constexpr AssetId textureId{0xa33e, 2}, materialId{0xa33e, 3};
    std::vector<std::byte> pixels;
    for (std::uint32_t side = 64; side >= 1; side /= 2) {
        const std::array color =
            side == 64 ? std::array{std::byte{255}, std::byte{0}, std::byte{0}, std::byte{255}}
                       : std::array{std::byte{0}, std::byte{255}, std::byte{0}, std::byte{255}};
        for (std::uint32_t i = 0; i < side * side; ++i)
            pixels.insert(pixels.end(), color.begin(), color.end());
    }
    ASSERT_TRUE(scene_->resources
                    .RegisterLoaded(
                        "/mip-bias/steps.texture",
                        resource::TextureResource(64, 64, resource::TextureFormat::R8G8B8A8_SRGB,
                                                  std::move(pixels), 7))
                    .IsOk());
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(textureId, "/mip-bias/steps.texture",
                                   resource::Traits<resource::TextureResource>::GetTypeHash())
                    .IsOk());
    resource::MaterialTextureSlots maps;
    maps.emissiveMap.texture.assetId = textureId;
    maps.emissiveMap.sampling.sampler.minFilter = resource::TextureMinFilter::NearestMipmapNearest;
    maps.emissiveMap.sampling.sampler.magFilter = resource::TextureFilter::Nearest;
    ASSERT_TRUE(
        scene_->resources
            .RegisterLoaded("/mip-bias/material",
                            MaterialResource({0, 0, 0, 1}, 0, 1, 1, {1, 1, 1}, maps,
                                             resource::MaterialAlphaMode::Opaque, .5F, false))
            .IsOk());
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(materialId, "/mip-bias/material",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    scene_->world.TryGetComponent<scene::MeshRenderer>(mesh)->materials = {{materialId}};
    constexpr render::Extent2D extent{96, 96};
    auto lit = LitView(Camera(false, extent), extent);
    auto capture = lit;
    capture.outputId.value = "taa.capture";
    capture.captureReflectionRadiance = true;
    auto& runtime = *scene_->runtime;
    auto& gpu = *setup_->context.gpuRuntime;
    const auto sample = [&](std::vector<render_runtime::ViewRequest> views) {
        const auto frame = Read(std::move(views), false, "SceneColor");
        EXPECT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        if (frame.IsErr())
            return std::array{0.F, 0.F, 0.F};
        return frame.Unwrap().pixels[(extent.height / 2) * extent.width + extent.width / 2].Color();
    };
    const auto samplers = [&]() {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> ids;
        for (const auto& allocation : gpu.CaptureLeakReport().poolAllocations)
            if (allocation.debugName == "material_texture_sampler")
                ids.emplace_back(allocation.handleIndex, allocation.handleGeneration);
        std::ranges::sort(ids);
        return ids;
    };
    const auto off = sample({lit, capture});
    // Populate both frame slots before checking that a bank switch does not upload rows.
    EXPECT_EQ(sample({lit, capture}), off);
    const auto rowCopies = gpu.CaptureLedgerSnapshot().indexedMaterialRowCopies;
    const auto stagedBefore = gpu.CaptureUploadSubmissionDiagnostics().stagingCopyBytes;
    runtime.SetTemporalAntiAliasing({config::AntiAliasingMode::TAA, .5F, -.5F});
    const auto biased = sample({lit, capture});
    const auto unbiasedCapture = sample({capture, lit});
    EXPECT_EQ(gpu.CaptureLedgerSnapshot().indexedMaterialRowCopies, rowCopies);
    EXPECT_EQ(gpu.CaptureUploadSubmissionDiagnostics().stagingCopyBytes, stagedBefore);
    std::printf("[Mip bias] Off RGB=%.3f %.3f %.3f TAA RGB=%.3f %.3f %.3f\n", off[0], off[1],
                off[2], biased[0], biased[1], biased[2]);
    EXPECT_GT(off[1], .9F);
    EXPECT_GT(biased[0], .9F);
    EXPECT_LT(biased[1], .1F);
    EXPECT_EQ(unbiasedCapture, off);
    const auto warmed = samplers();
    ASSERT_GE(warmed.size(), 2U);
    for (int i = 0; i < 5; ++i) {
        EXPECT_EQ(sample({lit, capture}), biased);
        EXPECT_EQ(samplers(), warmed);
    }
    runtime.SetTemporalAntiAliasing({});
    EXPECT_EQ(sample({lit, capture}), off);
    EXPECT_EQ(gpu.CaptureLedgerSnapshot().indexedMaterialRowCopies, rowCopies);
    EXPECT_EQ(gpu.CaptureUploadSubmissionDiagnostics().stagingCopyBytes, stagedBefore);
    gpu.CollectRetired();
    EXPECT_LT(samplers().size(), warmed.size());
    ASSERT_TRUE(scene_->Shutdown().IsOk());
    gpu.CollectRetired();
    EXPECT_TRUE(samplers().empty());
}

TEST_F(ForwardTaa, ResolvesJitteredSilhouetteAndKeepsMotionUnjittered) {
    using namespace duct;
    namespace fg = frame_graph;
    ASSERT_TRUE(Prepare(255, false, {2, 2, 2}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    const auto rotation = math::Quat::FromEuler(0, 0, .37F);
    const auto mesh =
        Surface({0xa22d, 1}, "/taa/diagonal.mesh", MakeQuadMesh(-.48F, .48F, -.63F, .63F),
                {.position = {.13F, .09F, 0}, .rotation = rotation});
    constexpr render::Extent2D extent{173, 127};
    auto view = LitView(Camera(false, extent), extent);
    const auto off = Read({view}, false, "SceneColor");
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    const auto edgeEnergy = [](const ViewportReadback& image) {
        double sum = 0;
        for (std::uint32_t y = 2; y + 2 < extent.height; ++y)
            for (std::uint32_t x = 2; x + 2 < extent.width; ++x) {
                const double c = ReadPixel(image, x, y).r;
                const double dx =
                    ReadPixel(image, x - 1, y).r + ReadPixel(image, x + 1, y).r - 2 * c;
                const double dy =
                    ReadPixel(image, x, y - 1).r + ReadPixel(image, x, y + 1).r - 2 * c;
                sum += dx * dx + dy * dy;
            }
        return sum;
    };
    scene_->runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA,
                                              .taaSharpness = 0.F,
                                              .textureMipBias = 0.F});
    Environment().bloomEnabled = true;
    Environment().bloomIntensity = 0.001F;
    Environment().exposureMode = scene::ExposureMode::Auto;
    const auto checkOrder = [&](const fg::Builder& builder) {
        const auto& passes = builder.GetDeclarations();
        const auto find = [&](std::string_view prefix) {
            return std::ranges::find_if(passes, [&](const auto& pass) {
                return pass.name.starts_with(prefix) && pass.name.ends_with(view.outputId.value);
            });
        };
        const auto scene = find("scene_color/");
        const auto resolve = find("taa_resolve/");
        const auto exposure = find("exposure_histogram/");
        const auto bloom =
            std::ranges::find(passes, "bloom_prefilter/" + view.outputId.value + "/0",
                              &fg::Builder::PassDeclaration::name);
        const auto tonemap = find("tonemap/");
        ASSERT_NE(resolve, passes.end());
        ASSERT_NE(exposure, passes.end());
        ASSERT_NE(bloom, passes.end());
        ASSERT_NE(tonemap, passes.end());
        EXPECT_LT(scene, resolve);
        EXPECT_LT(resolve, exposure);
        EXPECT_LT(resolve, bloom);
        EXPECT_LT(resolve, tonemap);
        const auto& resources = builder.GetResourceDeclarations();
        const auto resolved = std::ranges::find(resources, "ResolvedSceneColor",
                                                &fg::Builder::ResourceDeclaration::name);
        ASSERT_NE(resolved, resources.end());
        for (const auto consumer : {exposure, bloom, tonemap})
            EXPECT_TRUE(std::ranges::any_of(
                consumer->uses, [&](const auto& use) { return use.resource == resolved->handle; }));
    };
    const auto combined = Read({view}, false, "SceneMotion", 0, 1, false, checkOrder);
    ASSERT_TRUE(combined.IsOk()) << FormatError(combined.GetError());
    Environment().bloomEnabled = false;
    Environment().exposureMode = scene::ExposureMode::Manual;
    view.exposureContext.cameraCut = true;
    const auto start = Read({view}, false, "SceneMotion");
    ASSERT_TRUE(start.IsOk()) << FormatError(start.GetError());
    view.exposureContext.cameraCut = false;
    auto image = start.Unwrap().viewport;
    float maxMotion = 0.0F;
    for (int i = 0; i < 12; ++i) {
        const auto frame = Read({view}, false, "SceneMotion", 0, 1, false);
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        for (const auto& pixel : frame.Unwrap().pixels) {
            const auto vx = std::bit_cast<float>(pixel.depth);
            ASSERT_TRUE(std::isfinite(vx) && std::isfinite(pixel.green));
            maxMotion = (std::max)({maxMotion, std::abs(vx), std::abs(pixel.green)});
        }
        image = frame.Unwrap().viewport;
    }
    const double baseline = edgeEnergy(off.Unwrap().viewport);
    const double stable = edgeEnergy(image);
    EXPECT_GT(baseline, 0.0);
    EXPECT_LT(stable, .85 * baseline);
    EXPECT_LE(maxMotion, 2e-3F);
    std::printf("[TAA edge] off=%.9g stable=%.9g max stationary velocity=%.9g UV\n", baseline,
                stable, maxMotion);
    ASSERT_NO_FATAL_FAILURE(
        WriteTemporalEvidence("taa_tonemap.rgba8", std::as_bytes(std::span{image.pixels})));

    ASSERT_TRUE(
        scene_->scene.SetTransform(mesh, {.position = {-.61F, -.24F, 0}, .rotation = rotation})
            .IsOk());
    view.camera = render_runtime::ViewExternalCamera{
        Camera(false, extent, {.15F, -.16F, 3}, {-.07F, .04F, 0})};
    const auto motion = Read({view}, false, "ResolvedSceneColor", 0, 1, true);
    ASSERT_TRUE(motion.IsOk()) << FormatError(motion.GetError());
    view.exposureContext.cameraCut = true;
    const auto raw = Read({view}, false, "SceneColor");
    ASSERT_TRUE(raw.IsOk()) << FormatError(raw.GetError());
    const auto cut = Read({view}, false, "ResolvedSceneColor");
    ASSERT_TRUE(cut.IsOk()) << FormatError(cut.GetError());
    EXPECT_EQ(cut.Unwrap().pixels, raw.Unwrap().pixels);
    std::size_t disoccluded = 0;
    for (std::uint32_t y = 2; y + 2 < extent.height; ++y) {
        for (std::uint32_t x = 2; x + 2 < extent.width; ++x) {
            const auto i = y * extent.width + x;
            if (ReadPixel(image, x, y).r < 220)
                continue;
            bool background = true;
            for (int dy = -2; dy <= 2; ++dy)
                for (int dx = -2; dx <= 2; ++dx)
                    background &=
                        (cut.Unwrap().pixels[i + dy * extent.width + dx].normal >> 24U) == 0;
            if (background) {
                ++disoccluded;
                EXPECT_NEAR(motion.Unwrap().pixels[i].Color()[0], 0.0F, 0.002F);
            }
        }
    }
    EXPECT_GT(disoccluded, 500U);
}

TEST_F(ForwardTaa, RetiredFullHdSlotsKeepFixedShadowAttachmentsAcrossResize) {
    using namespace duct;
    namespace fg = frame_graph;
    ASSERT_TRUE(Prepare(255, true, {}, 0, true).IsOk());
    scene_->world.ForEachEntityWith<scene::DirectionalLight>(
        [](auto, auto& light) { light.castsShadow = true; });
    auto& environment = Environment();
    environment.aoEnabled = true;
    environment.bloomEnabled = true;
    scene_->runtime->SetTemporalAntiAliasing(
        {.antiAliasing = config::AntiAliasingMode::TAA, .taaSharpness = .3F});
    auto& context = setup_->context;
    const auto timer = app::GpuFrameTimer::Create(*context.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    struct Slot {
        rhi::TextureHandle shadow;
        rhi::TextureHandle taa;
    };
    std::array<Slot, 2> slots{};
    const std::array extents{render::Extent2D{1920, 1080}, render::Extent2D{1600, 900},
                             render::Extent2D{1920, 1080}};
    for (std::size_t phase = 0; phase < extents.size(); ++phase) {
        const auto extent = extents[phase];
        const auto camera = Camera(true, extent);
        const auto view = LitView(camera, extent);
        for (unsigned frame = 0; frame < 6; ++frame) {
            fg::ResourceHandle shadow = fg::kInvalidResourceHandle,
                               taa = fg::kInvalidResourceHandle;
            const auto begin = std::chrono::steady_clock::now();
            const auto capture = RenderAndReadViewport(
                *context.platform, *context.device, context.primaryPresentationTarget,
                *scene_->runtime, *scene_->lifecycle, camera, {}, {view}, nullptr, {}, nullptr, {},
                [&](fg::Graph& graph) -> Result<void> {
                    for (const auto& record : graph.GetBuilder().GetResourceDeclarations()) {
                        if (record.name == "shadow_map_cascade_0")
                            shadow = record.handle;
                        if (record.name == "ResolvedSceneColor")
                            taa = record.handle;
                    }
                    return Result<void>::Ok();
                },
                0.F, timer.Unwrap().get(),
                [&](const fg::Physicalization& physical, rhi::FrameResourceContext frameContext) {
                    ASSERT_LT(frameContext.frameSlot, slots.size());
                    ASSERT_TRUE(physical.textureHandles.contains(shadow));
                    ASSERT_TRUE(physical.textureHandles.contains(taa));
                    auto& slot = slots[frameContext.frameSlot];
                    const auto newShadow = physical.textureHandles.at(shadow);
                    const auto newTaa = physical.textureHandles.at(taa);
                    if (phase != 0 && slot.shadow.IsValid())
                        EXPECT_EQ(newShadow, slot.shadow);
                    if (phase != 0 && frame < slots.size())
                        EXPECT_NE(newTaa, slot.taa);
                    if (frame >= 4)
                        EXPECT_EQ(newTaa, slot.taa);
                    const auto info = context.device->GetTextureInfo(newTaa);
                    ASSERT_TRUE(info.IsOk());
                    EXPECT_EQ(info.Unwrap().width, extent.width);
                    EXPECT_EQ(info.Unwrap().height, extent.height);
                    slot = {newShadow, newTaa};
                });
            ASSERT_TRUE(capture.IsOk()) << FormatError(capture.GetError());
            const auto memory = scene_->runtime->GetFrameDiagnostics().transientMemory;
            ASSERT_TRUE(memory.has_value());
            const auto wallMs =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin)
                    .count();
            const auto& timing = timer.Unwrap()->Latest();
            std::printf("[Packed resize] phase=%zu frame=%u rebuild=%zu nativeRequirements=%zu "
                        "fresh=%llu reused=%llu retiring=%llu wallMs=%.3f gpuMs=%.3f\n",
                        phase, frame, memory->planRebuildCount, memory->nativeRequirementQueryCount,
                        static_cast<unsigned long long>(memory->freshBlockBytes),
                        static_cast<unsigned long long>(memory->reusedBlockBytes),
                        static_cast<unsigned long long>(memory->retiringBlockBytes), wallMs,
                        timing.status == app::GpuTimingStatus::Ready ? timing.frameGpuNs / 1.0e6
                                                                     : -1.0);
            if (frame >= 4) {
                EXPECT_EQ(memory->planRebuildCount, 0U);
                EXPECT_EQ(memory->nativeRequirementQueryCount, 0U);
                EXPECT_EQ(memory->planCacheHitCount, 1U);
                EXPECT_EQ(memory->freshBlockBytes, 0U);
            }
        }
    }
    ASSERT_TRUE(scene_->Shutdown().IsOk());
    context.gpuRuntime->CollectRetired();
    EXPECT_TRUE(context.device->CaptureResourceLeakReport().backingResources.empty());
    EXPECT_TRUE(context.gpuRuntime->CaptureLeakReport().poolAllocations.empty());
}

TEST_F(ForwardTaa, HistoryAndFrameSlotsSurviveAbortResizeAndViewRemoval) {
    using namespace duct;
    namespace fg = frame_graph;
    ASSERT_TRUE(Prepare(255, false, {1, 1, 1}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    scene_->runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA,
                                              .taaSharpness = 0.F,
                                              .textureMipBias = 0.F});
    constexpr render::Extent2D extent{119, 101};
    auto view = LitView(Camera(true, extent), extent);
    auto second = view;
    second.outputId.value = "taa.other";
    second.extent = {79, 59};
    auto& gpu = *setup_->context.gpuRuntime;
    auto read = [&](bool abort = false) {
        return Read({view, second}, abort, "ResolvedSceneColor");
    };
    std::array<rhi::TextureHandle, 2> textures{};
    decltype(TaaResources()) warmed;
    for (std::uint32_t i = 0; i < 10; ++i) {
        auto frame = read();
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        if (i == 2 || i == 3)
            textures[i % 2] = frame.Unwrap().sampledTexture;
        if (i == 3)
            warmed = TaaResources();
        if (i > 3) {
            EXPECT_EQ(warmed, TaaResources());
            EXPECT_EQ(textures[i % 2], frame.Unwrap().sampledTexture);
        }
    }
    EXPECT_EQ(warmed.size(), 12U); // Per view: two image pages, two uniform/group pairs.
    const auto previous = [&](const fg::Builder& builder) -> rhi::TextureHandle {
        const auto& passes = builder.GetDeclarations();
        const auto resolve = std::ranges::find(passes, "taa_resolve/taa.fixture",
                                               &fg::Builder::PassDeclaration::name);
        if (resolve == passes.end())
            return {};
        for (const auto& access : resolve->uses) {
            const auto* entry = builder.FindResourceDeclarationFor(access.resource);
            if (entry && entry->kind == fg::ResourceKind::HistoryTexture &&
                access.intent == fg::FrameAccessIntent::Read)
                return entry->texture;
        }
        return {};
    };
    rhi::TextureHandle before;
    const auto aborted = Read({view, second}, true, "ResolvedSceneColor", 0, {}, {},
                              [&](const fg::Builder& b) { before = previous(b); });
    ASSERT_TRUE(aborted.IsErr());
    EXPECT_EQ(aborted.GetError().Code(), ErrorCode::OperationCancelled);
    ASSERT_TRUE(before.IsValid());
    auto resized = view;
    resized.extent = {137, 103};
    const auto checkSeed = [&](const fg::Builder& builder) {
        EXPECT_FALSE(previous(builder).IsValid());
    };
    const auto abortedResize = Read({resized}, true, "ResolvedSceneColor", 0, {}, {}, checkSeed);
    ASSERT_TRUE(abortedResize.IsErr());
    EXPECT_EQ(abortedResize.GetError().Code(), ErrorCode::OperationCancelled);
    const auto recovered = Read({view, second}, false, "ResolvedSceneColor", 0, {}, {},
                                [&](const fg::Builder& b) { EXPECT_EQ(previous(b), before); });
    ASSERT_TRUE(recovered.IsOk()) << FormatError(recovered.GetError());
    gpu.CollectRetired();
    EXPECT_EQ(TaaResources(), warmed);

    const auto sizeChange = Read({resized}, false, "ResolvedSceneColor", 0, {}, {}, checkSeed);
    ASSERT_TRUE(sizeChange.IsOk()) << FormatError(sizeChange.GetError());
    gpu.CollectRetired();
    EXPECT_EQ(TaaResources().size(), 6U);
    scene_->runtime->SetTemporalAntiAliasing({});
    const auto off = Read({resized}, false, "SceneColor");
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    gpu.CollectRetired();
    EXPECT_TRUE(TaaResources().empty());
    scene_->runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA,
                                              .taaSharpness = 0.F,
                                              .textureMipBias = 0.F});
    const auto enabled = Read({resized}, false, "ResolvedSceneColor", 0, {}, {}, checkSeed);
    ASSERT_TRUE(enabled.IsOk()) << FormatError(enabled.GetError());
    ASSERT_TRUE(scene_->Shutdown().IsOk());
    gpu.CollectRetired();
    EXPECT_TRUE(TaaResources().empty());
}

TEST_F(ForwardTaa, AbortedCameraCutDoesNotResurrectTaaOrGtaoHistory) {
    using namespace duct;
    namespace fg = frame_graph;
    ASSERT_TRUE(Prepare(255, false, {1, 1, 1}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    constexpr render::Extent2D extent{119, 101};
    auto view = LitView(Camera(true, extent), extent);
    scene_->runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA});
    const auto draw = [&](bool abort, bool warm) {
        return Read(
            {view}, abort, "ResolvedSceneColor", 0, 1, false, [&](const fg::Builder& builder) {
                for (const auto* name : {"taa_resolve/taa.fixture", "gtao_temporal/taa.fixture"}) {
                    const auto& passes = builder.GetDeclarations();
                    const auto pass =
                        std::ranges::find(passes, name, &fg::Builder::PassDeclaration::name);
                    ASSERT_NE(pass, passes.end());
                    const auto reads = std::ranges::count_if(pass->uses, [&](const auto& use) {
                        return use.intent == fg::FrameAccessIntent::Read &&
                               builder.FindResourceDeclarationFor(use.resource)->kind ==
                                   fg::ResourceKind::HistoryTexture;
                    });
                    EXPECT_EQ(reads, warm ? (name[0] == 't' ? 1 : 2) : 0) << name;
                }
            });
    };
    auto seed = draw(false, false);
    ASSERT_TRUE(seed.IsOk()) << FormatError(seed.GetError());
    auto warm = draw(false, true);
    ASSERT_TRUE(warm.IsOk()) << FormatError(warm.GetError());
    view.exposureContext.cameraCut = true;
    auto cut = draw(true, false);
    ASSERT_TRUE(cut.IsErr());
    EXPECT_EQ(cut.GetError().Code(), ErrorCode::OperationCancelled);
    view.exposureContext.cameraCut = false;
    auto cold = draw(false, false);
    ASSERT_TRUE(cold.IsOk()) << FormatError(cold.GetError());
    EXPECT_EQ(cold.Unwrap().pixels, seed.Unwrap().pixels);
    auto recovered = draw(false, true);
    ASSERT_TRUE(recovered.IsOk()) << FormatError(recovered.GetError());

    // Cut with TAA briefly disabled: no resolve runs to observe the cut in this frame.
    scene_->runtime->SetTemporalAntiAliasing({});
    view.exposureContext.cameraCut = true;
    auto cutWhileOff = Read({view}, true, "SceneColor", 0, 1, false);
    ASSERT_TRUE(cutWhileOff.IsErr());
    EXPECT_EQ(cutWhileOff.GetError().Code(), ErrorCode::OperationCancelled);
    scene_->runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA});
    view.exposureContext.cameraCut = false;
    auto reenabled = draw(false, false);
    ASSERT_TRUE(reenabled.IsOk()) << FormatError(reenabled.GetError());
    EXPECT_EQ(reenabled.Unwrap().pixels, seed.Unwrap().pixels);
}

TEST_F(ForwardTaa, CasReusesFrameResourcesAndRetiresOnSharpnessChanges) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, false, {.4F, .4F, .4F}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    constexpr render::Extent2D extent{111, 83};
    auto view = LitView(Camera(true, extent), extent);
    auto& runtime = *scene_->runtime;
    auto& gpu = *setup_->context.gpuRuntime;
    const config::TemporalAntiAliasingConfig enabled{config::AntiAliasingMode::TAA, .5F, -.5F};
    runtime.SetTemporalAntiAliasing(enabled);
    std::array<rhi::TextureHandle, 2> transient{};
    decltype(TaaResources()) taa, cas;
    for (std::size_t i = 0; i < 8; ++i) {
        const auto frame = Read({view}, false, "SharpenedSceneColor");
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        if (i == 2 || i == 3)
            transient[i % 2] = frame.Unwrap().sampledTexture;
        if (i == 3) {
            taa = TaaResources();
            cas = TaaResources("cas_sharpen");
            ASSERT_EQ(taa.size(), 6U);
            ASSERT_EQ(cas.size(), 4U);
        }
        if (i > 3) {
            EXPECT_EQ(taa, TaaResources());
            EXPECT_EQ(cas, TaaResources("cas_sharpen"));
            EXPECT_EQ(transient[i % 2], frame.Unwrap().sampledTexture);
        }
    }
    view.extent = {127, 95};
    const auto resized = Read({view}, false, "SharpenedSceneColor");
    ASSERT_TRUE(resized.IsOk()) << FormatError(resized.GetError());
    EXPECT_EQ(TaaResources("cas_sharpen"), cas);
    runtime.SetTemporalAntiAliasing({config::AntiAliasingMode::TAA, 0.F, -.5F});
    const auto soft = Read({view}, false, "ResolvedSceneColor");
    ASSERT_TRUE(soft.IsOk()) << FormatError(soft.GetError());
    gpu.CollectRetired();
    EXPECT_TRUE(TaaResources("cas_sharpen").empty());
    EXPECT_EQ(TaaResources().size(), taa.size());
    runtime.SetTemporalAntiAliasing(enabled);
    ASSERT_TRUE(Read({view}, false, "SharpenedSceneColor").IsOk());
    runtime.SetTemporalAntiAliasing({});
    const auto off = Read({view}, false, "SceneColor");
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    gpu.CollectRetired();
    EXPECT_TRUE(TaaResources().empty());
    EXPECT_TRUE(TaaResources("cas_sharpen").empty());
    ASSERT_TRUE(scene_->Shutdown().IsOk());
}

TEST_F(ForwardTaa, ResolveSanitizesNonFiniteAndOverRangeHdrBeforeFeedback) {
    using namespace duct;
    namespace fg = frame_graph;
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    constexpr render::Extent2D extent{31, 23};
    constexpr auto usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    constexpr auto format = rhi::Format::R16G16B16A16_SFloat;
    auto view = LitView(Camera(false, extent), extent);
    view.requestSceneMotionReadback = true; // The TAA pass is appended by the fixture.
    auto& gpu = *setup_->context.gpuRuntime;
    auto& device = gpu.GetDevice();
    auto source = gpu.CreateTexture(
        {.width = extent.width, .height = extent.height, .format = format, .usage = usage});
    ASSERT_TRUE(source.IsOk()) << FormatError(source.GetError());
    postprocess::TaaPass pass;
    constexpr std::size_t center = (extent.height / 2) * extent.width + extent.width / 2;
    const std::array<std::uint16_t, 4> grey{0x3400U, 0x3400U, 0x3400U, 0x3c00U};
    std::vector<std::array<std::uint16_t, 4>> pixels(extent.width * extent.height, grey);
    pixels[center] = {0x7e00U, 0x7c00U, 0x7bffU, 0x3c00U}; // qNaN, +Inf, 65504, 1.
    const auto result = [&]() -> Result<void> {
        const auto upload = [&]() -> Result<void> {
            DUCT_TRY_ASSIGN(auto uploaded,
                            gpu.UploadTexture2D({.dst = source.Unwrap(),
                                                 .width = extent.width,
                                                 .height = extent.height,
                                                 .format = format,
                                                 .data = std::as_bytes(std::span{pixels})}));
            return gpu.ConsumeUpload(uploaded);
        };
        DUCT_TRY(upload());
        const auto append = [&](fg::Graph& graph) -> Result<void> {
            auto& builder = graph.GetBuilder();
            const auto input = builder.ImportTexture(
                "TaaHdrFixture", source.Unwrap(),
                {.width = extent.width,
                 .height = extent.height,
                 .usage = usage,
                 .format = format,
                 .initialState = rhi::ResourceState::ShaderRead,
                 .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                 .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                 .outputKind = fg::FrameOutputKind::Offscreen,
                 .outputPolicy = fg::FrameOutputPolicy::SameFrame});
            auto color = *scene_->runtime->GetPublishedSceneColor(view.outputId);
            color.texture.resource = input;
            const auto depth = scene_->runtime->GetPublishedSceneDepth(view.outputId);
            const auto& resources = builder.GetResourceDeclarations();
            const auto motion = std::ranges::find(resources, "SceneMotion",
                                                  &fg::Builder::ResourceDeclaration::name);
            if (motion == resources.end())
                return Result<void>::Err(ErrorCode::InvalidState, "Missing TAA fixture motion",
                                         ErrorSubsystem::Rendering);
            DUCT_TRY_ASSIGN(const auto frame, device.GetFrameResourceContext());
            DUCT_TRY_ASSIGN([[maybe_unused]] const auto resolved,
                            pass.Append(gpu, *scene_->shaderLibrary, graph, color, *depth,
                                        motion->handle, frame, view.exposureContext));
            return Result<void>::Ok();
        };
        const auto capture = [&]() -> Result<Capture> {
            DUCT_TRY_ASSIGN(auto frame,
                            Read({view}, false, "ResolvedSceneColor", 0, {}, {}, {}, append));
            DUCT_TRY(pass.EndFrame(
                gpu, true, device.GraphicsRetirementToken(device.GetLastSubmittedGpuProgress())));
            return Result<Capture>::Ok(std::move(frame));
        };
        for (int i = 0; i < 3; ++i) {
            DUCT_TRY_ASSIGN(const auto frame, capture());
            for (const auto& pixel : frame.pixels)
                for (const auto channel : pixel.Color()) {
                    EXPECT_TRUE(std::isfinite(channel));
                    EXPECT_GE(channel, 0.0F);
                    EXPECT_LE(channel, 65000.0F);
                }
            EXPECT_EQ(frame.pixels[0].Color(), (std::array{0.25F, 0.25F, 0.25F}));
            if (i == 0)
                EXPECT_EQ(frame.pixels[center].Color(), (std::array{0.0F, 0.0F, 64992.0F}));
        }
        // Alternate a one-texel specular peak over the same HDR envelope.
        constexpr std::array<std::uint16_t, 4> dim{0x4800U, 0x4800U, 0x4800U, 0x3c00U};
        constexpr std::array<std::uint16_t, 4> bright{0x5400U, 0x5400U, 0x5400U, 0x3c00U};
        std::ranges::fill(pixels, dim);
        float low = 64.0F, high = 0.0F;
        for (int i = 0; i < 8; ++i) {
            view.exposureContext.cameraCut = i == 0;
            pixels[center] = i % 2 != 0 ? bright : dim;
            DUCT_TRY(upload());
            DUCT_TRY_ASSIGN(const auto frame, capture());
            const auto value = frame.pixels[center].Color()[0];
            low = (std::min)(low, value);
            high = (std::max)(high, value);
        }
        std::printf("[TAA HDR] 8..64 fixture peak resolves to %.5g..%.5g\n", low, high);
        EXPECT_GE(low, 7.99F);
        EXPECT_LE(high - low, (64.0F - 8.0F) * .5F);
        return Result<void>::Ok();
    }();
    device.WaitIdle();
    const auto token =
        device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics, "taa_fixture_shutdown");
    ASSERT_TRUE(token.IsOk()) << FormatError(token.GetError());
    EXPECT_TRUE(pass.Destroy(gpu, token.Unwrap()).IsOk());
    EXPECT_TRUE(gpu.RetireTexture(source.Unwrap(), token.Unwrap()).IsOk());
    gpu.CollectRetired();
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
}

TEST_F(ForwardTaa, DisplayGridKeepsItsColorAndNeverFeedsBloom) {
    using namespace duct;
    namespace fg = frame_graph;
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    constexpr render::Extent2D extent{129, 129};
    const auto camera = Camera(false, extent);
    auto view = LitView(camera, extent);
    // Keep the HDR scene black so any neighboring glow can only come from the grid.
    view.clearColor = {0, 0, 0, 1};
    auto& env = Environment();
    env.aoEnabled = false;
    env.exposureMode = scene::ExposureMode::Manual;
    env.manualEV = 4.F;
    env.bloomEnabled = false;
    auto grid = render_overlays::AnalyticGridPass::Create(
        {.device = setup_->context.device.get(), .shaderLibrary = &*scene_->shaderLibrary});
    ASSERT_TRUE(grid.IsOk()) << FormatError(grid.GetError());
    constexpr render_overlays::AnalyticGridColor ink{51.F / 255.F, 179.F / 255.F, 102.F / 255.F,
                                                     1.F};
    std::array configs{
        render_overlays::AnalyticGridViewConfig{view.outputId,
                                                {.visible = false,
                                                 .minorSpacing = .25F,
                                                 .lineWidthPixels = 2.F,
                                                 .plane = render_overlays::GridPlane::XY,
                                                 .halfExtent = 7.F,
                                                 .fadeStart = 5.F,
                                                 .minorColor = ink,
                                                 .majorColor = ink,
                                                 .axisUColor = ink,
                                                 .axisVColor = ink}}};
    ASSERT_TRUE(grid.Unwrap()->SetConfigs(configs).IsOk());
    ASSERT_TRUE(
        scene_->runtime->ConfigureOverlayPasses({.passes = {{.id = "grid", .pass = grid.Unwrap()}}})
            .IsOk());
    const auto draw = [&](bool visible, bool bloom) {
        configs.front().config.visible = visible;
        EXPECT_TRUE(grid.Unwrap()->SetConfigs(configs).IsOk());
        return Read({view}, false, {}, 0, 0, false, [&](const fg::Builder& builder) {
            const auto& passes = builder.GetDeclarations();
            const auto index = [&](std::string_view prefix) {
                return std::ranges::find_if(
                    passes, [&](const auto& pass) { return pass.name.starts_with(prefix); });
            };
            const auto tone = index("tonemap/");
            const auto gridPass = index("analytic_grid_overlay/");
            ASSERT_NE(tone, passes.end());
            EXPECT_EQ(gridPass != passes.end(), visible);
            if (visible)
                EXPECT_LT(tone, gridPass);
            const auto filter = index("bloom_prefilter/");
            EXPECT_EQ(filter != passes.end(), bloom);
            if (bloom)
                EXPECT_LT(filter, tone);
        });
    };
    const auto lowOff = draw(false, false);
    const auto low = draw(true, false);
    ASSERT_TRUE(lowOff.IsOk()) << FormatError(lowOff.GetError());
    ASSERT_TRUE(low.IsOk()) << FormatError(low.GetError());

    env.manualEV = -4.F;
    env.bloomEnabled = true;
    env.bloomThreshold = 0.F;
    env.bloomIntensity = 2.F;
    const auto highOff = draw(false, true);
    const auto high = draw(true, true);
    ASSERT_TRUE(highOff.IsOk()) << FormatError(highOff.GetError());
    ASSERT_TRUE(high.IsOk()) << FormatError(high.GetError());
    EXPECT_EQ(lowOff.Unwrap().viewport.pixels, highOff.Unwrap().viewport.pixels);
    EXPECT_EQ(low.Unwrap().viewport.pixels, high.Unwrap().viewport.pixels);

    std::size_t gridPixels = 0, darkNeighbors = 0;
    for (std::uint32_t y = 1; y + 2 < extent.height; ++y) {
        for (std::uint32_t x = 1; x + 2 < extent.width; ++x) {
            const auto pixel = ReadPixel(high.Unwrap().viewport, x, y);
            if (pixel.g != 179 || pixel.r != 51 || pixel.b != 102)
                continue;
            ++gridPixels;
            const auto neighbor = ReadPixel(low.Unwrap().viewport, x + 2, y + 2);
            if (neighbor.r != 0 || neighbor.g != 0 || neighbor.b != 0)
                continue;
            ++darkNeighbors;
            const auto bright = ReadPixel(high.Unwrap().viewport, x + 2, y + 2);
            EXPECT_EQ(bright.r | bright.g | bright.b, 0);
        }
    }
    EXPECT_GT(gridPixels, 100U);
    EXPECT_GT(darkNeighbors, 100U);
}

TEST_F(ForwardTaa, EditorOverlaysAndProbeViewsStayOnTheUnjitteredGrid) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, false, {.1F, .1F, .1F}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    const auto selected =
        Surface({0xa22d, 2}, "/taa/selected.mesh", MakeQuadMesh(-.37F, .37F, -.31F, .31F),
                {.position = {-.22F, .27F, 0}, .rotation = math::Quat::FromEuler(0, 0, .26F)});
    const auto hidden =
        Surface({0xa22d, 3}, "/taa/hidden.mesh", MakeQuadMesh(-.16F, .16F, -.17F, .17F),
                {.position = {.59F, .53F, 0}});
    Surface({0xa22d, 4}, "/taa/occluder.mesh", MakeQuadMesh(-.23F, .25F, -.22F, .29F),
            {.position = {.54F, .49F, .6F}});
    constexpr render::Extent2D extent{133, 101};
    const auto camera = Camera(true, extent, {.28F, .34F, 3.0F}, {.03F, -.11F, 0});
    auto view = LitView(camera, extent);
    view.objectMask.selectedSceneEntityIds = {scene_->scene.GetSceneId(selected).value(),
                                              scene_->scene.GetSceneId(hidden).value()};
    auto* device = setup_->context.device.get();
    const auto* shaders = &*scene_->shaderLibrary;
    auto grid =
        render_overlays::AnalyticGridPass::Create({.device = device, .shaderLibrary = shaders});
    auto outline = render_overlays::EditorSelectionOutlinePass::Create(
        {.device = device, .shaderLibrary = shaders});
    auto lines = render_overlays::WorldLinePass::Create(*device, *shaders);
    ASSERT_TRUE(grid.IsOk()) << FormatError(grid.GetError());
    ASSERT_TRUE(outline.IsOk()) << FormatError(outline.GetError());
    ASSERT_TRUE(lines.IsOk()) << FormatError(lines.GetError());
    const render_overlays::AnalyticGridColor green{0, .5F, 0, 1};
    const std::array gridConfigs{
        render_overlays::AnalyticGridViewConfig{view.outputId,
                                                {.minorSpacing = .19F,
                                                 .plane = render_overlays::GridPlane::XY,
                                                 .planeOffset = -.5F,
                                                 .minorColor = green,
                                                 .majorColor = green,
                                                 .axisUColor = green,
                                                 .axisVColor = green}}};
    ASSERT_TRUE(grid.Unwrap()->SetConfigs(gridConfigs).IsOk());
    ASSERT_TRUE(outline.Unwrap()
                    ->SetConfig({.visibleColor = {1, 0, 0, 1}, .occludedColor = {1, 0, 1, 1}})
                    .IsOk());
    const std::array lineConfigs{render_overlays::WorldLineViewConfig{
        .outputId = view.outputId,
        .segments = {{{0, 0, 1, 1}, {0, 0, 1, 1}, {.34F, -.19F, .38F}, {.64F, .16F, .40F}, 2.F}}}};
    ASSERT_TRUE(lines.Unwrap()->SetConfigs(lineConfigs).IsOk());
    const auto configured = scene_->runtime->ConfigureOverlayPasses(
        {.passes = {{.id = "grid", .pass = grid.Unwrap()},
                    {.id = "outline", .pass = outline.Unwrap()},
                    {.id = "lines", .pass = lines.Unwrap()}}});
    ASSERT_TRUE(configured.IsOk()) << FormatError(configured.GetError());
    const auto marks = [](const ViewportReadback& image) {
        std::array<std::vector<std::size_t>, 4> result;
        for (std::uint32_t y = 0; y < extent.height; ++y) {
            for (std::uint32_t x = 0; x < extent.width; ++x) {
                const auto c = ReadPixel(image, x, y);
                const auto pixel = y * extent.width + x;
                if (c.r > 248 && c.g < 6 && c.b < 6)
                    result[0].push_back(pixel);
                if (c.r > 248 && c.g < 6 && c.b > 248)
                    result[3].push_back(pixel);
                if (c.b > 248 && c.r < 6 && c.g < 6)
                    result[1].push_back(pixel);
                // Probe the unobstructed grid away from the selected mesh and world line.
                if (x < 26 && c.g > 20 && c.r < 6 && c.b < 6)
                    result[2].push_back(pixel);
            }
        }
        return result;
    };
    const auto baseline = Read({view}, false, "IndexedObjectMaskClass", 0, {}, {},
                               [&](const frame_graph::Builder& builder) {
                                   const auto& passes = builder.GetDeclarations();
                                   const auto find = [&](std::string_view prefix) {
                                       return std::ranges::find_if(passes, [&](const auto& pass) {
                                           return pass.name.starts_with(prefix);
                                       });
                                   };
                                   const auto tone = find("tonemap/");
                                   const auto gridPass = find("analytic_grid_overlay/");
                                   const auto outlinePass = find("editor_selection_outline/");
                                   const auto worldLines = find("world_line/");
                                   ASSERT_NE(worldLines, passes.end());
                                   EXPECT_LT(tone, gridPass);
                                   EXPECT_LT(gridPass, outlinePass);
                                   EXPECT_LT(outlinePass, worldLines);
                               });
    ASSERT_TRUE(baseline.IsOk()) << FormatError(baseline.GetError());
    ASSERT_TRUE(outline.Unwrap()->FrameDiagnostics().consumedObjectMask);
    const auto expectedMarks = marks(baseline.Unwrap().viewport);
    for (const auto& pixels : expectedMarks)
        EXPECT_GT(pixels.size(), 20U);
    scene_->runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA,
                                              .taaSharpness = 0.F,
                                              .textureMipBias = 0.F});
    for (int i = 0; i < 8; ++i) {
        const auto shifted = Read({view}, false, "IndexedObjectMaskClass");
        ASSERT_TRUE(shifted.IsOk()) << FormatError(shifted.GetError());
        EXPECT_EQ(shifted.Unwrap().pixels, baseline.Unwrap().pixels);
        EXPECT_EQ(marks(shifted.Unwrap().viewport), expectedMarks);
    }
    ASSERT_TRUE(scene_->runtime->ConfigureOverlayPasses({}).IsOk());
    view.objectMask = {};
    const auto noTemporal = [](const frame_graph::Builder& builder) {
        EXPECT_FALSE(std::ranges::any_of(builder.GetDeclarations(), [](const auto& pass) {
            return pass.name.starts_with("taa_resolve/") || pass.name.starts_with("motion_camera/");
        }));
    };
    {
        auto probe = view;
        probe.captureReflectionRadiance = true;
        probe.outputId.value = "taa.probe.reflection";
        scene_->runtime->SetTemporalAntiAliasing({});
        const auto off = Read({probe}, false, "SceneColor", 0, 0, false, noTemporal);
        ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
        scene_->runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA,
                                                  .taaSharpness = 0.F,
                                                  .textureMipBias = 0.F});
        const auto on = Read({probe}, false, "SceneColor", 0, 0, false, noTemporal);
        ASSERT_TRUE(on.IsOk()) << FormatError(on.GetError());
        EXPECT_EQ(off.Unwrap().pixels, on.Unwrap().pixels);
    }
}

class ForwardTaaPerformance : public ForwardTaa {
  protected:
    auto GpuBasedValidation() const noexcept -> bool override { return false; }
};

TEST_F(ForwardTaaPerformance, ResolveAt1080p) {
    using namespace duct;
    const auto enabled = tests::rendering::detail::ReadEnvironmentVariable("DUCT_TAA_GPU_TIMING");
    ASSERT_TRUE(enabled.IsOk());
    if (!enabled.Unwrap())
        GTEST_SKIP() << "Set DUCT_TAA_GPU_TIMING for the 1080p timestamp fixture";
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    auto& context = setup_->context;
    ASSERT_TRUE(context.adapter.has_value());
    scene_->runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA,
                                              .taaSharpness = 0.F,
                                              .textureMipBias = 0.F});
    const auto timer = app::GpuFrameTimer::Create(*context.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    constexpr render::Extent2D extent{1920, 1080};
    const auto camera = Camera(true, extent);
    const auto view = LitView(camera, extent);
    std::vector<double> samples;
    for (int i = 0; i < 24; ++i) {
        const auto result = RenderAndReadViewport(
            *context.platform, *context.device, context.primaryPresentationTarget, *scene_->runtime,
            *scene_->lifecycle, camera, {}, {view}, nullptr, {}, nullptr, {}, {}, 0.F,
            timer.Unwrap().get());
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        if (i < 4)
            continue;
        const auto& latest = timer.Unwrap()->Latest();
        ASSERT_EQ(latest.status, app::GpuTimingStatus::Ready);
        const auto pass =
            std::ranges::find(latest.passes, "taa_resolve/taa.fixture", &app::GpuPassTiming::name);
        ASSERT_NE(pass, latest.passes.end());
        samples.push_back(pass->gpuNs / 1.0e6);
    }
    std::ranges::sort(samples);
    std::printf("[TAA timing 1080p] %s: P50=%.3f ms P95=%.3f ms\n", context.adapter->name.c_str(),
                .5 * (samples[9] + samples[10]), samples[18]);
}

TEST_F(ForwardTaaPerformance, CasAt1080p) {
    using namespace duct;
    const auto enabled = tests::rendering::detail::ReadEnvironmentVariable("DUCT_CAS_GPU_TIMING");
    ASSERT_TRUE(enabled.IsOk());
    if (!enabled.Unwrap())
        GTEST_SKIP() << "Set DUCT_CAS_GPU_TIMING for the 1080p timestamp fixture";
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    auto& context = setup_->context;
    ASSERT_TRUE(context.adapter.has_value());
    scene_->runtime->SetTemporalAntiAliasing({config::AntiAliasingMode::TAA, .30F, -.50F});
    const auto timer = app::GpuFrameTimer::Create(*context.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    constexpr render::Extent2D extent{1920, 1080};
    const auto camera = Camera(true, extent);
    const auto view = LitView(camera, extent);
    std::vector<double> samples;
    for (int i = 0; i < 24; ++i) {
        const auto result = RenderAndReadViewport(
            *context.platform, *context.device, context.primaryPresentationTarget, *scene_->runtime,
            *scene_->lifecycle, camera, {}, {view}, nullptr, {}, nullptr, {}, {}, 0.F,
            timer.Unwrap().get());
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        if (i < 4)
            continue;
        const auto& latest = timer.Unwrap()->Latest();
        ASSERT_EQ(latest.status, app::GpuTimingStatus::Ready);
        const auto pass =
            std::ranges::find(latest.passes, "cas_sharpen/taa.fixture", &app::GpuPassTiming::name);
        ASSERT_NE(pass, latest.passes.end());
        samples.push_back(pass->gpuNs / 1.0e6);
    }
    std::ranges::sort(samples);
    std::printf("[CAS timing 1080p] %s: P50=%.3f ms P95=%.3f ms\n", context.adapter->name.c_str(),
                .5 * (samples[9] + samples[10]), samples[18]);
}

} // namespace duct::tests::rendering::forward_fixture
