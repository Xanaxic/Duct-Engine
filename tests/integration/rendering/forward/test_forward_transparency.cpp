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
#include "tests/integration/rendering/backends/forward_queue_gate.h"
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

#include "forward_frame_fixture.h"

namespace duct::tests::rendering::forward_fixture {

// Residency records touched by the last extracted frame must stay below the minimum eviction age
// without being evicted, then become eligible once the frame-only ticks pass that age.
constexpr std::uint64_t kBelowAgeGateTicks = duct::render_residency::kMinimumEvictionAgeFrames - 1;
constexpr std::uint64_t kPressureAgeGateTicks = 20;

void RunForwardDepthCapture(bool composition) {
    auto evidenceResult =
        duct::tests::rendering::GpuFailureEvidence::Create("forward-transparency-capture-v1");
    ASSERT_TRUE(evidenceResult.IsOk()) << evidenceResult.GetError().Message();
    auto evidence = std::move(evidenceResult).Unwrap();

    duct::tests::rendering::InstallGpuTestCrashHandler();
    auto logResult = duct::log::Init();
    ASSERT_TRUE(logResult.IsOk()) << logResult.GetError().Message();
    LogScope logScope{.active = true};

    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext(
        duct::tests::rendering::GpuWindowTestContextDesc{
#if defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
            .appName = "Duct Test - D3D12 Forward Pipeline",
            .probeAppName = "Duct Test - D3D12 Forward Pipeline Probe",
            .windowTitle = "D3D12 Forward Pipeline Test",
#else
            .appName = "Duct Test - Forward Transparency",
            .probeAppName = "Duct Test - Forward Transparency Probe",
            .windowTitle = "Forward Transparency Test",
#endif
            .width = 320,
            .height = 240,
            .resizable = false,
            .validationPolicy = duct::tests::rendering::kRequiredGpuValidationPolicy,
            .maxFramesInFlight = 2,
            .preferredBackend = kBackend,
            .surfaceIntent = kSurfaceIntent,
            .vsync = kBackend == duct::rhi::Backend::D3D12 ? duct::platform::VsyncMode::Off
                                                           : duct::platform::VsyncMode::Mailbox,
            .indexedTable = duct::rhi::IndexedTableReservation{},
        });
    if (setup.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        GTEST_SKIP() << setup.step << ": " << setup.message;
    }
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready)
        << setup.step << ": " << setup.message;
    ASSERT_TRUE(setup.context.adapter.has_value());
    auto adapterEvidence = evidence.WriteAdapterMetadata(*setup.context.adapter);
    ASSERT_TRUE(adapterEvidence.IsOk()) << adapterEvidence.GetError().Message();

    auto& platform = *setup.context.platform;
    auto& device = *setup.context.device;
    validationDiagnostics.Arm(device, device.GetBackend());

    duct::tests::rendering::ForwardGpuScene testScene;

    const AssetId fullQuadMeshId{0x1101, 0};
    const AssetId blockerMeshId{0x1102, 0};
    const AssetId redMaterialId{0x2101, 0};
    const AssetId greenMaterialId{0x2102, 0};
    const AssetId blueMaterialId{0x2103, 0};

    RegisterMesh(testScene.resources, testScene.assets, fullQuadMeshId, "/test/full_quad.mesh",
                 MakeQuadMesh(-0.85f, 0.85f, -0.85f, 0.85f));
    RegisterMesh(testScene.resources, testScene.assets, blockerMeshId, "/test/right_blocker.mesh",
                 MakeQuadMesh(0.25f, 0.85f, -0.45f, 0.45f));
    RegisterMaterial(testScene.resources, testScene.assets, redMaterialId,
                     "/test/red_blend.material", float4{1.0f, 0.0f, 0.0f, 0.5f},
                     MaterialAlphaMode::Blend);
    RegisterMaterial(testScene.resources, testScene.assets, greenMaterialId,
                     "/test/green_blend.material", float4{0.0f, 1.0f, 0.0f, 0.5f},
                     MaterialAlphaMode::Blend);
    RegisterMaterial(testScene.resources, testScene.assets, blueMaterialId,
                     "/test/blue_opaque.material", float4{0.0f, 0.0f, 1.0f, 1.0f},
                     MaterialAlphaMode::Opaque);

    AddAmbientOnlyLight(testScene.scene, testScene.world);
    AddRenderable(testScene.scene, testScene.world, blockerMeshId, blueMaterialId, 0.5f);
    // Near transparent is inserted before far transparent. The readback assertion
    // therefore proves depth sorting, not insertion-order blending.
    AddRenderable(testScene.scene, testScene.world, fullQuadMeshId, greenMaterialId, 0.0f);
    AddRenderable(testScene.scene, testScene.world, fullQuadMeshId, redMaterialId, -1.0f);

    duct::render::ObjectMaskRequest selection;
    if (composition) {
        AddRenderable(testScene.scene, testScene.world, fullQuadMeshId, blueMaterialId, -2.0f,
                      &selection);
    }
    duct::render_runtime::CreateOptions options;
    options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    options.preserveSceneDepth = composition;
    options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;

    const auto started = testScene.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner);
    ASSERT_TRUE(started.IsOk()) << started.GetError().Message();

    std::shared_ptr<duct::render_overlays::AnalyticGridPass> configuredGrid;
    duct::render_overlays::AnalyticGridConfig gridConfig{.minorSpacing = 0.1F,
                                                         .planeOffset = -0.4F};
    if (composition) {
        auto grid = duct::render_overlays::AnalyticGridPass::Create(
            {.device = &device, .shaderLibrary = &testScene.shaderLibrary.value()});
        ASSERT_TRUE(grid.IsOk()) << grid.GetError().Message();
        configuredGrid = grid.Unwrap();
        const std::array configs{duct::render_overlays::AnalyticGridViewConfig{
            {"forward_transparency.viewport"}, gridConfig}};
        ASSERT_TRUE(configuredGrid->SetConfigs(configs).IsOk());
        auto outline = duct::render_overlays::EditorSelectionOutlinePass::Create(
            {.device = &device, .shaderLibrary = &testScene.shaderLibrary.value()});
        ASSERT_TRUE(outline.IsOk()) << outline.GetError().Message();
        ASSERT_TRUE(outline.Unwrap()
                        ->SetConfig({.visibleColor = {1, 0, 0, 1}, .occludedColor = {0, 1, 0, 1}})
                        .IsOk());
        auto configured = testScene.runtime->ConfigureOverlayPasses(
            {.passes = {{.id = "grid", .readsSceneDepth = true, .pass = grid.Unwrap()},
                        {.id = "outline", .readsSceneDepth = true, .pass = outline.Unwrap()}}});
        ASSERT_TRUE(configured.IsOk()) << configured.GetError().Message();
    }
    auto cameraView = MakeExternalCameraView();
    ASSERT_TRUE(cameraView.IsOk()) << cameraView.GetError().Message();
    if (composition) {
        auto& camera = cameraView.Unwrap();
        camera.cameraPosition = float3{0.0F, 0.5F, 5.0F};
        camera.viewMatrix =
            float4x4::TryLookAt(camera.cameraPosition, float3{0, 0, 0}, float3{0, 1, 0}).Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    }
    auto captureStarted = evidence.MarkCaptureStarted();
    ASSERT_TRUE(captureStarted.IsOk()) << captureStarted.GetError().Message();
    auto image = RenderAndReadViewport(platform, device, setup.context.primaryPresentationTarget,
                                       *testScene.runtime, *testScene.lifecycle,
                                       cameraView.Unwrap(), selection);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();

    const auto viewport = std::move(image).Unwrap();
    ASSERT_EQ(viewport.width, kCaptureWidth);
    ASSERT_EQ(viewport.height, kCaptureHeight);
    ASSERT_EQ(viewport.pixels.size(), kCaptureWidth * kCaptureHeight * kBytesPerPixel);
    auto prepassed = RenderAndReadViewport(
        platform, device, setup.context.primaryPresentationTarget, *testScene.runtime,
        *testScene.lifecycle, cameraView.Unwrap(), {},
        {{.outputId = {"forward_transparency.viewport"},
          .camera = duct::render_runtime::ViewExternalCamera{cameraView.Unwrap()},
          .extent = {kCaptureWidth, kCaptureHeight},
          .objectMask = selection,
          .enableDepthNormalPrepass = true}});
    ASSERT_TRUE(prepassed.IsOk()) << FormatError(prepassed.GetError());
    EXPECT_EQ(prepassed.Unwrap().pixels, viewport.pixels)
        << "Equal prepass must preserve sorted transparency, grid and outline";

    const Rgba8 transparentOnly = ReadPixel(viewport, 32, 64);
    const Rgba8 depthBlocked = ReadPixel(viewport, 96, 64);
    const Rgba8 background = ReadPixel(viewport, 0, 0);
    if (!composition) {
        EXPECT_EQ(background.r, 11) << "uncovered scene clear after tonemapping";
        EXPECT_EQ(background.g, 23) << "uncovered scene clear after tonemapping";
        EXPECT_EQ(background.b, 41) << "uncovered scene clear after tonemapping";
        EXPECT_EQ(background.a, 255);
    }

    auto actualEvidence = evidence.WriteRgba8Ppm("actual/viewport.ppm", viewport.width,
                                                 viewport.height, viewport.pixels);
    ASSERT_TRUE(actualEvidence.IsOk()) << actualEvidence.GetError().Message();
    const std::string comparisonMetadata =
        "{\n"
        "  \"schemaVersion\": 1,\n"
        "  \"comparison\": \"semantic-sampled-rgba8\",\n"
        "  \"width\": " +
        std::to_string(viewport.width) +
        ",\n"
        "  \"height\": " +
        std::to_string(viewport.height) +
        ",\n"
        "  \"samples\": {\n"
        "    \"transparentOnly\": {\"x\": 32, \"y\": 64, \"rgba\": [" +
        std::to_string(transparentOnly.r) + ", " + std::to_string(transparentOnly.g) + ", " +
        std::to_string(transparentOnly.b) + ", " + std::to_string(transparentOnly.a) +
        "]},\n"
        "    \"depthBlocked\": {\"x\": 96, \"y\": 64, \"rgba\": [" +
        std::to_string(depthBlocked.r) + ", " + std::to_string(depthBlocked.g) + ", " +
        std::to_string(depthBlocked.b) + ", " + std::to_string(depthBlocked.a) +
        "]}\n"
        "  },\n"
        "  \"predicates\": [\n"
        "    \"transparentOnly.g > transparentOnly.r + 25\",\n"
        "    \"transparentOnly.r > 35\",\n"
        "    \"transparentOnly.g > transparentOnly.b + 40\",\n"
        "    \"transparentOnly.a == 255\",\n"
        "    \"depthBlocked.b > depthBlocked.g + 40\",\n"
        "    \"depthBlocked.b > depthBlocked.r + 40\",\n"
        "    \"depthBlocked.a == 255\"\n"
        "  ]\n"
        "}\n";
    auto comparisonEvidence = evidence.WriteText(
        "metadata/comparison.json",
        composition ? "{\"comparison\":\"transparent-grid-outline-depth-classification\","
                      "\"visible\":\"red-left\",\"occluded\":\"green-right\"}"
                    : comparisonMetadata);
    ASSERT_TRUE(comparisonEvidence.IsOk()) << comparisonEvidence.GetError().Message();
    auto evidenceReady = evidence.MarkEvidenceReady();
    ASSERT_TRUE(evidenceReady.IsOk()) << evidenceReady.GetError().Message();

    if (composition) {
        std::size_t visibleEdges = 0;
        std::size_t occludedEdges = 0;
        // The blocker spans y=-0.45..0.45; sample only its interior rows.
        for (std::uint32_t y = 48; y < 80; ++y) {
            for (std::uint32_t x = 0; x < viewport.width; ++x) {
                const auto pixel = ReadPixel(viewport, x, y);
                if (pixel.r == 255 && pixel.g == 0 && pixel.b == 0) {
                    ++visibleEdges;
                    EXPECT_LT(x, kCaptureWidth / 2 + 3);
                }
                if (pixel.r == 0 && pixel.g == 255 && pixel.b == 0) {
                    ++occludedEdges;
                    EXPECT_GT(x, kCaptureWidth / 2 - 3);
                }
            }
        }
        EXPECT_GT(visibleEdges, 10U);
        EXPECT_GT(occludedEdges, 10U);
        auto hiddenGrid = gridConfig;
        hiddenGrid.visible = false;
        const std::array hiddenConfigs{duct::render_overlays::AnalyticGridViewConfig{
            {"forward_transparency.viewport"}, hiddenGrid}};
        ASSERT_TRUE(configuredGrid->SetConfigs(hiddenConfigs).IsOk());
        auto noGrid = RenderAndReadViewport(
            platform, device, setup.context.primaryPresentationTarget, *testScene.runtime,
            *testScene.lifecycle, cameraView.Unwrap(), selection);
        ASSERT_TRUE(noGrid.IsOk()) << noGrid.GetError().Message();
        std::size_t gridChangedPixels = 0;
        for (std::size_t pixel = 0; pixel < viewport.pixels.size(); pixel += 4) {
            if (viewport.pixels[pixel] != noGrid.Unwrap().pixels[pixel] ||
                viewport.pixels[pixel + 1] != noGrid.Unwrap().pixels[pixel + 1] ||
                viewport.pixels[pixel + 2] != noGrid.Unwrap().pixels[pixel + 2]) {
                ++gridChangedPixels;
            }
        }
        EXPECT_GT(gridChangedPixels, 10U) << "composition must execute visible grid fragments";

    } else {
        EXPECT_GT(transparentOnly.g, transparentOnly.r + 25)
            << "near green transparent layer must blend over far red after depth sort";
        EXPECT_GT(transparentOnly.r, 35)
            << "far red transparent layer must still contribute to the blended pixel";
        EXPECT_GT(transparentOnly.g, transparentOnly.b + 40)
            << "transparent overlap sample should be dominated by sorted green, not "
               "clear/background";
        EXPECT_EQ(transparentOnly.a, 255);

        EXPECT_GT(depthBlocked.b, depthBlocked.g + 40)
            << "opaque depth prepass must prevent transparent layers from blending over the "
               "blocker";
        EXPECT_GT(depthBlocked.b, depthBlocked.r + 40)
            << "depth-blocked sample should remain the opaque blue material";
        EXPECT_EQ(depthBlocked.a, 255);
    }
    auto shutdown = testScene.Shutdown();
    EXPECT_TRUE(shutdown.IsOk()) << shutdown.GetError().Message();
    auto evidenceCompleted = evidence.MarkCompleted();
    EXPECT_TRUE(evidenceCompleted.IsOk()) << evidenceCompleted.GetError().Message();
}

void VerifyReadOnlyDepthPreservation() {
    namespace rhi = duct::rhi;
    namespace fg = duct::frame_graph;
    namespace pp = duct::postprocess;
    auto evidenceResult =
        duct::tests::rendering::GpuFailureEvidence::Create("forward-transparency-capture-v1");
    ASSERT_TRUE(evidenceResult.IsOk()) << evidenceResult.GetError().Message();
    auto evidence = std::move(evidenceResult).Unwrap();
    duct::tests::rendering::InstallGpuTestCrashHandler();
    auto logResult = duct::log::Init();
    ASSERT_TRUE(logResult.IsOk());
    LogScope logScope{.active = true};
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext({
        .appName = "Depth Preservation",
        .probeAppName = "Depth Preservation Probe",
        .windowTitle = "Depth Preservation",
        .width = 64,
        .height = 64,
        .resizable = false,
        .validationPolicy = duct::tests::rendering::kRequiredGpuValidationPolicy,
        .maxFramesInFlight = 1,
        .preferredBackend = kBackend,
        .surfaceIntent = kSurfaceIntent,
        .vsync = kBackend == duct::rhi::Backend::D3D12 ? duct::platform::VsyncMode::Off
                                                       : duct::platform::VsyncMode::Mailbox,
        .indexedTable = duct::rhi::IndexedTableReservation{},
    });
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
    ASSERT_TRUE(setup.context.adapter.has_value());
    ASSERT_TRUE(evidence.WriteAdapterMetadata(*setup.context.adapter).IsOk());
    auto& device = *setup.context.device;
    auto& gpu = *setup.context.gpuRuntime;
    validation.Arm(device, device.GetBackend());
    auto library = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_DIR);
    ASSERT_TRUE(library.IsOk());
    duct::shader::VariantKey key{
        .shader = duct::shader::Id{"postprocess.tonemap"},
        .variant = "default",
        .entryPoint = duct::shader::EntryPointId{"main"},
    };
    auto vertex =
        library.Unwrap().FindVariantStage(key, duct::shader::Stage::Vertex, device.GetBackend());
    auto fragment =
        library.Unwrap().FindVariantStage(key, duct::shader::Stage::Fragment, device.GetBackend());
    ASSERT_TRUE(vertex.IsOk());
    ASSERT_TRUE(fragment.IsOk());
    auto resourcesResult = pp::CreateTonemapProgram(
        gpu, {
                 .vertexShader = {.format = vertex.Unwrap().bytecode.format,
                                  .bytecode = vertex.Unwrap().bytecode.bytes,
                                  .entryPoint = vertex.Unwrap().entryPoint.value.c_str()},
                 .fragmentShader = {.format = fragment.Unwrap().bytecode.format,
                                    .bytecode = fragment.Unwrap().bytecode.bytes,
                                    .entryPoint = fragment.Unwrap().entryPoint.value.c_str()},
                 .outputFormat = rhi::Format::R8G8B8A8_UNorm,
             });
    ASSERT_TRUE(resourcesResult.IsOk()) << resourcesResult.GetError().Message();
    auto resources = std::move(resourcesResult).Unwrap();
    auto inputResult = pp::CreateTonemapInputBinding(gpu, resources, "depth_probe_input");
    ASSERT_TRUE(inputResult.IsOk()) << inputResult.GetError().Message();
    auto inputBinding = inputResult.Unwrap();
    const rhi::TextureDesc colorDesc{
        .width = 64,
        .height = 64,
        .format = rhi::Format::R8G8B8A8_UNorm,
        .usage = rhi::TextureUsage::ColorAttachment | rhi::TextureUsage::TransferSrc |
                 rhi::TextureUsage::Sampled,
        .optimizedClearValue = rhi::TextureOptimizedClearValue{},
    };
    auto color = device.CreateTexture(colorDesc);
    auto depthValues = device.CreateTexture(colorDesc);
    auto depth = device.CreateTexture(
        {.width = 64,
         .height = 64,
         .format = rhi::Format::D32_SFloat,
         .usage = rhi::TextureUsage::DepthStencilAttachment | rhi::TextureUsage::Sampled,
         .optimizedClearValue = rhi::TextureOptimizedClearValue{.depth = 0.375F}});
    ASSERT_TRUE(color.IsOk());
    ASSERT_TRUE(depthValues.IsOk()) << duct::FormatError(depthValues.GetError());
    ASSERT_TRUE(depth.IsOk());
    auto nearest = gpu.AcquireSampler(rhi::SamplerDesc{});
    ASSERT_TRUE(nearest.IsOk());
    auto initialRetired =
        device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics, "depth_sampler_setup");
    ASSERT_TRUE(initialRetired.IsOk());
    ASSERT_TRUE(gpu.ReleaseSampler(resources.sceneColorSampler, initialRetired.Unwrap()).IsOk());
    resources.sceneColorSampler = nearest.Unwrap();
    ASSERT_TRUE(pp::BindTonemapPassInput(gpu, resources, inputBinding, depth.Unwrap()).IsOk());
    auto writingPipeline = device.CreateGraphicsPipeline({
        .vertexShader = resources.vertexShader,
        .fragmentShader = resources.fragmentShader,
        .pipelineLayout = resources.pipelineLayout,
        .colorAttachmentFormat = rhi::Format::R8G8B8A8_UNorm,
        .depthStencil = {.depthTestEnable = true,
                         .depthWriteEnable = true,
                         .depthAttachmentFormat = rhi::Format::D32_SFloat},
    });
    ASSERT_TRUE(writingPipeline.IsOk()) << writingPipeline.GetError().Message();
    auto buffer = device.CreateBuffer({.size = 64 * 64 * 4,
                                       .usage = rhi::BufferUsage::TransferDst,
                                       .memoryUsage = rhi::MemoryUsage::GpuToCpu});
    ASSERT_TRUE(buffer.IsOk());
    std::array<std::byte, 64 * 64 * 4> reference{};
    ASSERT_TRUE(evidence.MarkCaptureStarted().IsOk());
    for (int iteration = 0; iteration < 2; ++iteration) {
        auto begun = duct::tests::rendering::BeginPresentationFrame(
            device, setup.context.primaryPresentationTarget);
        ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
        auto active = std::move(begun).Unwrap();
        struct AbortUnsubmittedBatch {
            rhi::Device& device;
            rhi::PresentationBatch& batch;
            ~AbortUnsubmittedBatch() {
                if (batch.IsValid()) {
                    (void)device.AbortPresentationBatch(std::move(batch));
                }
            }
        } abortGuard{device, active.batch};
        auto command = device.BeginCommandList();
        ASSERT_TRUE(command.IsOk());
        auto& cmd = *command.Unwrap();
        ASSERT_TRUE(cmd.Begin().IsOk());
        rhi::RenderingInfo info;
        info.colorAttachment.target = {.kind = rhi::RenderingAttachmentTargetKind::Texture,
                                       .texture = color.Unwrap()};
        info.colorAttachment.format = rhi::Format::R8G8B8A8_UNorm;
        info.colorAttachment.finalState = rhi::ResourceState::ColorAttachment;
        info.hasDepth = true;
        info.depthAttachment.target = {.kind = rhi::RenderingAttachmentTargetKind::Texture,
                                       .texture = depth.Unwrap()};
        info.depthAttachment.format = rhi::Format::D32_SFloat;
        info.depthAttachment.clearDepth = 0.375F;
        info.depthAttachment.storeOp = rhi::StoreOp::Store;
        info.renderWidth = 64;
        info.renderHeight = 64;
        // Establish the raw probe's import state on every iteration. The previous
        // Tonemap pass ends in ShaderRead, which the blocking readback preserves.
        rhi::RenderingInfo initialize;
        initialize.colorAttachment = info.colorAttachment;
        initialize.colorAttachment.target.texture = depthValues.Unwrap();
        initialize.renderWidth = info.renderWidth;
        initialize.renderHeight = info.renderHeight;
        ASSERT_TRUE(cmd.BeginRendering(initialize).IsOk());
        ASSERT_TRUE(cmd.EndRendering().IsOk());
        if (iteration != 0) {
            info.depthAttachment.loadOp = rhi::LoadOp::Load;
            info.depthAttachment.storeOp = rhi::StoreOp::None;
            info.depthAttachment.finalState = rhi::ResourceState::DepthRead;
            ASSERT_TRUE(cmd.SetPipeline(writingPipeline.Unwrap()).IsOk());
        }
        ASSERT_TRUE(cmd.BeginRendering(info).IsOk());
        if (iteration != 0) {
            EXPECT_TRUE(cmd.Draw(3).IsErr())
                << "prebound depth-writing PSO must not bypass read-only validation";
            EXPECT_TRUE(cmd.SetPipeline(writingPipeline.Unwrap()).IsErr());
        }
        ASSERT_TRUE(cmd.EndRendering().IsOk());
        if (iteration != 0) {
            ASSERT_TRUE(cmd.BeginRendering(info).IsOk());
            ASSERT_TRUE(cmd.EndRendering().IsOk());
        }
        fg::Graph graph;
        auto& builder = graph.GetBuilder();
        const auto input = builder.ImportTexture(
            "SampledDepth", depth.Unwrap(),
            {
                .width = 64,
                .height = 64,
                .usage = rhi::TextureUsage::DepthStencilAttachment | rhi::TextureUsage::Sampled,
                .format = rhi::Format::D32_SFloat,
                .initialState = info.depthAttachment.finalState,
                .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                .outputKind = fg::FrameOutputKind::Offscreen,
                .outputPolicy = fg::FrameOutputPolicy::SameFrame,
            });
        const auto addDepthProbe = [&](const char* name, rhi::TextureHandle target,
                                       bool displayTransform) {
            const auto output = builder.ImportTexture(
                name, target,
                {
                    .width = 64,
                    .height = 64,
                    .usage = rhi::TextureUsage::ColorAttachment | rhi::TextureUsage::TransferSrc |
                             rhi::TextureUsage::Sampled,
                    .format = rhi::Format::R8G8B8A8_UNorm,
                    .initialState = rhi::ResourceState::ColorAttachment,
                    .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                    .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                    .outputKind = fg::FrameOutputKind::Offscreen,
                    .outputPolicy = fg::FrameOutputPolicy::SameFrame,
                });
            return pp::AddTonemapPass(graph, resources, inputBinding,
                                      {
                                          .hdrInput = {.texture = depth.Unwrap(),
                                                       .resource = input,
                                                       .width = 64,
                                                       .height = 64,
                                                       .format = rhi::Format::D32_SFloat},
                                          .ldrOutput = {.texture = target,
                                                        .resource = output,
                                                        .width = 64,
                                                        .height = 64,
                                                        .format = rhi::Format::R8G8B8A8_UNorm},
                                          .applyDisplayTransform = displayTransform,
                                          .passName = name,
                                      });
        };
        // Keep the real display transform; check the sampled value separately without dither.
        auto probe = addDepthProbe("DepthReadbackColor", color.Unwrap(), true);
        ASSERT_TRUE(probe.IsOk()) << probe.GetError().Message();
        auto raw = addDepthProbe("DepthReadbackLinear", depthValues.Unwrap(), false);
        ASSERT_TRUE(raw.IsOk()) << duct::FormatError(raw.GetError());
        auto compiled = graph.Compile();
        ASSERT_TRUE(compiled.IsOk()) << compiled.GetError().Message();
        auto executed = graph.Execute(device, cmd, {});
        ASSERT_TRUE(executed.IsOk()) << executed.GetError().Message();
        ASSERT_EQ(active.acquired.size(), 1U);
        const auto acquired = active.acquired.front();
        rhi::RenderingInfo presentation;
        presentation.colorAttachment.target.kind =
            rhi::RenderingAttachmentTargetKind::PresentationTarget;
        presentation.colorAttachment.target.presentationTarget = acquired.target;
        presentation.colorAttachment.format = acquired.info.colorFormat;
        presentation.colorAttachment.finalState = rhi::ResourceState::Present;
        presentation.renderWidth = acquired.info.width;
        presentation.renderHeight = acquired.info.height;
        ASSERT_TRUE(cmd.BeginRendering(presentation).IsOk());
        ASSERT_TRUE(cmd.EndRendering().IsOk());
        ASSERT_TRUE(cmd.End().IsOk());
        auto submit = duct::tests::rendering::ConsumeSubmitAndPresentOutcome(
            device.SubmitAndPresent(std::move(active.batch), cmd));
        ASSERT_TRUE(submit.IsOk()) << submit.GetError().Message();
        device.WaitIdle();
        auto copy = device.CopyTextureToBuffer(color.Unwrap(), buffer.Unwrap(),
                                               {.width = 64, .height = 64, .depth = 1});
        ASSERT_TRUE(copy.IsOk()) << copy.GetError().Message();
        std::array<std::byte, 64 * 64 * 4> pixels{};
        ASSERT_TRUE(device.ReadBuffer(buffer.Unwrap(), 0, pixels).IsOk());
        ASSERT_TRUE(device
                        .CopyTextureToBuffer(depthValues.Unwrap(), buffer.Unwrap(),
                                             {.width = 64, .height = 64, .depth = 1})
                        .IsOk());
        std::array<std::byte, 64 * 64 * 4> sampledDepth{};
        ASSERT_TRUE(device.ReadBuffer(buffer.Unwrap(), 0, sampledDepth).IsOk());
        for (std::size_t pixel = 0; pixel < 64 * 64; ++pixel)
            EXPECT_EQ(std::to_integer<int>(sampledDepth[pixel * 4]), 96) // round(0.375 * 255)
                << "pixel " << pixel << ", iteration " << iteration;
        if (iteration == 0) {
            reference = pixels;
            ASSERT_TRUE(evidence.WriteRgba8Ppm("expected/viewport.ppm", 64, 64, pixels).IsOk());
        } else {
            ASSERT_TRUE(evidence.WriteRgba8Ppm("actual/viewport.ppm", 64, 64, pixels).IsOk());
            ASSERT_TRUE(
                evidence
                    .WriteText("metadata/comparison.json",
                               "{\"comparison\":\"sampled-depth-linear-and-tonemap\","
                               "\"sourceDepth\":0.375,\"width\":64,\"height\":64,"
                               "\"expectedLinearRed\":96,\"redTolerance\":0,"
                               "\"readonlyScopes\":2,\"comparisonBeforeAfter\":\"byte-exact\"}")
                    .IsOk());
            ASSERT_TRUE(evidence.MarkEvidenceReady().IsOk());
            EXPECT_EQ(pixels, reference)
                << "read-only scopes must preserve sampled depth across the entire attachment";
        }
    }
    device.DestroyGraphicsPipeline(writingPipeline.Unwrap());
    auto retired = device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                        "depth_probe_retirement");
    ASSERT_TRUE(retired.IsOk());
    EXPECT_TRUE(gpu.RetireBindGroup(inputBinding.bindGroup, retired.Unwrap()).IsOk());
    EXPECT_TRUE(pp::DestroyTonemapPassResources(gpu, resources, retired.Unwrap()).IsOk());
    device.DestroyBuffer(buffer.Unwrap());
    device.DestroyTexture(depth.Unwrap());
    device.DestroyTexture(color.Unwrap());
    device.DestroyTexture(depthValues.Unwrap());
    EXPECT_TRUE(evidence.MarkCompleted().IsOk());
}

void MeasureForwardBudgetRefresh(duct::tests::rendering::ForwardGpuScene& testScene,
                                 const duct::scene::CameraView& camera,
                                 const std::vector<double>& queries) {
    using namespace duct;
    using Clock = std::chrono::steady_clock;
    const auto us = [](auto duration) {
        return std::chrono::duration<double, std::micro>(duration).count();
    };
    const auto stats = [](const char* label, std::vector<double> values) {
        ASSERT_FALSE(values.empty());
        std::ranges::sort(values);
        const auto p95 = (95 * values.size() + 99) / 100 - 1;
        const double p50 = (values[(values.size() - 1) / 2] + values[values.size() / 2]) * .5;
        std::printf("[VRAM timing] %s samples=%zu p50_us=%.3f p95_us=%.3f max_us=%.3f\n", label,
                    values.size(), p50, values[p95], values.back());
    };
    std::array<std::vector<double>, 2> beginTimes, prepareTimes;
    const auto tick = [&](bool wantRefresh) {
        auto acquired = BeginRuntimeFrame(*testScene.lifecycle);
        ASSERT_TRUE(acquired.IsOk()) << acquired.GetError().Message();
        auto frame = std::move(acquired).Unwrap();
        const auto request = render_runtime::ViewRequest{
            .outputId = {"forward_transparency.viewport"},
            .frameKind = render::FrameKind::Scene,
            .camera = render_runtime::ViewExternalCamera{.view = camera},
            .extent = {.width = kCaptureWidth, .height = kCaptureHeight},
            .environmentFallback = std::nullopt,
        };
        const auto samplesBefore = queries.size();
        const auto start = Clock::now();
        const auto begin = testScene.runtime->BeginFrame(frame.snapshot, frame.token);
        const auto preparedAt = Clock::now();
        const auto prepared =
            begin.IsOk() ? testScene.runtime->Extract(frame.snapshot, frame.frameContext, {request})
                         : Result<void>::Ok();
        const auto finish = Clock::now();
        if (begin.IsOk())
            EXPECT_TRUE(testScene.runtime->EndFrame(frame.serial, false).IsOk());
        ASSERT_TRUE(
            frame.lifecycle->Abort(frame.token, render::FrameAbortReason::ValidationFailed).IsOk());
        ASSERT_TRUE(frame.lifecycle->RetireFrame(frame.serial).IsOk());
        ASSERT_TRUE(frame.lifecycle->CancelUnsubmittedFrame(frame.serial).IsOk());
        ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
        ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
        EXPECT_EQ(queries.size() - samplesBefore, wantRefresh ? 1U : 0U);
        beginTimes[wantRefresh].push_back(us(preparedAt - start));
        prepareTimes[wantRefresh].push_back(us(finish - preparedAt));
    };
    const auto warmQueries = queries.size();
    for (int sample = 0; sample < 20; ++sample) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1005));
        ASSERT_NO_FATAL_FAILURE(tick(true));
        ASSERT_NO_FATAL_FAILURE(tick(false));
    }
    stats("driver query", {queries.begin() + warmQueries, queries.end()});
    stats("BeginFrame steady", std::move(beginTimes[0]));
    stats("BeginFrame refresh", std::move(beginTimes[1]));
    stats("Prepare steady", std::move(prepareTimes[0]));
    stats("Prepare refresh", std::move(prepareTimes[1]));
}

// Drives the product frame path into a populated residency cache, then advances frame-only ticks
// past kMinimumEvictionAgeFrames. Under Warning pressure the aged mesh/material records must be
// evicted while the inert environment and explicit fallback textures stay pinned; under Normal
// pressure the same construction must retain them (hysteresis control).
void RunAgedResidencyPressureScenario(duct::gpu_runtime::MemoryPressureLevel pressureLevel,
                                      bool expectEviction) {
    constexpr std::uint64_t budgetBytes = 4'000'000'000;
    std::uint64_t usagePercent = 40;
    std::uint64_t queries = 0;
    const auto timingRequest =
        duct::tests::rendering::detail::ReadEnvironmentVariable("DUCT_R15_BUDGET_TIMING");
    ASSERT_TRUE(timingRequest.IsOk()) << timingRequest.GetError().Message();
    const bool timing = timingRequest.Unwrap() == std::optional<std::string>{"1"};
    std::vector<double> nativeQueryUs;
    auto evidenceResult =
        duct::tests::rendering::GpuFailureEvidence::Create("forward-transparency-capture-v1");
    ASSERT_TRUE(evidenceResult.IsOk()) << evidenceResult.GetError().Message();
    auto evidence = std::move(evidenceResult).Unwrap();

    duct::tests::rendering::InstallGpuTestCrashHandler();
    auto logResult = duct::log::Init();
    ASSERT_TRUE(logResult.IsOk()) << logResult.GetError().Message();
    LogScope logScope{.active = true};

    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext(
        duct::tests::rendering::GpuWindowTestContextDesc{
#if defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
            .appName = "Duct Test - D3D12 Forward Pipeline",
            .probeAppName = "Duct Test - D3D12 Forward Pipeline Probe",
            .windowTitle = "D3D12 Forward Pipeline Test",
#else
            .appName = "Duct Test - Forward Transparency",
            .probeAppName = "Duct Test - Forward Transparency Probe",
            .windowTitle = "Forward Transparency Test",
#endif
            .width = 320,
            .height = 240,
            .resizable = false,
            .validationPolicy = timing ? duct::rhi::ValidationPolicy::Disabled
                                       : duct::tests::rendering::kRequiredGpuValidationPolicy,
            .maxFramesInFlight = 2,
            .preferredBackend = kBackend,
            .surfaceIntent = kSurfaceIntent,
            .vsync = kBackend == duct::rhi::Backend::D3D12 ? duct::platform::VsyncMode::Off
                                                           : duct::platform::VsyncMode::Mailbox,
            .enableGpuBasedValidation = !timing,
            .indexedTable = duct::rhi::IndexedTableReservation{},
        });
    if (setup.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        GTEST_SKIP() << setup.step << ": " << setup.message;
    }
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready)
        << setup.step << ": " << setup.message;
    ASSERT_TRUE(setup.context.adapter.has_value());
    auto adapterEvidence = evidence.WriteAdapterMetadata(*setup.context.adapter);
    ASSERT_TRUE(adapterEvidence.IsOk()) << adapterEvidence.GetError().Message();

    auto& platform = *setup.context.platform;
    auto& device = *setup.context.device;
    if (!timing)
        validationDiagnostics.Arm(device, device.GetBackend());
    using namespace duct;
    auto runtime = gpu_runtime::Runtime::Create({
        .device = &device,
        .budgetProvider =
            [&] {
                ++queries;
                if (timing && !expectEviction) {
                    const auto start = std::chrono::steady_clock::now();
                    auto snapshot = device.CaptureMemoryBudget();
                    const auto elapsed = std::chrono::steady_clock::now() - start;
                    nativeQueryUs.push_back(
                        std::chrono::duration<double, std::micro>(elapsed).count());
                    return snapshot;
                }
                rhi::GpuMemoryBudgetSnapshot snapshot;
                snapshot.heaps.push_back({.domain = rhi::GpuMemoryDomain::DeviceLocal,
                                          .usageBytes = budgetBytes * usagePercent / 100,
                                          .budgetBytes = budgetBytes,
                                          .budgetSupported = true,
                                          .debugName = "Controlled local VRAM"});
                return snapshot;
            },
    });
    ASSERT_TRUE(runtime.IsOk()) << runtime.GetError().Message();
    setup.context.gpuRuntime = std::make_unique<gpu_runtime::Runtime>(std::move(runtime).Unwrap());
    auto now = std::chrono::steady_clock::now();
    const auto setPressure = [&](std::uint64_t percent) {
        usagePercent = percent;
        now += std::chrono::seconds(2);
        setup.context.gpuRuntime->RefreshMemoryBudgetIfDue(now);
    };
    if (!timing || expectEviction)
        setPressure(40);

    duct::tests::rendering::ForwardGpuScene testScene;

    const AssetId fullQuadMeshId{0x1101, 0};
    const AssetId blockerMeshId{0x1102, 0};
    const AssetId redMaterialId{0x2101, 0};
    const AssetId greenMaterialId{0x2102, 0};
    const AssetId blueMaterialId{0x2103, 0};

    RegisterMesh(testScene.resources, testScene.assets, fullQuadMeshId, "/test/full_quad.mesh",
                 MakeQuadMesh(-0.85f, 0.85f, -0.85f, 0.85f));
    RegisterMesh(testScene.resources, testScene.assets, blockerMeshId, "/test/right_blocker.mesh",
                 MakeQuadMesh(0.25f, 0.85f, -0.45f, 0.45f));
    RegisterMaterial(testScene.resources, testScene.assets, redMaterialId,
                     "/test/red_blend.material", float4{1.0f, 0.0f, 0.0f, 0.5f},
                     MaterialAlphaMode::Blend);
    RegisterMaterial(testScene.resources, testScene.assets, greenMaterialId,
                     "/test/green_blend.material", float4{0.0f, 1.0f, 0.0f, 0.5f},
                     MaterialAlphaMode::Blend);
    RegisterMaterial(testScene.resources, testScene.assets, blueMaterialId,
                     "/test/blue_opaque.material", float4{0.0f, 0.0f, 1.0f, 1.0f},
                     MaterialAlphaMode::Opaque);

    AddAmbientOnlyLight(testScene.scene, testScene.world);
    AddRenderable(testScene.scene, testScene.world, blockerMeshId, blueMaterialId, 0.5f);
    AddRenderable(testScene.scene, testScene.world, fullQuadMeshId, greenMaterialId, 0.0f);
    AddRenderable(testScene.scene, testScene.world, fullQuadMeshId, redMaterialId, -1.0f);

    duct::render_runtime::CreateOptions options;
    options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;

    const auto started = testScene.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner);
    ASSERT_TRUE(started.IsOk()) << started.GetError().Message();

    auto cameraView = MakeExternalCameraView();
    ASSERT_TRUE(cameraView.IsOk()) << cameraView.GetError().Message();

    // One extracted product frame populates the evictable cache (two meshes, three materials) and
    // the pinned entries (inert environment, explicit standard PBR fallback textures).
    auto captureStarted = evidence.MarkCaptureStarted();
    ASSERT_TRUE(captureStarted.IsOk()) << captureStarted.GetError().Message();
    auto image =
        RenderAndReadViewport(platform, device, setup.context.primaryPresentationTarget,
                              *testScene.runtime, *testScene.lifecycle, cameraView.Unwrap());
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    const auto viewport = std::move(image).Unwrap();
    auto actualEvidence = evidence.WriteRgba8Ppm("actual/viewport.ppm", viewport.width,
                                                 viewport.height, viewport.pixels);
    ASSERT_TRUE(actualEvidence.IsOk()) << actualEvidence.GetError().Message();
    if (timing && !expectEviction) {
        ASSERT_TRUE(setup.context.gpuRuntime->GetLocalVramBudget().available);
        ASSERT_NO_FATAL_FAILURE(
            MeasureForwardBudgetRefresh(testScene, cameraView.Unwrap(), nativeQueryUs));
        ASSERT_TRUE(testScene.Shutdown().IsOk());
        EXPECT_TRUE(evidence.MarkEvidenceReady().IsOk());
        EXPECT_TRUE(evidence.MarkCompleted().IsOk());
        return;
    }

    const auto before = testScene.runtime->GetFrameDiagnostics().residency;
    ASSERT_EQ(before.cumulative.evictionsPerformed, 0U);
    ASSERT_GT(before.current.meshCount, 0U);
    ASSERT_GT(before.current.materialCount, 0U);
    ASSERT_GT(before.current.residentBytes, 0U);
    ASSERT_GE(before.current.textureCount, 4U)
        << "standard PBR fallback textures must be resident before pressure";
    ASSERT_GE(before.current.environmentCount, 1U)
        << "inert environment must be resident before pressure";

    for (std::uint64_t tick = 0; tick < kBelowAgeGateTicks; ++tick) {
        auto tickResult = RunEmptyRuntimeFrame(*testScene.lifecycle, *testScene.runtime);
        ASSERT_TRUE(tickResult.IsOk()) << tickResult.GetError().Message();
    }
    const auto belowAgeGate = testScene.runtime->GetFrameDiagnostics().residency;
    EXPECT_EQ(belowAgeGate.appliedFrameIndex, before.appliedFrameIndex + kBelowAgeGateTicks);
    EXPECT_EQ(belowAgeGate.cumulative.evictionsPerformed, 0U)
        << "residency records must survive below kMinimumEvictionAgeFrames";
    EXPECT_EQ(belowAgeGate.current.meshCount, before.current.meshCount);
    EXPECT_EQ(belowAgeGate.current.materialCount, before.current.materialCount);
    EXPECT_EQ(belowAgeGate.current.residentBytes, before.current.residentBytes);

    // Forward's product frame lifecycle intentionally permits only one unretired CPU frame.
    // Hold a separate native submission to exercise eviction before its Graphics frontier retires.
    // Defer the fixture's waiting/capture work until after observing the pressure boundary.
    std::optional<PendingForwardSubmission> gate;
    rhi::GpuProgressValue pending;
    if (expectEviction) {
        gate.emplace(device);
        const auto submitted = gate->Submit(setup.context.primaryPresentationTarget);
        ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
        pending = device.GetLastSubmittedGpuProgress();
        ASSERT_NE(pending.value, 0U);
        ASSERT_FALSE(device.IsGpuProgressRetired(pending));
    }
    setPressure(expectEviction ? 80 : 40);
    ASSERT_EQ(setup.context.gpuRuntime->GetLocalVramBudget().pressure, pressureLevel);
    ASSERT_TRUE(RunEmptyRuntimeFrame(*testScene.lifecycle, *testScene.runtime).IsOk());
    const auto firstTick = testScene.runtime->GetFrameDiagnostics().residency;
    EXPECT_LE(firstTick.cumulative.evictionsPerformed, 1U);
    setPressure(expectEviction ? 90 : 40);
    ASSERT_EQ(setup.context.gpuRuntime->GetLocalVramBudget().pressure,
              expectEviction ? rhi::GpuMemoryPressureLevel::Critical : pressureLevel);
    const auto pressureStart = std::chrono::steady_clock::now();
    for (std::uint64_t tick = 1; tick < kPressureAgeGateTicks; ++tick) {
        const auto previous =
            testScene.runtime->GetFrameDiagnostics().residency.cumulative.evictionsPerformed;
        auto tickResult = RunEmptyRuntimeFrame(*testScene.lifecycle, *testScene.runtime);
        ASSERT_TRUE(tickResult.IsOk()) << tickResult.GetError().Message();
        EXPECT_LE(testScene.runtime->GetFrameDiagnostics().residency.cumulative.evictionsPerformed -
                      previous,
                  4U);
    }
    const auto after = testScene.runtime->GetFrameDiagnostics().residency;
    EXPECT_EQ(after.appliedFrameIndex,
              before.appliedFrameIndex + kBelowAgeGateTicks + kPressureAgeGateTicks);

    EXPECT_GE(after.current.environmentCount, 1U)
        << "inert environment is hard-pinned against memory pressure";
    EXPECT_EQ(after.current.environmentBytes, before.current.environmentBytes);
    EXPECT_GE(after.current.textureCount, 4U)
        << "explicit fallback textures are hard-pinned against memory pressure";
    EXPECT_EQ(after.current.textureBytes, before.current.textureBytes);

    if (expectEviction) {
        EXPECT_GT(after.cumulative.evictionsPerformed, 0U);
        EXPECT_GT(after.cumulative.evictedBytes, 0U);
        EXPECT_LT(after.current.meshCount, before.current.meshCount);
        EXPECT_LT(after.current.materialCount, before.current.materialCount);
        EXPECT_LT(after.current.residentBytes, before.current.residentBytes);
    } else {
        EXPECT_EQ(after.cumulative.evictionsPerformed, 0U)
            << "Normal pressure must not evict aged residency records";
        EXPECT_EQ(after.current.meshCount, before.current.meshCount);
        EXPECT_EQ(after.current.materialCount, before.current.materialCount);
        EXPECT_EQ(after.current.residentBytes, before.current.residentBytes);
    }
    const auto pressureElapsed =
        std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - pressureStart);
    const auto frontier = device.GetLastSubmittedGpuProgress();
    if (expectEviction) {
        EXPECT_EQ(frontier, pending);
        EXPECT_FALSE(device.IsGpuProgressRetired(pending));
    }
    const auto pressureLedger = setup.context.gpuRuntime->CaptureLedgerSnapshot();
    std::printf(
        "[Residency pressure] eviction=%llu progress=%llu retired-frontier=%d phase_us=%.3f\n",
        static_cast<unsigned long long>(after.cumulative.evictionsPerformed),
        static_cast<unsigned long long>(frontier.value),
        device.IsGpuProgressRetired(frontier) ? 1 : 0, pressureElapsed.count());
    if (gate) {
        gate->Open();
        ASSERT_FALSE(gate->Expired())
            << "The pressure path failed to return before the host watchdog";
        ASSERT_TRUE(gate->SignalSucceeded());
        device.WaitIdle();
        ASSERT_TRUE(device.IsGpuProgressRetired(pending));
        setup.context.gpuRuntime->CollectRetired();
        // Pair the standalone submission to keep the two native slots aligned with Forward's
        // cursor.
        ASSERT_TRUE(SubmitPresentationClearFrame(device, setup.context.primaryPresentationTarget,
                                                 {0, 0, 0, 1})
                        .IsOk());
        device.WaitIdle();
    }

    setPressure(40);
    ASSERT_EQ(setup.context.gpuRuntime->GetLocalVramBudget().pressure,
              rhi::GpuMemoryPressureLevel::Normal);
    auto copies = pressureLedger.indexedMaterialRowCopies;
    for (int frame = 0; frame < 3; ++frame) {
        const auto reentry =
            RenderAndReadViewport(platform, device, setup.context.primaryPresentationTarget,
                                  *testScene.runtime, *testScene.lifecycle, cameraView.Unwrap());
        ASSERT_TRUE(reentry.IsOk()) << reentry.GetError().Message();
        EXPECT_EQ(reentry.Unwrap().pixels, viewport.pixels) << frame;
        const auto diagnostics = testScene.runtime->GetFrameDiagnostics().residency;
        EXPECT_EQ(diagnostics.cumulative.evictionsPerformed, after.cumulative.evictionsPerformed);
        EXPECT_EQ(diagnostics.current.materialCount, before.current.materialCount);
        EXPECT_EQ(diagnostics.current.meshCount, before.current.meshCount);
        const auto ledger = setup.context.gpuRuntime->CaptureLedgerSnapshot();
        if (expectEviction && frame == 0)
            EXPECT_GT(ledger.indexedMaterialRowCopies, copies);
        if (frame == 2)
            EXPECT_EQ(ledger.indexedMaterialRowCopies, copies) << "Both physical versions are warm";
        EXPECT_EQ(ledger.indexedSelectorUploads, pressureLedger.indexedSelectorUploads);
        copies = ledger.indexedMaterialRowCopies;
    }
    EXPECT_EQ(queries, 4U);

    const std::string comparisonMetadata = "{\n"
                                           "  \"schemaVersion\": 1,\n"
                                           "  \"comparison\": \"residency-pressure-eviction\",\n"
                                           "  \"pressureLevel\": \"" +
                                           std::string(expectEviction ? "Warning" : "Normal") +
                                           "\",\n"
                                           "  \"belowAgeGateTicks\": " +
                                           std::to_string(kBelowAgeGateTicks) +
                                           ",\n"
                                           "  \"pressureAgeGateTicks\": " +
                                           std::to_string(kPressureAgeGateTicks) +
                                           ",\n"
                                           "  \"evictionsPerformed\": " +
                                           std::to_string(after.cumulative.evictionsPerformed) +
                                           ",\n"
                                           "  \"evictedBytes\": " +
                                           std::to_string(after.cumulative.evictedBytes) +
                                           ",\n"
                                           "  \"residentBytesBefore\": " +
                                           std::to_string(before.current.residentBytes) +
                                           ",\n"
                                           "  \"residentBytesAfter\": " +
                                           std::to_string(after.current.residentBytes) +
                                           "\n"
                                           "}\n";
    auto comparisonEvidence = evidence.WriteText("metadata/comparison.json", comparisonMetadata);
    ASSERT_TRUE(comparisonEvidence.IsOk()) << comparisonEvidence.GetError().Message();
    auto evidenceReady = evidence.MarkEvidenceReady();
    ASSERT_TRUE(evidenceReady.IsOk()) << evidenceReady.GetError().Message();

    auto shutdown = testScene.Shutdown();
    EXPECT_TRUE(shutdown.IsOk()) << shutdown.GetError().Message();
    auto evidenceCompleted = evidence.MarkCompleted();
    EXPECT_TRUE(evidenceCompleted.IsOk()) << evidenceCompleted.GetError().Message();
}

void RunLitAndWireframeCapture() {
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext({
        .windowTitle = "Forward view shading",
        .width = 128,
        .height = 128,
        .validationPolicy = duct::rhi::ValidationPolicy::Required,
        .preferredBackend = kBackend,
        .surfaceIntent = kSurfaceIntent,
        .indexedTable = duct::rhi::IndexedTableReservation{},
    });
    if (setup.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        GTEST_SKIP() << setup.message;
    }
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
    auto& device = *setup.context.device;
    validation.Arm(device, kBackend);
    if (!device.GetFeatureProfile().supportsWireframeFill) {
        GTEST_SKIP() << "device does not enable wireframe fill";
    }
    duct::tests::rendering::ForwardGpuScene scene;
    const AssetId meshId{0x3101, 0};
    const AssetId materialId{0x3102, 0};
    RegisterMesh(scene.resources, scene.assets, meshId, "/test/triangle.mesh",
                 MeshResource({{{-0.8F, -0.7F, 0}, {0, 0, 1}, {0, 0}, {1, 0, 0, 1}},
                               {{0.8F, -0.7F, 0}, {0, 0, 1}, {1, 0}, {1, 0, 0, 1}},
                               {{0, 0.8F, 0}, {0, 0, 1}, {0.5F, 1}, {1, 0, 0, 1}}},
                              {0, 1, 2}, std::vector<MeshResource::SubMesh>{{0, 3, 0}}));
    RegisterMaterial(scene.resources, scene.assets, materialId, "/test/triangle.material",
                     {1, 0, 0, 1}, MaterialAlphaMode::Opaque);
    AddAmbientOnlyLight(scene.scene, scene.world);
    AddRenderable(scene.scene, scene.world, meshId, materialId, 0);
    duct::render_runtime::CreateOptions options;
    options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
    auto started = scene.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner);
    ASSERT_TRUE(started.IsOk()) << started.GetError().Message();
    auto camera = MakeExternalCameraView();
    ASSERT_TRUE(camera.IsOk()) << camera.GetError().Message();
    std::vector<duct::render_runtime::ViewRequest> views{
        {.outputId = {"forward_transparency.viewport"},
         .camera = duct::render_runtime::ViewExternalCamera{camera.Unwrap()},
         .extent = {kCaptureWidth, kCaptureHeight},
         .enableDepthNormalPrepass = true},
        {.outputId = {"forward_transparency.wireframe"},
         .camera = duct::render_runtime::ViewExternalCamera{camera.Unwrap()},
         .shading = duct::render_runtime::ViewWireframeShading{{0, 1, 0, 1}},
         .extent = {kCaptureWidth, kCaptureHeight}}};
    auto lit = RenderAndReadViewport(
        *setup.context.platform, device, setup.context.primaryPresentationTarget, *scene.runtime,
        *scene.lifecycle, camera.Unwrap(), {}, views, nullptr, {}, nullptr, {},
        [&](duct::frame_graph::Graph& graph) -> duct::Result<void> {
            EXPECT_TRUE(scene.runtime->GetPublishedSceneViewNormal(views[0].outputId).has_value());
            EXPECT_FALSE(scene.runtime->GetPublishedSceneViewNormal(views[1].outputId).has_value());
            EXPECT_TRUE(
                std::ranges::none_of(graph.GetBuilder().GetDeclarations(), [&](const auto& pass) {
                    return pass.name == "scene_depth_normal/" + views[1].outputId.value;
                }));
            return duct::Result<void>::Ok();
        });
    ASSERT_TRUE(lit.IsOk()) << lit.GetError().Message();
    auto wireframe = ReadViewportColor(device, *scene.runtime, views[1].outputId);
    ASSERT_TRUE(wireframe.IsOk()) << wireframe.GetError().Message();
    const auto clear = ReadPixel(lit.Unwrap(), 0, 0);
    const auto litCenter = ReadPixel(lit.Unwrap(), 64, 64);
    const auto wireframeCenter = ReadPixel(wireframe.Unwrap(), 64, 64);
    EXPECT_NE(litCenter.r, clear.r);
    // One UNorm8 step allows rounding of the same tonemapped clear through the HDR target.
    EXPECT_NEAR(wireframeCenter.r, clear.r, 1);
    EXPECT_NEAR(wireframeCenter.g, clear.g, 1);
    EXPECT_NEAR(wireframeCenter.b, clear.b, 1);
    EXPECT_EQ(wireframeCenter.a, 255);
    std::size_t greenPixels = 0;
    for (std::uint32_t y = 0; y < kCaptureHeight; ++y) {
        for (std::uint32_t x = 0; x < kCaptureWidth; ++x) {
            const auto pixel = ReadPixel(wireframe.Unwrap(), x, y);
            if (pixel.g > pixel.r + 32 && pixel.g > pixel.b + 32) {
                ++greenPixels;
            }
        }
    }
    EXPECT_GE(greenPixels, 32U);
    auto stopped = scene.Shutdown();
    EXPECT_TRUE(stopped.IsOk()) << stopped.GetError().Message();
}

void RunMaterialRasterizationCapture() {
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext({
        .windowTitle = "Forward material rasterization",
        .width = 128,
        .height = 128,
        .validationPolicy = duct::rhi::ValidationPolicy::Required,
        .preferredBackend = kBackend,
        .surfaceIntent = kSurfaceIntent,
        .indexedTable = duct::rhi::IndexedTableReservation{},
    });
    if (setup.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        GTEST_SKIP() << setup.message;
    }
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
    auto& device = *setup.context.device;
    validation.Arm(device, kBackend);
    struct Case {
        const char* name;
        bool doubleSided;
        bool backView;
        float scaleX;
        MaterialAlphaMode alphaMode;
        float alpha;
        bool visible;
        float emissive = 0;
    };
    const std::array cases{
        Case{"front single", false, false, 1, MaterialAlphaMode::Opaque, 1, true},
        Case{"back single", false, true, 1, MaterialAlphaMode::Opaque, 1, false},
        Case{"back double", true, true, 1, MaterialAlphaMode::Opaque, 1, true},
        Case{"mirrored single", false, false, -1, MaterialAlphaMode::Opaque, 1, true},
        Case{"mirrored back double", true, true, -1, MaterialAlphaMode::Opaque, 1, true},
        Case{"mask below", false, false, 1, MaterialAlphaMode::Mask, 0.25F, false},
        Case{"mask above", false, false, 1, MaterialAlphaMode::Mask, 0.75F, true},
        Case{"emissive without texture", false, false, 1, MaterialAlphaMode::Opaque, 1, true, 4},
        Case{"blend formula", false, false, 1, MaterialAlphaMode::Blend, 0.25F, true, 4},
    };
    Rgba8 frontColor{};
    for (const auto& test : cases) {
        SCOPED_TRACE(test.name);
        duct::tests::rendering::ForwardGpuScene scene;
        const AssetId meshId{0x4101, 0};
        const AssetId materialId{0x4102, 0};
        RegisterMesh(scene.resources, scene.assets, meshId, "/test/quad.mesh",
                     MakeQuadMesh(-0.8F, 0.8F, -0.8F, 0.8F));
        auto material = scene.resources.RegisterLoaded<MaterialResource>(
            "/test/raster.material",
            MaterialResource({1, 0, 0, test.alpha}, 0, 1, 0, {test.emissive, 0, 0}, {},
                             test.alphaMode, 0.5F, test.doubleSided));
        ASSERT_TRUE(material.IsOk());
        ASSERT_TRUE(scene.assets
                        .RegisterAsset(materialId, "/test/raster.material",
                                       duct::resource::Traits<MaterialResource>::GetTypeHash())
                        .IsOk());
        auto entity = scene.scene.CreateEntity();
        ASSERT_TRUE(entity.IsOk());
        duct::scene::Transform transform;
        transform.scale = {test.scaleX, 1, 1};
        ASSERT_TRUE(scene.scene.SetTransform(entity.Unwrap(), transform).IsOk());
        auto renderer = scene.world.AddComponent<duct::scene::MeshRenderer>(entity.Unwrap());
        ASSERT_TRUE(renderer.IsOk());
        renderer.Unwrap().get().meshRef.assetId = meshId;
        renderer.Unwrap().get().materials = {duct::resource::Ref<MaterialResource>{materialId}};
        auto lightEntity = scene.scene.CreateEntity();
        ASSERT_TRUE(lightEntity.IsOk());
        auto light = scene.world.AddComponent<duct::scene::DirectionalLight>(lightEntity.Unwrap());
        ASSERT_TRUE(light.IsOk());
        duct::scene::Transform lightPose;
        lightPose.rotation =
            duct::math::TryFromToRotation({0, 0, -1}, {0, 0, test.backView ? -1.0F : 1.0F})
                .Unwrap();
        ASSERT_TRUE(scene.scene.SetTransform(lightEntity.Unwrap(), lightPose).IsOk());
        light.Unwrap().get().color = {1, 1, 1};
        light.Unwrap().get().intensity = test.emissive > 0 ? 0.0F : 2.0F;
        light.Unwrap().get().ambientStrength = 0;
        duct::render_runtime::CreateOptions options;
        options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
        options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
        auto started = scene.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner);
        ASSERT_TRUE(started.IsOk()) << started.GetError().Message();
        auto camera = MakeExternalCameraView();
        ASSERT_TRUE(camera.IsOk());
        if (test.backView) {
            camera.Unwrap().cameraPosition = {0, 0, -5};
            camera.Unwrap().viewMatrix =
                float4x4::TryLookAt({0, 0, -5}, {0, 0, 0}, {0, 1, 0}).Unwrap();
            camera.Unwrap().viewProjectionMatrix =
                camera.Unwrap().projectionMatrix * camera.Unwrap().viewMatrix;
        }
        auto image = RenderAndReadViewport(
            *setup.context.platform, device, setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, camera.Unwrap(), {},
            {{.outputId = {"forward_transparency.viewport"},
              .camera = duct::render_runtime::ViewExternalCamera{camera.Unwrap()},
              .extent = {kCaptureWidth, kCaptureHeight},
              .clearColor = {0, 0, 0.25F, 1}}});
        ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
        const auto center = ReadPixel(image.Unwrap(), 64, 64);
        const auto clear = ReadPixel(image.Unwrap(), 0, 0);
        if (test.visible) {
            EXPECT_GT(center.r, clear.r + 80);
            if (test.name == std::string_view{"front single"}) {
                frontColor = center;
            } else if (test.alphaMode == MaterialAlphaMode::Blend) {
                // HDR red = 4 * .25 = 1; blue = .25 * (1 - .25) = .1875.
                // ACES + UNorm8 gives (205, 0, 71); two steps cover half-float/UNorm rounding.
                EXPECT_NEAR(center.r, 205, 2);
                EXPECT_NEAR(center.g, 0, 2);
                EXPECT_NEAR(center.b, 71, 2);
            } else if (test.emissive > 0) {
                EXPECT_NEAR(center.r, 248, 1) << "HDR emission 4 must survive a null texture slot";
                EXPECT_EQ(center.g, 0);
                EXPECT_EQ(center.b, 0);
            } else {
                // Two UNorm8 steps cover raster/lighting rounding, not a missing back-face flip.
                EXPECT_NEAR(center.r, frontColor.r, 2);
                EXPECT_NEAR(center.g, frontColor.g, 2);
                EXPECT_NEAR(center.b, frontColor.b, 2);
            }
        } else {
            EXPECT_NEAR(center.r, clear.r, 1);
            EXPECT_NEAR(center.g, clear.g, 1);
            EXPECT_NEAR(center.b, clear.b, 1);
        }
        EXPECT_TRUE(scene.Shutdown().IsOk());
    }
}

void RunMaterialSamplingCapture() {
    using duct::resource::TextureResource;
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext({
        .windowTitle = "Forward texture sampling",
        .width = 128,
        .height = 128,
        .validationPolicy = duct::rhi::ValidationPolicy::Required,
        .preferredBackend = kBackend,
        .surfaceIntent = kSurfaceIntent,
        .indexedTable = duct::rhi::IndexedTableReservation{},
    });
    if (setup.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        GTEST_SKIP() << setup.message;
    }
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
    auto& device = *setup.context.device;
    validation.Arm(device, kBackend);
    const auto capture =
        [&](MeshResource mesh, TextureResource texture, duct::resource::TextureSampling sampling,
            const duct::scene::CameraView& camera) -> duct::Result<ViewportReadback> {
        duct::tests::rendering::ForwardGpuScene scene;
        const AssetId meshId{0x5101, 0}, materialId{0x5102, 0}, textureId{0x5103, 0};
        DUCT_TRY_ASSIGN(auto meshHandle, scene.resources.RegisterLoaded<MeshResource>(
                                             "/test/sampling.mesh", std::move(mesh)));
        (void)meshHandle;
        DUCT_TRY(scene.assets.RegisterAsset(meshId, "/test/sampling.mesh",
                                            duct::resource::Traits<MeshResource>::GetTypeHash()));
        DUCT_TRY_ASSIGN(auto textureHandle, scene.resources.RegisterLoaded<TextureResource>(
                                                "/test/sampling.texture", std::move(texture)));
        (void)textureHandle;
        DUCT_TRY(
            scene.assets.RegisterAsset(textureId, "/test/sampling.texture",
                                       duct::resource::Traits<TextureResource>::GetTypeHash()));
        duct::resource::MaterialTextureSlots slots;
        slots.emissiveMap.texture.assetId = textureId;
        slots.emissiveMap.sampling = sampling;
        DUCT_TRY_ASSIGN(auto materialHandle,
                        scene.resources.RegisterLoaded<MaterialResource>(
                            "/test/sampling.material",
                            MaterialResource({0, 0, 0, 1}, 0, 1, 0, {1, 1, 1}, slots)));
        (void)materialHandle;
        DUCT_TRY(
            scene.assets.RegisterAsset(materialId, "/test/sampling.material",
                                       duct::resource::Traits<MaterialResource>::GetTypeHash()));
        AddRenderable(scene.scene, scene.world, meshId, materialId, 0);
        duct::render_runtime::CreateOptions options;
        options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
        options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
        DUCT_TRY(scene.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner));
        DUCT_TRY_ASSIGN(
            auto image,
            RenderAndReadViewport(*setup.context.platform, device,
                                  setup.context.primaryPresentationTarget, *scene.runtime,
                                  *scene.lifecycle, camera, {},
                                  {{.outputId = {"forward_transparency.viewport"},
                                    .camera = duct::render_runtime::ViewExternalCamera{camera},
                                    .extent = {kCaptureWidth, kCaptureHeight},
                                    .clearColor = {0, 0, 0, 1}}}));
        DUCT_TRY(scene.Shutdown());
        return duct::Result<ViewportReadback>::Ok(std::move(image));
    };
    const auto checker = [] {
        std::vector<std::byte> bytes;
        for (std::uint32_t size = 512; size > 0; size /= 2) {
            for (std::uint32_t y = 0; y < size; ++y)
                for (std::uint32_t x = 0; x < size; ++x) {
                    const auto value = static_cast<unsigned char>(
                        size == 512 ? (((x / 2 + y / 2) % 2) * 255) : 188);
                    for (int channel = 0; channel < 3; ++channel)
                        bytes.push_back(std::byte{value});
                    bytes.push_back(std::byte{255});
                }
        }
        return TextureResource(512, 512, duct::resource::TextureFormat::R8G8B8A8_SRGB,
                               std::move(bytes), 10);
    };
    const auto plane = [] {
        return MeshResource({{{-6, 0, 4}, {0, 1, 0}, {0, 0}, {1, 0, 0, 1}},
                             {{6, 0, 4}, {0, 1, 0}, {64, 0}, {1, 0, 0, 1}},
                             {{6, 0, -40}, {0, 1, 0}, {64, 256}, {1, 0, 0, 1}},
                             {{-6, 0, -40}, {0, 1, 0}, {0, 256}, {1, 0, 0, 1}}},
                            {0, 1, 2, 0, 2, 3}, std::vector<MeshResource::SubMesh>{{0, 6, 0}});
    };
    auto cameraResult = MakeExternalCameraView();
    ASSERT_TRUE(cameraResult.IsOk());
    auto camera = cameraResult.Unwrap();
    camera.cameraPosition = {0, 3, 6};
    camera.viewMatrix = float4x4::TryLookAt({0, 3, 6}, {0, 0, -15}, {0, 1, 0}).Unwrap();
    camera.projectionMatrix = float4x4::TryPerspective(0.785398163F, 1, 0.1F, 100).Unwrap();
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    duct::resource::TextureSampling mip0Sampling;
    mip0Sampling.sampler.minFilter = duct::resource::TextureMinFilter::Linear;
    auto mip0 = capture(plane(), checker(), mip0Sampling, camera);
    ASSERT_TRUE(mip0.IsOk()) << mip0.GetError().Message();
    auto mip = capture(plane(), checker(), {}, camera);
    ASSERT_TRUE(mip.IsOk()) << mip.GetError().Message();
    const auto variance = [](const ViewportReadback& image) {
        double sum = 0, squared = 0;
        std::size_t count = 0;
        for (std::uint32_t y = 55; y < 85; ++y)
            for (std::uint32_t x = 48; x < 80; ++x) {
                const double value = ReadPixel(image, x, y).r;
                sum += value;
                squared += value * value;
                ++count;
            }
        return squared / static_cast<double>(count) - std::pow(sum / static_cast<double>(count), 2);
    };
    const double mip0Variance = variance(mip0.Unwrap());
    const double mipVariance = variance(mip.Unwrap());
    std::printf("[sampling] mip0 variance=%.6f mip variance=%.6f\n", mip0Variance, mipVariance);
    // The region is inside the distant slanted plane. A flat/blank draw cannot satisfy
    // the first threshold; using mip 0 for both draws cannot satisfy the reduction.
    EXPECT_GT(mip0Variance, 100.0);
    EXPECT_LT(mipVariance, mip0Variance * 0.2);

    std::vector<std::byte> quadrants;
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            quadrants.push_back(std::byte{static_cast<unsigned char>(x < 2 ? 255 : 0)});
            quadrants.push_back(std::byte{static_cast<unsigned char>(y < 2 ? 255 : 0)});
            quadrants.push_back(std::byte{0});
            quadrants.push_back(std::byte{255});
        }
    duct::resource::TextureSampling transformed;
    transformed.sampler.magFilter = duct::resource::TextureFilter::Nearest;
    transformed.sampler.minFilter = duct::resource::TextureMinFilter::Nearest;
    transformed.transform = {.offset = {0.2F, 0.1F}, .rotation = 0.7F, .scale = {1.5F, 0.75F}};
    auto front = MakeExternalCameraView();
    ASSERT_TRUE(front.IsOk());
    auto image = capture(
        MakeQuadMesh(-0.8F, 0.8F, -0.8F, 0.8F),
        TextureResource(4, 4, duct::resource::TextureFormat::R8G8B8A8_SRGB, std::move(quadrants)),
        transformed, front.Unwrap());
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    for (std::uint32_t y : {32U, 48U, 64U, 80U, 96U})
        for (std::uint32_t x : {32U, 48U, 64U, 80U, 96U}) {
            const float u = (2 * (static_cast<float>(x) + 0.5F) / 128 - 1 + 0.8F) / 1.6F;
            const float v = (1 - 2 * (static_cast<float>(y) + 0.5F) / 128 + 0.8F) / 1.6F;
            const float tx = 0.2F + std::cos(0.7F) * 1.5F * u - std::sin(0.7F) * 0.75F * v;
            const float ty = 0.1F + std::sin(0.7F) * 1.5F * u + std::cos(0.7F) * 0.75F * v;
            const bool red = tx - std::floor(tx) < 0.5F;
            const bool green = ty - std::floor(ty) < 0.5F;
            const auto actual = ReadPixel(image.Unwrap(), x, y);
            // ACES(1)*255 = 204.97, two UNorm8 steps cover raster/half-float rounding.
            EXPECT_NEAR(actual.r, red ? 205 : 0, 2) << x << "," << y;
            EXPECT_NEAR(actual.g, green ? 205 : 0, 2) << x << "," << y;
            EXPECT_NEAR(actual.b, 0, 2);
        }
    // Explicit nearest must survive automatic mip/aniso policy all the way through the native
    // backend. Magnification uses mip 0, so lower levels cannot explain a blurred result.
    for (const auto minFilter : {duct::resource::TextureMinFilter::NearestMipmapLinear,
                                 duct::resource::TextureMinFilter::LinearMipmapLinear}) {
        auto sampling = transformed;
        sampling.sampler.minFilter = minFilter;
        std::vector<std::byte> pixels;
        for (std::uint32_t y = 0; y < 4; ++y)
            for (std::uint32_t x = 0; x < 4; ++x) {
                pixels.push_back(x < 2 ? std::byte{255} : std::byte{0});
                pixels.push_back(y < 2 ? std::byte{255} : std::byte{0});
                pixels.push_back(std::byte{0});
                pixels.push_back(std::byte{255});
            }
        pixels.resize(84, std::byte{0});
        auto nearest = capture(MakeQuadMesh(-0.8F, 0.8F, -0.8F, 0.8F),
                               TextureResource(4, 4, duct::resource::TextureFormat::R8G8B8A8_SRGB,
                                               std::move(pixels), 3),
                               sampling, front.Unwrap());
        ASSERT_TRUE(nearest.IsOk()) << nearest.GetError().Message();
        int maximumDifference = 0;
        for (std::uint32_t y = 20; y < 108; ++y)
            for (std::uint32_t x = 20; x < 108; ++x) {
                const auto actual = ReadPixel(nearest.Unwrap(), x, y);
                const auto expected = ReadPixel(image.Unwrap(), x, y);
                maximumDifference =
                    (std::max)({maximumDifference, std::abs(int(actual.r) - int(expected.r)),
                                std::abs(int(actual.g) - int(expected.g))});
            }
        EXPECT_LE(maximumDifference, 1);
    }
}

#if defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
TEST(D3D12ForwardPipeline, MipFilteringAndPerSlotUvTransform) {
    RunMaterialSamplingCapture();
}
TEST(D3D12ForwardPipeline, MaterialCullMaskAndReflectedWorldNormals) {
    RunMaterialRasterizationCapture();
}
TEST(D3D12ForwardPipeline, LitAndWireframeViewsProduceDistinctOutputs) {
    RunLitAndWireframeCapture();
}
TEST(D3D12ForwardPipeline, ReadOnlyDepthPreservesSampledValuesAndRejectsWritingPipeline) {
    VerifyReadOnlyDepthPreservation();
}
TEST(D3D12ForwardPipeline, SortedBlendAndDepthReadReachViewportReadback) {
    RunForwardDepthCapture(false);
}
TEST(D3D12ForwardPipeline, TransparentGridOutlinePreservesDepthClassification) {
    RunForwardDepthCapture(true);
}
TEST(D3D12ForwardPipeline, WarningPressureEvictsAgedResidencyAndKeepsPins) {
    RunAgedResidencyPressureScenario(duct::gpu_runtime::MemoryPressureLevel::Warning, true);
}
TEST(D3D12ForwardPipeline, NormalPressureKeepsAgedResidencyResident) {
    RunAgedResidencyPressureScenario(duct::gpu_runtime::MemoryPressureLevel::Normal, false);
}
#else
TEST(ForwardTransparency, MipFilteringAndPerSlotUvTransform) {
    RunMaterialSamplingCapture();
}
TEST(ForwardTransparency, MaterialCullMaskAndReflectedWorldNormals) {
    RunMaterialRasterizationCapture();
}
TEST(ForwardTransparency, LitAndWireframeViewsProduceDistinctOutputs) {
    RunLitAndWireframeCapture();
}
TEST(ForwardTransparency, ReadOnlyDepthPreservesSampledValuesAndRejectsWritingPipeline) {
    VerifyReadOnlyDepthPreservation();
}
TEST(ForwardTransparency, SortedBlendAndDepthReadReachViewportReadback) {
    RunForwardDepthCapture(false);
}
TEST(ForwardTransparency, TransparentGridOutlinePreservesDepthClassification) {
    RunForwardDepthCapture(true);
}
TEST(ForwardTransparency, WarningPressureEvictsAgedResidencyAndKeepsPins) {
    RunAgedResidencyPressureScenario(duct::gpu_runtime::MemoryPressureLevel::Warning, true);
}
TEST(ForwardTransparency, NormalPressureKeepsAgedResidencyResident) {
    RunAgedResidencyPressureScenario(duct::gpu_runtime::MemoryPressureLevel::Normal, false);
}
#endif

} // namespace duct::tests::rendering::forward_fixture
