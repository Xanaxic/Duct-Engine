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

TEST_F(ForwardReflectionBake, ClearWithAutoPreviewKeepsMovingViewsEqualToNoVolume) {
    AddReceiver();
    const AssetId white{0x7b93, 1};
    RegisterMaterial(scene.resources, scene.assets, white, "/capture/clear_diffuse", {1, 1, 1, 1},
                     MaterialAlphaMode::Opaque);
    scene.world.ForEachEntityWith<duct::scene::MeshRenderer>([&](auto entity, auto& mesh) {
        if (entity != room)
            mesh.materials = {{.assetId = white}};
    });
    const auto volumeEntity = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<duct::scene::IrradianceVolume>(volumeEntity).IsOk());
    ASSERT_TRUE(scene.scene.SetTransform(volumeEntity, {.scale = {1, 1, 1}}).IsOk());
    UseProjectSource();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    for (int frame = 0;
         frame < 240 && bake->Status().phase != duct::editor::LightingBakePhase::Complete;
         ++frame) {
        ASSERT_TRUE(bake->Poll().IsOk());
        ASSERT_TRUE(Draw().IsOk());
    }
    ASSERT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    ASSERT_NO_FATAL_FAILURE(PublishFinal());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->IrradianceForFrame());
    bake->SetAutoPreview(true);
    ASSERT_TRUE(bake->Clear().IsOk());
    std::vector<ViewportReadback> cleared;
    for (int frame = 0; frame < 4; ++frame) {
        SCOPED_TRACE(frame);
        camera.cameraPosition = {.01F * frame, 0, 1};
        camera.viewMatrix =
            float4x4::TryLookAt(camera.cameraPosition, {0, 0, 0}, {0, 1, 0}).Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        ASSERT_FALSE(bake->HasWork()) << "Clear is not an Auto Preview input";
        EXPECT_FALSE(bake->IrradianceForFrame());
        auto preview = bake->PreviewForFrame();
        ASSERT_TRUE(preview.IsOk());
        EXPECT_FALSE(preview.Unwrap());
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << duct::FormatError(image.GetError());
        cleared.push_back(std::move(image).Unwrap());
    }
    ASSERT_TRUE(scene.world.RemoveComponent<duct::scene::IrradianceVolume>(volumeEntity).IsOk());
    for (int frame = 0; frame < 4; ++frame) {
        SCOPED_TRACE(frame);
        camera.cameraPosition = {.01F * frame, 0, 1};
        camera.viewMatrix =
            float4x4::TryLookAt(camera.cameraPosition, {0, 0, 0}, {0, 1, 0}).Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        auto reference = Draw();
        ASSERT_TRUE(reference.IsOk()) << duct::FormatError(reference.GetError());
        ASSERT_EQ(reference.Unwrap().pixels.size(), cleared[frame].pixels.size());
        for (std::size_t pixel = 0; pixel < cleared[frame].pixels.size(); ++pixel)
            ASSERT_NEAR(std::to_integer<int>(cleared[frame].pixels[pixel]),
                        std::to_integer<int>(reference.Unwrap().pixels[pixel]), 1)
                << "RGBA byte " << pixel;
    }
}

TEST_F(ForwardReflectionBake, ReflectionEditsReuseGiAndGeometryEditsRestartCapture) {
    const auto volumeEntity = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<duct::scene::IrradianceVolume>(volumeEntity).IsOk());
    ASSERT_TRUE(scene.scene.SetTransform(volumeEntity, {.scale = {1, 1, 1}}).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->AutoPreview());
    Request();
    const auto finish = [&](bool expectGi) {
        bool sawGi = false, sawReflection = false;
        for (int frame = 0;
             frame < 240 && bake->Status().phase != duct::editor::LightingBakePhase::Complete;
             ++frame) {
            ASSERT_TRUE(bake->Poll().IsOk()) << bake->Status().diagnostic;
            const auto& status = bake->Status();
            sawGi |= (status.stage == duct::editor::LightingBakeStage::IrradiancePreview ||
                      status.stage == duct::editor::LightingBakeStage::IrradianceFinal) &&
                     status.totalProbes != 0;
            if (bake->Capture()) {
                const auto views = bake->Capture()->NextViews();
                ASSERT_TRUE(views.IsOk());
                for (const auto& view : views.Unwrap()) {
                    EXPECT_TRUE(view.request.captureReflectionRadiance);
                    sawReflection = true;
                    ASSERT_TRUE(view.request.irradianceVolume);
                }
            }
            auto image = Draw();
            ASSERT_TRUE(image.IsOk()) << duct::FormatError(image.GetError());
        }
        ASSERT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
        EXPECT_EQ(sawGi, expectGi);
        EXPECT_TRUE(sawReflection);
    };
    ASSERT_NO_FATAL_FAILURE(finish(true));
    const auto originalGi =
        scene.resources
            .Get(std::get<duct::resource::Handle<duct::resource::IrradianceVolumeResource>>(
                *bake->IrradianceForFrame()))
            .Unwrap()
            .get()
            .GetDesc()
            .irradiance;
    const auto before = *scene.world.TryGetComponent<duct::scene::Transform>(probeEntities[0]);
    auto after = before;
    after.position.x += .1F;
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<duct::editor_documents::SetTransformCommand>(
                                 *scene.scene.GetSceneId(probeEntities[0]), before, after),
                             document->CommandContext())
                    .IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->StatusText(), "Reflections out of date");
    ASSERT_TRUE(bake->IrradianceForFrame());
    EXPECT_EQ(scene.resources
                  .Get(std::get<duct::resource::Handle<duct::resource::IrradianceVolumeResource>>(
                      *bake->IrradianceForFrame()))
                  .Unwrap()
                  .get()
                  .GetDesc()
                  .irradiance,
              originalGi);
    Request();
    EXPECT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::Reflections);
    ASSERT_NO_FATAL_FAILURE(finish(false));
    EXPECT_EQ(scene.resources
                  .Get(std::get<duct::resource::Handle<duct::resource::IrradianceVolumeResource>>(
                      *bake->IrradianceForFrame()))
                  .Unwrap()
                  .get()
                  .GetDesc()
                  .irradiance,
              originalGi);
    // Both final stages already match. An unchanged incremental request must not start capture.
    const auto freshGi = bake->IrradianceForFrame();
    Request();
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Idle);
    EXPECT_EQ(bake->StatusText(), "Up to date.");
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_EQ(bake->IrradianceForFrame(), freshGi);
    bake->SetAutoPreview(true);
    auto next = after;
    next.position.z += .1F;
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<duct::editor_documents::SetTransformCommand>(
                                 *scene.scene.GetSceneId(probeEntities[0]), after, next),
                             document->CommandContext())
                    .IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::Reflections);
    ASSERT_NO_FATAL_FAILURE(finish(false));
    ASSERT_NO_FATAL_FAILURE(EditSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::IrradiancePreview);
    ASSERT_NO_FATAL_FAILURE(finish(true));
}

TEST_F(ForwardReflectionBake, StageFreshnessSurvivesReopenWithoutChangingSceneOrUndoFormats) {
    const auto volumeEntity = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<duct::scene::IrradianceVolume>(volumeEntity).IsOk());
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    for (int frame = 0;
         frame < 240 && bake->Status().phase != duct::editor::LightingBakePhase::Complete;
         ++frame) {
        ASSERT_TRUE(bake->Poll().IsOk());
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << duct::FormatError(image.GetError());
    }
    ASSERT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    ASSERT_NO_FATAL_FAILURE(PublishFinal());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->Status().published);
    ASSERT_TRUE(document->Save().IsOk());
    const auto sourceSequence = commands.SourceEditSequence();
    ASSERT_TRUE(bake->Shutdown().IsOk());
    bake.reset();
    ++generation;
    CreateDocument();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_TRUE(bake->StatusText().empty());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(commands.SourceEditSequence(), sourceSequence);
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->StatusText(), "Up to date.");
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->Capture(), nullptr);
    const auto before = *scene.world.TryGetComponent<duct::scene::Transform>(probeEntities[0]);
    auto after = before;
    after.position.x += .1F;
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<duct::editor_documents::SetTransformCommand>(
                                 *scene.scene.GetSceneId(probeEntities[0]), before, after),
                             document->CommandContext())
                    .IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->StatusText(), "Reflections out of date");
    Request();
    EXPECT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::Reflections);
    const auto views = bake->Capture()->NextViews();
    ASSERT_TRUE(views.IsOk());
    ASSERT_FALSE(views.Unwrap().empty());
    EXPECT_TRUE(views.Unwrap().front().request.irradianceVolume);
}

TEST_F(ForwardReflectionBake, DeletedGiAuthorIsNotReusedByReflectionAndUndoRestoresIt) {
    using namespace duct;
    const AssetId white{0x7ba5, 1};
    RegisterMaterial(scene.resources, scene.assets, white, "/capture/gi_delete_white", {1, 1, 1, 1},
                     MaterialAlphaMode::Opaque, true);
    auto* walls = scene.world.TryGetComponent<scene::MeshRenderer>(room);
    ASSERT_NE(walls, nullptr);
    for (auto& material : walls->materials)
        material.assetId = white;
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    Request();
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto baseline = bake->CompleteResources();
    const std::vector<resource::ReflectionProbeData> withoutGi(baseline.begin(), baseline.end());
    ASSERT_FALSE(withoutGi.empty());
    ASSERT_TRUE(bake->Shutdown().IsOk());
    bake = std::make_unique<editor::LightingBake>(scene.resources, scene.assets,
                                                  *setup.context.gpuRuntime, *scene.runtime,
                                                  scene.Jobs(), &documentResources);
    ASSERT_TRUE(bake->InitializeShaders(*scene.shaderLibrary).IsOk());
    const auto author = scene.scene.CreateEntity().Unwrap();
    const auto id = *scene.scene.GetSceneId(author);
    auto& component = scene.world.AddComponent<scene::IrradianceVolume>(author).Unwrap().get();
    component.spacing = 8;
    ASSERT_TRUE(scene.scene.SetTransform(author, {.scale = {8, 8, 8}}).IsOk());
    const AssetId asset{0x7ba5, 2};
    auto data = tests::MakeUniformIrradianceVolume(
        id, resource::MakeIrradianceGrid({{-4, -4, -4}, {4, 4, 4}}, 8).Unwrap(),
        {math::kPi, math::kPi, math::kPi});
    const auto registeredGi = scene.resources.RegisterLoaded(
        "/capture/gi_delete.ductirradiance", resource::IrradianceVolumeResource{std::move(data)});
    ASSERT_TRUE(registeredGi.IsOk());
    ASSERT_TRUE(
        scene.assets
            .RegisterAsset(asset, "/capture/gi_delete.ductirradiance",
                           resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
            .IsOk());
    component.irradiance.assetId = asset;
    // A Bake now recomputes GI when no live Preview checkpoint exists. Keep the independent
    // known-GI radiance positive control on the actual reflection capture consumer, not on a
    // promise that Bake leaves this authored atlas untouched.
    scene::ComputeWorldTransforms transforms(scene.world);
    CapturedHdrFaces knownGiFaces(*setup.context.gpuRuntime, 4);
    const auto loadedGi = registeredGi.Unwrap();
    auto direct = render_runtime::HdrCubeCapture::Create(
        *setup.context.gpuRuntime, *scene.runtime,
        {.world = &scene.world, .sceneWorld = &scene.scene, .computeWorldTransforms = &transforms},
        std::array{float3{}}, 4, {"gi_delete_positive"}, .05F, 20,
        {.viewsPerFrame = 6,
         .irradianceVolume =
             std::make_shared<const scene_renderer::RenderIrradianceVolume>(loadedGi),
         .gpuFace = [&](frame_graph::Graph& graph, rhi::FrameResourceContext,
                        rhi::GpuRetirementToken, std::size_t, std::uint32_t face,
                        frame_graph::ResourceHandle image) {
             return knownGiFaces.Append(graph, face, image);
         }});
    ASSERT_TRUE(direct.IsOk());
    auto directCapture = std::move(direct).Unwrap();
    auto directFrame = RenderAndReadViewport(
        *setup.context.platform, Device(), setup.context.primaryPresentationTarget, *scene.runtime,
        *scene.lifecycle, camera, {}, Views(), directCapture.get());
    ASSERT_TRUE(directFrame.IsOk());
    ASSERT_TRUE(directCapture->Poll().IsOk());
    ASSERT_TRUE(directCapture->IsComplete());
    ASSERT_TRUE(directCapture->Shutdown().IsOk());
    auto knownGi = knownGiFaces.Read();
    ASSERT_TRUE(knownGi.IsOk());
    float knownGiEnergy = 0;
    for (const auto& face : knownGi.Unwrap().faces)
        for (const auto& pixel : face)
            knownGiEnergy = (std::max)({knownGiEnergy, pixel.x, pixel.y, pixel.z});
    const auto startCapture = [&] {
        Request();
        AdvanceUntil([&] {
            return bake->Capture() &&
                   bake->Status().stage == editor::LightingBakeStage::Reflections;
        });
    };
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(startCapture());
    ASSERT_EQ(bake->Status().stage, editor::LightingBakeStage::Reflections);
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto captured = bake->CompleteResources();
    const std::vector<resource::ReflectionProbeData> before(captured.begin(), captured.end());
    ASSERT_FALSE(before.empty());
    const auto energy = [](const auto& desc) {
        float maximum = 0;
        for (std::size_t texel = 0; texel < desc.pixels.size(); texel += 8)
            for (std::size_t channel = 0; channel < 3; ++channel) {
                std::uint16_t bits;
                std::memcpy(&bits, desc.pixels.data() + texel + channel * 2, 2);
                maximum = (std::max)(maximum, math::HalfBitsToFloat(bits));
            }
        return maximum;
    };
    EXPECT_GT(knownGiEnergy, energy(*withoutGi.front()) + .1F);

    auto deletion = editor_documents::DeleteEntityCommand::Create(scene.scene, id);
    ASSERT_TRUE(deletion.IsOk());
    ASSERT_TRUE(commands.Execute(std::move(deletion).Unwrap(), document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_FALSE(bake->IrradianceForFrame());
    ASSERT_NO_FATAL_FAILURE(startCapture());
    ASSERT_EQ(bake->Status().stage, editor::LightingBakeStage::Reflections);
    auto views = bake->Capture()->NextViews();
    ASSERT_TRUE(views.IsOk());
    ASSERT_FALSE(views.Unwrap().empty());
    ASSERT_FALSE(views.Unwrap().front().request.irradianceVolume);
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto deleted = bake->CompleteResources();
    ASSERT_EQ(deleted.size(), withoutGi.size());
    for (std::size_t probe = 0; probe < deleted.size(); ++probe)
        EXPECT_EQ(deleted[probe]->pixels, withoutGi[probe]->pixels);
    ASSERT_TRUE(commands.Undo(document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(startCapture());
    views = bake->Capture()->NextViews();
    ASSERT_TRUE(views.IsOk());
    ASSERT_FALSE(views.Unwrap().empty());
    ASSERT_TRUE(views.Unwrap().front().request.irradianceVolume);
    ASSERT_NO_FATAL_FAILURE(Complete());
    ASSERT_EQ(bake->CompleteResources().size(), before.size());
    for (std::size_t probe = 0; probe < before.size(); ++probe)
        EXPECT_EQ(bake->CompleteResources()[probe]->pixels, before[probe]->pixels);
    ASSERT_TRUE(commands.Redo(document->CommandContext()).IsOk());
    const auto replacement = scene.scene.CreateEntity().Unwrap();
    ASSERT_NE(*scene.scene.GetSceneId(replacement), id);
    ASSERT_TRUE(scene.world.AddComponent<scene::IrradianceVolume>(replacement).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_FALSE(bake->IrradianceForFrame());
    ASSERT_NO_FATAL_FAILURE(Request());
    EXPECT_EQ(bake->Status().stage, editor::LightingBakeStage::IrradiancePreview);
    bake->Cancel();
}

TEST_F(ForwardReflectionBake, NonPhysicalCommandsDoNotStopAutoWorkOrStaleCompletePreview) {
    using namespace duct;
    const auto light = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<scene::DirectionalLight>(light).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->SetAutoPreview(true);
    EditSource(); // A physical command starts automatic work, without a manual save intent.
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->HasWork());
    ASSERT_TRUE(Draw().IsOk());
    const auto started = bake->BakeStartedNs();
    ASSERT_TRUE(started.has_value());
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<editor_documents::RenameEntityCommand>(
                                 *scene.scene.GetSceneId(room), scene.scene.GetName(room),
                                 "Renamed while baking"),
                             document->CommandContext())
                    .IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->HasWork());
    EXPECT_EQ(bake->BakeStartedNs(), started);
    const auto original = *scene.world.TryGetComponent<scene::Transform>(light);
    auto translated = original;
    translated.position = {4, -2, 7};
    translated.scale = {2, 3, 4};
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<editor_documents::SetTransformCommand>(
                                 *scene.scene.GetSceneId(light), original, translated),
                             document->CommandContext())
                    .IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->HasWork());
    EXPECT_EQ(bake->BakeStartedNs(), started);
    ASSERT_TRUE(commands.Undo(document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->HasWork());
    ASSERT_TRUE(commands.Redo(document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->HasWork());
    ASSERT_NO_FATAL_FAILURE(Complete());
    ASSERT_EQ(bake->Status().preview, editor::LightingPreviewValidity::Current);
    const auto complete = bake->PreviewForFrame().Unwrap();
    ASSERT_TRUE(complete);
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<editor_documents::RenameEntityCommand>(
                                 *scene.scene.GetSceneId(room), scene.scene.GetName(room),
                                 "Renamed complete preview"),
                             document->CommandContext())
                    .IsOk());
    for (int command = 0; command < 3; ++command) {
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        EXPECT_FALSE(bake->HasWork());
        EXPECT_EQ(bake->Status().preview, editor::LightingPreviewValidity::Current);
        EXPECT_EQ(bake->PreviewForFrame().Unwrap(), complete);
        if (command == 0)
            ASSERT_TRUE(commands.Undo(document->CommandContext()).IsOk());
        else if (command == 1)
            ASSERT_TRUE(commands.Redo(document->CommandContext()).IsOk());
    }
    EditSource();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->HasWork()); // A real physical change still queues automatic work.
    bake->SetAutoPreview(false);
    bake->Cancel();
}

TEST_F(ForwardReflectionBake, StatusUsesExactInvalidFailureQueuedAndCancelledText) {
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    const auto firstId = *scene.scene.GetSceneId(probeEntities[0]);
    auto transform = *scene.world.TryGetComponent<duct::scene::Transform>(probeEntities[0]);
    transform.scale = {};
    ASSERT_TRUE(scene.scene.SetTransform(probeEntities[0], transform).IsOk());
    auto* second = scene.world.TryGetComponent<duct::scene::ReflectionProbe>(probeEntities[1]);
    second->captureOffset = {1, 0, 0};
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->ProbeText(firstId), "Box size must be positive");
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[1])),
              "Capture point outside box");
    EXPECT_TRUE(bake->StatusText().empty());
    transform.scale = {1, 1, 1};
    ASSERT_TRUE(scene.scene.SetTransform(probeEntities[0], transform).IsOk());
    second->captureOffset = {};
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->Fail(duct::Error{ErrorCode::OutOfMemory, "Fixture allocation failure",
                           duct::ErrorSubsystem::Rendering}
                   .WithContext("Publishing fixture"));
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->ProbeText(firstId), "Not baked · Failed");
    EXPECT_EQ(bake->StatusText(), "Reflections not baked");
    EXPECT_EQ(bake->ActivityText(), "Failed");
    EXPECT_EQ(bake->TakeFeedback(), "Lighting bake failed: Fixture allocation failure");
    const auto logs = duct::log::SnapshotRecentEntries();
    EXPECT_TRUE(std::ranges::any_of(logs.entries, [](const auto& entry) {
        return entry.entry.level == duct::log::Level::Warn &&
               entry.entry.message.find("Fixture allocation failure") != std::string::npos &&
               entry.entry.detail.find("Publishing fixture") != std::string::npos;
    }));
    // A derived reflection output is never a source asset, even after failure.
    bake->NotifyAssetsChanged(std::array{AssetId{0x3344, 99}});
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->ActivityText(), "Failed");
    EXPECT_TRUE(bake->TakeFeedback().empty());
    bake->Bake();
    bake->Bake(); // The public command ignores reentry while queued.
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    ASSERT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Queued);
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_EQ(bake->ProbeText(firstId), "Not baked · Queued");
    EXPECT_EQ(bake->StatusText(), "Reflections not baked");
    EXPECT_EQ(bake->ActivityText(), "Queued");
    bake->Cancel();
    EXPECT_EQ(bake->ProbeText(firstId), "Not baked · Cancelled");
    EXPECT_EQ(bake->StatusText(), "Reflections not baked");
    EXPECT_EQ(bake->ActivityText(), "Cancelled");
}

TEST_F(ForwardReflectionBake, AutoPolicyWaitsForGestureAndManualIntentSurvivesEditsUntilCancel) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->AutoPreview());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Not baked");
    EXPECT_EQ(bake->StatusText(), "Reflections not baked");
    const auto editSource = [&](const char*) {
        const auto before = *scene.world.TryGetComponent<duct::scene::Transform>(room);
        auto after = before;
        after.position.x += .01F;
        ASSERT_TRUE(commands
                        .Execute(std::make_unique<duct::editor_documents::SetTransformCommand>(
                                     *scene.scene.GetSceneId(room), before, after),
                                 document->CommandContext())
                        .IsOk());
    };
    bake->SetAutoPreview(false);
    editSource("Auto disabled");
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->Capture(), nullptr);
    bake->SetAutoPreview(true);
    editSource("Dragging");
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Idle);
    EXPECT_FALSE(bake->HasWork());
    EXPECT_TRUE(bake->ActivityText().empty());
    bake->SetAutoPreview(false); // Turning it off before release must remove the auto request.
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Capture(), nullptr);
    bake->SetAutoPreview(true);
    editSource("Dragging again");
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Capturing);
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Not baked · Baking 1/4");
    EXPECT_EQ(bake->StatusText(), "Reflections 0/2");
    bake->Cancel();
    EXPECT_EQ(bake->TakeFeedback(), "Lighting bake cancelled");
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->ActivityText(), "Cancelled");
    // Cancelled/failed work must still recover on an actual source-asset reload.
    bake->NotifyAssetsChanged(std::array{kRoomMeshId});
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Idle);
    EXPECT_FALSE(bake->HasWork());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Capturing);
    bake->Cancel();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->SetAutoPreview(false);
    bake->Bake();
    editSource("Manual intent survives editing");
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_TRUE(bake->HasWork()); // Explicit pending intent can be cancelled during the gesture.
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Capturing);
    bake->Cancel();
    editSource("Cancel clears intent");
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
}

TEST_F(ForwardReflectionBake, NoProbeSceneStaysIdleWithoutStartingCapture) {
    for (auto entity : probeEntities) {
        ASSERT_TRUE(scene.world.RemoveComponent<duct::scene::ReflectionProbe>(entity).IsOk());
    }
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    Request();
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Idle);
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_TRUE(bake->CompleteResources().empty());
    EXPECT_TRUE(bake->StatusText().empty());
}

TEST_F(ForwardReflectionBake, AllNonfiniteProbesAreInvalidWithoutWorkOrStatusSegment) {
    for (auto entity : probeEntities) {
        scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->captureOffset.x =
            std::numeric_limits<float>::infinity();
    }
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    Request();
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Idle);
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_TRUE(bake->CompleteResources().empty());
    EXPECT_TRUE(bake->StatusText().empty());
    EXPECT_EQ(bake->Status().invalidProbes.size(), 2U);
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Invalid value");
}

TEST_F(ForwardReflectionBake, SourceEditDiscardsEarlierGpuRefinementAndKeepsLastCompletePreview) {
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Low());
    EditSource();
    ASSERT_TRUE(bake->Poll().IsOk());
    ExpectRetained(duct::editor::LightingPreviewValidity::Stale);
}

TEST_F(ForwardReflectionBake, SourceAssetVersionDiscardsOldRefinement) {
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Low());
    ASSERT_TRUE(scene.assets.Unregister(kRoomMeshId).IsOk());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(kRoomMeshId, "/capture/reimported-room",
                                   duct::resource::Traits<MeshResource>::GetTypeHash())
                    .IsOk());
    ASSERT_TRUE(bake->Poll().IsOk());
    ExpectRetained(duct::editor::LightingPreviewValidity::Stale);
}

TEST_F(ForwardReflectionBake, ReplacedDocumentIsCheckedBeforeBorrowedSourceAccess) {
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Low());
    ++generation;
    document.reset();
    ASSERT_TRUE(bake->Poll().IsOk());
    ExpectRetained(duct::editor::LightingPreviewValidity::Stale);
}

TEST_F(ForwardReflectionBake, ActiveRequestRejectsReplacementBeforeDocumentDestruction) {
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Low());
    ASSERT_TRUE(bake->Request(editorRequest).IsErr());
    ++generation;
    document.reset();
    ASSERT_TRUE(bake->Poll().IsOk());
    ASSERT_NO_FATAL_FAILURE(AdvanceUntil([&] { return !bake->HasWork(); }));
    ExpectRetained(duct::editor::LightingPreviewValidity::Stale);
    EXPECT_EQ(bake->Capture(), nullptr);
}

TEST_F(ForwardReflectionBake, CancellationKeepsLastCompletePreview) {
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Low());
    bake->Cancel();
    ExpectRetained(duct::editor::LightingPreviewValidity::Current);
}

TEST_F(ForwardReflectionBake, ReportedUploadFailureKeepsLastCompletePreview) {
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Low());
    bake->Fail(duct::Error{ErrorCode::OutOfMemory, "Reported preview failure",
                           duct::ErrorSubsystem::Rendering});
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Failed);
    ExpectRetained(duct::editor::LightingPreviewValidity::Current);
}

TEST_F(ForwardReflectionBake, SourceEditAfterGpuUploadCannotPublishOldSnapshot) {
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Low());
    ASSERT_NO_FATAL_FAILURE(AdvanceUntil(
        [&] { return bake->Status().phase == duct::editor::LightingBakePhase::Uploading; }));
    auto image = Draw([&] { EditSource(); });
    EXPECT_TRUE(image.IsErr());
    ASSERT_TRUE(bake->Poll().IsOk());
    ExpectRetained(duct::editor::LightingPreviewValidity::Stale);
}

TEST_F(ForwardReflectionBake, EditingACompleteBakeMarksStaleWithoutUserCancellation) {
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Low());
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto lastComplete = bake->PreviewForFrame().Unwrap();
    EditSource();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    EXPECT_EQ(bake->Status().preview, duct::editor::LightingPreviewValidity::Stale);
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->PreviewForFrame().Unwrap(), lastComplete);
}

TEST_F(ForwardReflectionBake, PublicationAssociationWaitsForInspectorGestureAndRemainsOneUndo) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_NO_FATAL_FAILURE(PublishUnassociatedResult());
    const auto sourceSequence = commands.SourceEditSequence();
    const duct::editor_framework::CommandMergeKey gesture{42};
    ASSERT_TRUE(commands.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete)
        << bake->Status().diagnostic;
    EXPECT_TRUE(bake->Status().saving);
    EXPECT_EQ(commands.GetUndoCursor(), 0U);
    for (auto entity : probeEntities) {
        EXPECT_TRUE(
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection.IsNull());
        EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(entity)), "Not saved · Saving");
    }
    ASSERT_TRUE(commands.CancelMergeGesture(gesture, document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(commands.SourceEditSequence(), sourceSequence);
    EXPECT_EQ(commands.GetUndoCursor(), 1U);
    for (auto entity : probeEntities)
        EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(entity)), "Baked");
    ASSERT_TRUE(commands.Undo(document->CommandContext()).IsOk());
    for (auto entity : probeEntities)
        EXPECT_TRUE(
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection.IsNull());
}

TEST_F(ForwardReflectionBake, AutoPreviewAfterSaveAsNeverPublishesEvenWithLinkedResults) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    bake->SetAutoPreview(true);
    ASSERT_NO_FATAL_FAILURE(PublishUnassociatedResult());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    const auto originalScene = document->Source().sourceAssetId;
    std::vector<AssetId> originalResults;
    for (auto entity : probeEntities)
        originalResults.push_back(
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection.assetId);
    ASSERT_TRUE(document->SaveAs(projectDirectory->Subpath("Content/Copy.ductscene")).IsOk());
    ASSERT_NE(document->Source().sourceAssetId, originalScene);
    ASSERT_NO_FATAL_FAILURE(SettleAssets());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    ASSERT_NO_FATAL_FAILURE(EditSource("Changed copy"));
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto undoCursor = commands.GetUndoCursor();
    const duct::editor_framework::CommandMergeKey gesture{42};
    ASSERT_TRUE(commands.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete)
        << bake->Status().diagnostic;
    EXPECT_FALSE(bake->Status().saving);
    EXPECT_EQ(commands.GetUndoCursor(), undoCursor);
    ASSERT_TRUE(commands.CommitMergeGesture(gesture).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(commands.GetUndoCursor(), undoCursor);
    for (std::size_t index = 0; index < probeEntities.size(); ++index) {
        const auto entity = probeEntities[index];
        EXPECT_EQ(
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection.assetId,
            originalResults[index]);
        EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(entity)), "Preview");
    }
}

TEST_F(ForwardReflectionBake, NonPhysicalDeferredEditKeepsCaptureProvenanceAndAssociatesOnce) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_NO_FATAL_FAILURE(PublishUnassociatedResult());
    const auto capturedRevision = document->SourceRevision().Unwrap();
    const duct::editor_framework::CommandMergeKey gesture{42};
    ASSERT_TRUE(commands.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    ASSERT_TRUE(
        commands
            .Execute(std::make_unique<duct::editor_documents::RenameEntityCommand>(
                         *scene.scene.GetSceneId(room), scene.scene.GetName(room), "Latest room"),
                     document->CommandContext(), gesture)
            .IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    for (auto entity : probeEntities)
        EXPECT_TRUE(
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection.IsNull());
    ASSERT_TRUE(commands.CommitMergeGesture(gesture).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_NE(document->SourceRevision().Unwrap(), capturedRevision);
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(commands.GetUndoCursor(), 2U); // Source edit and one result association.
    for (auto entity : probeEntities) {
        EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(entity)), "Baked");
        const auto& ref =
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection;
        auto loaded = scene.resources.Load<duct::resource::ReflectionProbeResource>(
            scene.assets.GetPath(ref.assetId).Unwrap());
        ASSERT_TRUE(loaded.IsOk());
        EXPECT_EQ(scene.resources.Get(loaded.Unwrap()).Unwrap().get().GetDesc().sourceSceneRevision,
                  capturedRevision);
    }
}

TEST_F(ForwardReflectionBake, BakeRetryAfterCommittedAdoptionFailureReusesItsOwnTargets) {
    using namespace duct;
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    for (int frame = 0; frame < 80 && !projectAssets.IsScanning(); ++frame) {
        ASSERT_TRUE(bake->Poll().IsOk());
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        if (!projectAssets.IsScanning()) {
            auto rendered = Draw();
            ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
        }
    }
    ASSERT_TRUE(projectAssets.IsScanning());
    const auto folder = projectDirectory->Subpath("Content/Room_Lighting");
    std::vector<std::pair<core::SceneEntityId, core::AssetId>> committed;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (committed.size() != probeEntities.size() &&
           std::chrono::steady_clock::now() < deadline) {
        committed.clear();
        std::error_code ec;
        for (std::filesystem::directory_iterator files(folder, ec), end; !ec && files != end;
             files.increment(ec)) {
            if (files->path().extension() != ".ductbake")
                continue;
            auto bytes = editor::ReadBinaryFile(files->path());
            auto metadata = asset_database::LoadSourceMeta(files->path());
            if (bytes.IsOk() && metadata.IsOk()) {
                auto recipe = asset_database::InspectLightingBakeRecipe(bytes.Unwrap());
                ASSERT_TRUE(recipe.IsOk());
                committed.emplace_back(recipe.Unwrap().entity, metadata.Unwrap().assetId);
            }
        }
        if (committed.size() != probeEntities.size())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_EQ(committed.size(), probeEntities.size());
    const auto faulted = committed.front().second;
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(faulted, "/wrong-bake-type",
                                   resource::Traits<resource::MeshResource>::GetTypeHash())
                    .IsOk());
    bool failed = false;
    while (projectAssets.IsScanning() && std::chrono::steady_clock::now() < deadline) {
        auto polled = projectAssets.Poll();
        failed |= polled.IsErr();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_FALSE(projectAssets.IsScanning());
    ASSERT_TRUE(failed);
    EXPECT_EQ(projectAssets.OperationReceipt().commitState, editor::AssetCommitState::Committed);
    EXPECT_EQ(projectAssets.OperationReceipt().catalogState, editor::AssetCatalogState::Failed);
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Failed);
    ASSERT_TRUE(scene.assets.Unregister(faulted).IsOk());
    bake->Bake(); // No Refresh, reopen or caller-supplied old target.
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    ASSERT_NO_FATAL_FAILURE(PublishFinal());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    for (const auto& [entityId, assetId] : committed) {
        const auto entity = scene.scene.FindBySceneId(entityId);
        ASSERT_TRUE(entity);
        EXPECT_EQ(scene.world.TryGetComponent<scene::ReflectionProbe>(*entity)->reflection.assetId,
                  assetId);
        EXPECT_EQ(bake->ProbeText(entityId), "Baked");
    }
}

TEST_F(ForwardReflectionBake, ForeignBrokenRecipeDoesNotBlockOpeningOrPublishingTheCurrentScene) {
    using namespace duct;
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    const auto path = projectDirectory->Subpath("Content/Other.ductscene");
    ASSERT_TRUE(io::WriteBinaryFileAtomic(path, savedScene).IsOk());
    ASSERT_TRUE(projectAssets.RegisterAuthoredSource(path).IsOk());
    ASSERT_NO_FATAL_FAILURE(SettleAssets());
    const auto otherScene = asset_database::LoadSourceMeta(path).Unwrap().assetId;
    const auto otherProbe = core::GenerateSceneEntityIdV4();
    auto otherTargets =
        projectAssets.PrepareLightingBakeTargets(otherScene, std::array{otherProbe});
    ASSERT_TRUE(otherTargets.IsOk());
    resource::ReflectionProbeResourceDesc black{.probeId = otherProbe,
                                                .size = 1,
                                                .mipLevels = 1,
                                                .pixels = std::vector<std::byte>(48),
                                                .sourceScene = otherScene,
                                                .sourceSceneRevision = "registered-other-scene"};
    auto published = projectAssets.PublishLightingBake(
        otherTargets.Unwrap(),
        {std::make_shared<const resource::ReflectionProbeResourceDesc>(std::move(black))}, 1);
    ASSERT_TRUE(published.IsOk());
    ASSERT_NO_FATAL_FAILURE(SettleAssets());
    const auto recipe = projectDirectory->Path() / otherTargets.Unwrap().front().sourcePath;
    ASSERT_TRUE(io::WriteTextFileAtomic(recipe, "{").IsOk());
    ASSERT_TRUE(projectAssets.Refresh().IsOk());
    ASSERT_NO_FATAL_FAILURE(SettleAssets());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    ASSERT_NO_FATAL_FAILURE(PublishFinal());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    for (const auto entity : probeEntities)
        EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(entity)), "Baked");
    const auto row = std::ranges::find(projectAssets.Snapshot()->bakedLighting,
                                       otherTargets.Unwrap().front().assetId,
                                       &editor::BakedLightingAsset::assetId);
    ASSERT_NE(row, projectAssets.Snapshot()->bakedLighting.end());
    EXPECT_FALSE(row->diagnostic.empty());
}

TEST_F(ForwardReflectionBake, CancelledDeferredAssociationDoesNotAttachResultsAfterGestureEnds) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_NO_FATAL_FAILURE(PublishUnassociatedResult());
    const duct::editor_framework::CommandMergeKey gesture{42};
    ASSERT_TRUE(commands.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    bake->Cancel();
    ASSERT_TRUE(commands.CancelMergeGesture(gesture, document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Cancelled);
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(commands.GetUndoCursor(), 0U);
    for (auto entity : probeEntities)
        EXPECT_TRUE(
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection.IsNull());
}

TEST_F(ForwardReflectionBake, LinkedAutoPreviewNeverPublishesDuringUnchangedInspectorGesture) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    bake->SetAutoPreview(true);
    ASSERT_NO_FATAL_FAILURE(PublishUnassociatedResult());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    std::vector<AssetId> refs;
    for (auto entity : probeEntities)
        refs.push_back(
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection.assetId);
    ASSERT_NO_FATAL_FAILURE(EditSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto undoCursor = commands.GetUndoCursor();
    const duct::editor_framework::CommandMergeKey gesture{42};
    ASSERT_TRUE(commands.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(commands.GetUndoCursor(), undoCursor);
    for (std::size_t index = 0; index < probeEntities.size(); ++index) {
        const auto entity = probeEntities[index];
        EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(entity)), "Preview");
        EXPECT_EQ(
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection.assetId,
            refs[index]);
    }
    ASSERT_TRUE(commands.CancelMergeGesture(gesture, document->CommandContext()).IsOk());
}

TEST_F(ForwardReflectionBake, ManualBakePublishesAndAssociatesOneUndoWithoutRecaptureOnUndoRedo) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_NO_FATAL_FAILURE(AddReceiver());
    auto unbaked = Draw();
    ASSERT_TRUE(unbaked.IsOk());
    ExpectReceiver(unbaked.Unwrap(), false);
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Low());
    auto low = Draw();
    ASSERT_TRUE(low.IsOk());
    ExpectReceiver(low.Unwrap());
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Not saved · Baking 4/4");
    ASSERT_NO_FATAL_FAILURE(Complete());
    auto final = Draw();
    ASSERT_TRUE(final.IsOk());
    ExpectReceiver(final.Unwrap());
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_EQ(commands.GetUndoCursor(), 0U);
    for (auto entity : probeEntities)
        EXPECT_TRUE(
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection.IsNull());
    for (int frame = 0;
         frame < 240 &&
         (bake->HasWork() ||
          scene.world.TryGetComponent<duct::scene::ReflectionProbe>(probeEntities[0])
              ->reflection.IsNull());
         ++frame) {
        ASSERT_TRUE(projectAssets.Poll().IsOk());
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    }
    ASSERT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete)
        << bake->Status().diagnostic;
    ASSERT_FALSE(bake->Status().saving);
    const auto sourceSequence = commands.SourceEditSequence();
    const auto fullSequence = commands.EditSequence();
    EXPECT_EQ(commands.GetUndoCursor(), 1U);
    for (auto entity : probeEntities) {
        const auto& probe = *scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity);
        EXPECT_FALSE(probe.reflection.IsNull());
        EXPECT_TRUE(scene.assets.IsRegistered(probe.reflection.assetId));
        EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(entity)), "Baked");
    }
    EXPECT_TRUE(bake->StatusText().empty());
    auto published =
        duct::scene_renderer::ExtractReflectionProbes(scene.world, scene.assets, scene.resources);
    ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
    EXPECT_EQ(published.Unwrap().size(),
              2U); // The real renderer can resolve published refs.
    const std::vector<duct::render_runtime::ViewRequest> publishedViews{
        {.outputId = {"forward_transparency.viewport"},
         .camera = duct::render_runtime::ViewExternalCamera{camera},
         .extent = {kCaptureWidth, kCaptureHeight}}};
    auto renderedPublished = RenderAndReadViewport(
        *setup.context.platform, Device(), setup.context.primaryPresentationTarget, *scene.runtime,
        *scene.lifecycle, camera, {}, publishedViews);
    ASSERT_TRUE(renderedPublished.IsOk()) << renderedPublished.GetError().Message();
    ExpectReceiver(renderedPublished.Unwrap());
    ASSERT_TRUE(commands.Undo(document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(commands.SourceEditSequence(), sourceSequence);
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Not saved");
    EXPECT_EQ(bake->StatusText(), "Reflections not saved");
    EXPECT_TRUE(
        duct::scene_renderer::ExtractReflectionProbes(scene.world, scene.assets, scene.resources)
            .Unwrap()
            .empty());
    ASSERT_TRUE(commands.Redo(document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(commands.SourceEditSequence(), sourceSequence);
    EXPECT_EQ(commands.EditSequence(), fullSequence + 2);
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Baked");
    published =
        duct::scene_renderer::ExtractReflectionProbes(scene.world, scene.assets, scene.resources);
    ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
    EXPECT_EQ(published.Unwrap().size(), 2U);
    renderedPublished = RenderAndReadViewport(
        *setup.context.platform, Device(), setup.context.primaryPresentationTarget, *scene.runtime,
        *scene.lifecycle, camera, {}, publishedViews);
    ASSERT_TRUE(renderedPublished.IsOk()) << renderedPublished.GetError().Message();
    ExpectReceiver(renderedPublished.Unwrap());
    bake->Bake();
    EXPECT_TRUE(bake->HasWork());
    EXPECT_EQ(bake->ActivityText(), "Queued");
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Queued);
    EXPECT_EQ(bake->Capture(),
              nullptr); // The fresh-scene re-bake waits for the active gesture.
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_EQ(commands.GetUndoCursor(), 1U);
    bake->Cancel();
    EXPECT_EQ(bake->TakeFeedback(), "Lighting bake cancelled");
    EXPECT_EQ(duct::editor::ReadBinaryFile(source.absolutePath).Unwrap(), savedScene);
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_FALSE(bake->HasWork()); // Clear is enabled once the cancelled work has retired.
    // Clear removes the retained in-memory preview as well as every published link.
    // Undo must render the original packages, not silently reuse that preview.
    ASSERT_FALSE(bake->AutoPreview());
    auto previewBeforeClear = bake->PreviewForFrame();
    ASSERT_TRUE(previewBeforeClear.IsOk());
    ASSERT_TRUE(previewBeforeClear.Unwrap());
    ASSERT_TRUE(bake->Clear().IsOk());
    EXPECT_EQ(commands.GetUndoCursor(), 2U);
    EXPECT_EQ(bake->TakeFeedback(), "Baked lighting cleared");
    for (auto entity : probeEntities)
        EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(entity)), "Not baked");
    EXPECT_EQ(bake->StatusText(), "Reflections not baked");
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(commands.SourceEditSequence(), sourceSequence);
    EXPECT_FALSE(bake->PreviewForFrame().Unwrap());
    EXPECT_FALSE(bake->CanSubmitPreview(previewBeforeClear.Unwrap()));
    EXPECT_TRUE(
        duct::scene_renderer::ExtractReflectionProbes(scene.world, scene.assets, scene.resources)
            .Unwrap()
            .empty());
    auto cleared = RenderAndReadViewport(*setup.context.platform, Device(),
                                         setup.context.primaryPresentationTarget, *scene.runtime,
                                         *scene.lifecycle, camera, {}, publishedViews);
    ASSERT_TRUE(cleared.IsOk());
    ExpectReceiver(cleared.Unwrap(), false);
    ASSERT_TRUE(commands.Undo(document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(commands.SourceEditSequence(), sourceSequence);
    EXPECT_FALSE(bake->PreviewForFrame().Unwrap());
    for (auto entity : probeEntities)
        EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(entity)), "Baked");
    auto restored = RenderAndReadViewport(
        *setup.context.platform, Device(), setup.context.primaryPresentationTarget, *scene.runtime,
        *scene.lifecycle, camera, {}, publishedViews, nullptr, {}, bake.get());
    ASSERT_TRUE(restored.IsOk()) << restored.GetError().Message();
    EXPECT_EQ(restored.Unwrap().pixels, renderedPublished.Unwrap().pixels);
    ExpectReceiver(restored.Unwrap());
    ASSERT_TRUE(commands.Redo(document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Not baked");
    ASSERT_TRUE(commands.Undo(document->CommandContext()).IsOk());
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Baked");
    bake->SetAutoPreview(false);
    EditSource();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Out of date");
    EXPECT_EQ(bake->StatusText(), "Reflections out of date");
    bake->Bake();
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Out of date · Queued");
    EXPECT_EQ(bake->StatusText(), "Reflections out of date");
    EXPECT_EQ(bake->ActivityText(), "Queued");
}

TEST_F(ForwardReflectionBake, CancellingFinalEncodingDoesNotPublishOrLoseTheFp16Preview) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Complete());
    bake->RebuildAll();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->Status().saving);
    ASSERT_FALSE(projectAssets.IsScanning());
    auto submitted = Draw();
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    bake->Cancel();
    ASSERT_TRUE(bake->Poll().IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Cancelled);
    EXPECT_FALSE(bake->Status().published);
    auto preview = bake->PreviewForFrame();
    ASSERT_TRUE(preview.IsOk());
    ASSERT_NE(preview.Unwrap(), nullptr);
    ASSERT_EQ(preview.Unwrap()->size(), 2U);
    for (const auto& probe : *preview.Unwrap()) {
        auto resource = scene.resources.Get(probe.resource);
        ASSERT_TRUE(resource.IsOk());
        EXPECT_EQ(resource.Unwrap().get().GetDesc().format,
                  duct::resource::TextureFormat::R16G16B16A16_SFloat);
    }
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(projectDirectory->Path()))
        EXPECT_NE(entry.path().extension(), ".ductbake");
}

TEST_F(ForwardReflectionBake, SourceEditDuringFinalEncodingCannotCommitStaleBytes) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Complete());
    bake->RebuildAll();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->Status().saving);
    auto submitted = Draw();
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    ASSERT_NO_FATAL_FAILURE(EditSource());
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    ASSERT_TRUE(bake->Poll().IsOk());
    EXPECT_FALSE(bake->Status().saving);
    EXPECT_FALSE(bake->Status().published);
    EXPECT_EQ(bake->Status().preview, duct::editor::LightingPreviewValidity::Stale);
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(projectDirectory->Path()))
        EXPECT_NE(entry.path().extension(), ".ductbake");
}

TEST_F(ForwardReflectionBake, WholeLowAndFinalStagesReachTheRealForwardConsumer) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_NO_FATAL_FAILURE(AddReceiver());
    auto unbaked = Draw();
    ASSERT_TRUE(unbaked.IsOk());
    ExpectReceiver(unbaked.Unwrap(), false);
    for (std::size_t i = 0; i < probeEntities.size(); ++i) {
        auto target = duct::asset_database::PrepareLightingBakeTarget(
            projectDirectory->Path(), projectDirectory->Subpath("Content"),
            "Probe_" + std::to_string(i) + ".ductbake", *source.sourceAssetId,
            *scene.scene.GetSceneId(probeEntities[i]));
        ASSERT_TRUE(target.IsOk());
        targets.push_back(std::move(target).Unwrap());
    }
    ASSERT_NO_FATAL_FAILURE(Request());
    // A second document owner shares the Registry, not request-local version paths.
    duct::editor::LightingBake sibling(scene.resources, scene.assets, *setup.context.gpuRuntime,
                                       *scene.runtime, scene.Jobs());
    ASSERT_TRUE(sibling.InitializeShaders(*scene.shaderLibrary).IsOk());
    auto parallel = sibling.Request({.world = &scene.scene,
                                     .document = document.get(),
                                     .documentGeneration = [&] { return generation; },
                                     .quality = {.cubeSize = 4, .sampleStages = {1, 4}}});
    ASSERT_TRUE(parallel.IsOk()) << parallel.GetError().Message();
    ASSERT_TRUE(sibling.Shutdown().IsOk());
    ASSERT_NO_FATAL_FAILURE(Low());
    auto low = Draw();
    ASSERT_TRUE(low.IsOk());
    ExpectReceiver(low.Unwrap());
    auto offer = bake->PreviewForFrame();
    ASSERT_TRUE(offer.IsOk());
    ASSERT_TRUE(offer.Unwrap());
    ASSERT_EQ(offer.Unwrap()->size(), 2U);
    for (const auto& probe : *offer.Unwrap()) {
        auto cpu = scene.resources.Get(probe.resource);
        ASSERT_TRUE(cpu.IsOk());
        EXPECT_TRUE(duct::resource::ValidateReflectionProbe(cpu.Unwrap().get().GetDesc()).IsOk());
        EXPECT_EQ(cpu.Unwrap().get().GetDesc().mipLevels, 3U);
    }
    // Counterfactual: the same composed path with a valid black snapshot must be dark.
    auto blackDesc = scene.resources.Get(offer.Unwrap()->front().resource).Unwrap().get().GetDesc();
    std::fill(blackDesc.pixels.begin(), blackDesc.pixels.end(), std::byte{0});
    auto black = scene.resources.RegisterLoaded(
        "/capture/black-control", duct::resource::ReflectionProbeResource{std::move(blackDesc)});
    ASSERT_TRUE(black.IsOk());
    auto blackProbes =
        std::make_shared<std::vector<duct::scene_renderer::RenderReflectionProbe>>(*offer.Unwrap());
    for (auto& probe : *blackProbes)
        probe.resource = black.Unwrap();
    auto blackViews = Views();
    blackViews.front().reflectionPreview = blackProbes;
    auto blackImage = RenderAndReadViewport(*setup.context.platform, Device(),
                                            setup.context.primaryPresentationTarget, *scene.runtime,
                                            *scene.lifecycle, camera, {}, blackViews);
    ASSERT_TRUE(blackImage.IsOk());
    ExpectReceiver(blackImage.Unwrap(), false);
    ASSERT_NO_FATAL_FAILURE(Complete());
    auto final = Draw();
    ASSERT_TRUE(final.IsOk());
    ExpectReceiver(final.Unwrap());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    EXPECT_EQ(bake->Status().samples, 4U);
    EXPECT_EQ(bake->CompleteResources().size(), 2U);
    EXPECT_FALSE(bake->Status().published);
    auto published = bake->Publish(projectAssets, targets);
    ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
    EXPECT_FALSE(bake->Status().published);
    AdvanceUntil([&] { return projectAssets.IsScanning(); });
    ASSERT_NO_FATAL_FAILURE(SettleAssets());
    ASSERT_TRUE(bake->Poll().IsOk());
    EXPECT_TRUE(bake->Status().published);
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const auto* component =
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(probeEntities[i]);
        EXPECT_TRUE(component->reflection.IsNull());
        auto path = scene.assets.GetPath(targets[i].assetId);
        ASSERT_TRUE(path.IsOk());
        auto loaded = scene.resources.Load<duct::resource::ReflectionProbeResource>(path.Unwrap());
        ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
        auto cpu = scene.resources.Get(loaded.Unwrap());
        ASSERT_TRUE(cpu.IsOk());
        EXPECT_EQ(cpu.Unwrap().get().GetDesc().format, duct::resource::TextureFormat::BC6H_UFloat);
        EXPECT_EQ(cpu.Unwrap().get().GetDesc().sourceScene, *source.sourceAssetId);
        EXPECT_EQ(cpu.Unwrap().get().GetDesc().sourceSceneRevision,
                  document->SourceRevision().Unwrap());
    }
    EXPECT_EQ(duct::editor::ReadBinaryFile(source.absolutePath).Unwrap(), savedScene);
    // Publishing output does not invalidate its own input; an incremental request for
    // identical input preserves the published snapshot and schedules no work.
    ASSERT_TRUE(bake->Request({.world = &scene.scene,
                               .document = document.get(),
                               .documentGeneration = [&] { return generation; },
                               .quality = {.cubeSize = 4, .sampleStages = {1, 4}}})
                    .IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Idle);
    EXPECT_EQ(bake->StatusText(), "Up to date.");
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_EQ(bake->Status().preview, duct::editor::LightingPreviewValidity::Current);
    EXPECT_TRUE(bake->Status().published);
}

} // namespace duct::tests::rendering::forward_fixture
