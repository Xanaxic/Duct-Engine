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

TEST_F(ForwardRayLightmaps, ProbeCapturesLocalShadowAndLightmapInLinearRadiance) {
    using namespace duct;
    ASSERT_TRUE(Sky(0).IsOk());
    constexpr AssetId polished{0x73c6, 42};
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(polished, "/ray/polished",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    ASSERT_TRUE(
        scene.resources
            .RegisterLoaded(
                "/ray/polished",
                MaterialResource{
                    {1, 1, 1, 1}, .5F, .12F, 0, {}, {}, MaterialAlphaMode::Opaque, .5F, true})
            .IsOk());
    const auto receiver = AddMesh(1, Quad(.7F), polished);
    ASSERT_TRUE(receiver.IsOk()) << FormatError(receiver.GetError());
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(lamp, {.position = {.55F, 0, .5F}}).IsOk());
    auto& light = scene.world
                      .AddComponent<scene::PointLight>(lamp, scene::PointLight{.intensity = 3,
                                                                               .range = 2,
                                                                               .enabled = false,
                                                                               .castsShadow = true})
                      .Unwrap()
                      .get();
    const auto off = ReadProbe();
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    light.enabled = true;
    const auto lit = ReadProbe();
    ASSERT_TRUE(lit.IsOk()) << FormatError(lit.GetError());
    EXPECT_EQ(off.Unwrap().clears, 0U);
    EXPECT_EQ(lit.Unwrap().clears, 1U);
    EXPECT_LE(lit.Unwrap().shadowFaces, 6U);
    // Texel (7,16) on -Z sees the receiver at x=.53125. The camera ray crosses the
    // shield plane at x=.3984375, while the lamp ray crosses at x=.540625.
    constexpr std::size_t rayTexel = 16 * 32 + 7;
    const auto energy = [&](const ProbeReadback& probe) { return probe.hdr.faces[5][rayTexel].x; };
    const auto delta = energy(lit.Unwrap()) - energy(off.Unwrap());
    ASSERT_GT(delta, .1F);
    // The lamp ray intersects x=.54 at z=.25 while the camera ray is near x=.40.
    // The shield must hide the lamp without replacing the measured receiver pixel.
    const auto blocker = AddMesh(2, Quad(.065F), black, {.54F, 0, .25F}, false);
    ASSERT_TRUE(blocker.IsOk());
    const auto shadowed = ReadProbe();
    ASSERT_TRUE(shadowed.IsOk()) << FormatError(shadowed.GetError());
    const auto shadowDelta = energy(shadowed.Unwrap()) - energy(off.Unwrap());
    std::printf("[PROBE_SHADOW] x=%zu y=%zu open=%g blocked=%g draw_faces=%u clears=%u loads=%u\n",
                rayTexel % 32, rayTexel / 32, delta, shadowDelta, shadowed.Unwrap().shadowFaces,
                shadowed.Unwrap().clears, shadowed.Unwrap().loads);
    EXPECT_LE(shadowDelta, .02F * delta);
    light.sourceRadius = .015F;
    const auto sphereShadow = ReadProbe();
    ASSERT_TRUE(sphereShadow.IsOk()) << FormatError(sphereShadow.GetError());
    EXPECT_LE(energy(sphereShadow.Unwrap()) - energy(off.Unwrap()), .02F * delta);
    light.sourceRadius = 0.F;
    ASSERT_TRUE(scene.scene.DestroyEntity(blocker.Unwrap()).IsOk());

    light.baked = true;
    const auto baked = Bake();
    ASSERT_TRUE(baked.IsOk()) << FormatError(baked.GetError());
    auto atlas = scene.scene.ShareLightmaps();
    ASSERT_TRUE(atlas);
    const auto combined = ReadProbe();
    ASSERT_TRUE(combined.IsOk()) << FormatError(combined.GetError());
    light.enabled = false;
    const auto bakedOnly = ReadProbe();
    ASSERT_TRUE(bakedOnly.IsOk()) << FormatError(bakedOnly.GetError());
    ASSERT_GT(energy(bakedOnly.Unwrap()), 0.F);
    const float bakedError = std::abs(energy(combined.Unwrap()) - energy(bakedOnly.Unwrap())) /
                             energy(bakedOnly.Unwrap());
    EXPECT_LE(bakedError, .02F);
    light.enabled = true;
    scene.world.ForEachEntityWith<scene::EnvironmentComponent>(
        [](auto, auto& environment) { environment.compensationEV = 8; });
    const auto adjusted = ReadProbe();
    ASSERT_TRUE(adjusted.IsOk()) << FormatError(adjusted.GetError());
    EXPECT_EQ(adjusted.Unwrap().hdr.faces, combined.Unwrap().hdr.faces);
    ASSERT_TRUE(scene.scene.SetLightmaps(nullptr).IsOk());
    const auto restored = ReadProbe();
    ASSERT_TRUE(restored.IsOk()) << FormatError(restored.GetError());
    EXPECT_NEAR(energy(restored.Unwrap()), energy(lit.Unwrap()), .02F * delta);
    std::printf("[PROBE_SHADOW] baked_overlap_relative_error=%g realtime_restored=%g\n", bakedError,
                energy(restored.Unwrap()));

    const auto image = scene.resources.Get(atlas->atlas);
    ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    auto bakedImage = image.Unwrap().get().GetDesc();
    auto invalid = std::make_shared<scene::LightmapSet>(*atlas);
    std::vector<std::byte> zeroAlpha(static_cast<std::size_t>(bakedImage.planes.ByteCount()));
    ASSERT_TRUE(bakedImage.planes.Read(0, zeroAlpha).IsOk());
    const auto planeBytes = 8ULL * bakedImage.pageWidth * bakedImage.pageHeight;
    for (std::uint32_t page = 0; page < bakedImage.pageCount; ++page) {
        const auto start = 2 * page * planeBytes;
        for (std::size_t offset = start + 6; offset < start + planeBytes; offset += 8)
            zeroAlpha[offset] = zeroAlpha[offset + 1] = std::byte{};
    }
    bakedImage.planes = resource::LightmapPlaneSource::FromMemory(std::move(zeroAlpha));
    auto invalidAtlas = scene.resources.RegisterLoaded(
        "/ray/uncovered-lightmap", resource::LightmapResource{std::move(bakedImage)});
    ASSERT_TRUE(invalidAtlas.IsOk()) << FormatError(invalidAtlas.GetError());
    invalid->atlas = invalidAtlas.Unwrap();
    const auto shield = AddMesh(3, Quad(.065F), black, {.54F, 0, .25F}, false);
    ASSERT_TRUE(shield.IsOk()) << FormatError(shield.GetError());
    auto& mesh = *scene.world.TryGetComponent<scene::MeshRenderer>(receiver.Unwrap());
    auto& shieldMesh = *scene.world.TryGetComponent<scene::MeshRenderer>(shield.Unwrap());
    for (const auto mode : {"Uncovered UV1", "Static backface", "Movable"}) {
        SCOPED_TRACE(mode);
        const auto backface = std::string_view{mode} == "Static backface";
        const auto movable = std::string_view{mode} == "Movable";
        ASSERT_TRUE(
            scene.scene
                .SetTransform(receiver.Unwrap(),
                              {.rotation = backface ? math::Quat{1, 0, 0, 0} : math::Quat{}})
                .IsOk());
        mesh.mobility = movable ? scene::MeshMobility::Movable : scene::MeshMobility::Static;
        ASSERT_TRUE(scene.scene.SetLightmaps(backface || movable ? atlas : invalid).IsOk());
        shieldMesh.visible = false;
        const auto open = ReadProbe();
        ASSERT_TRUE(open.IsOk()) << FormatError(open.GetError());
        EXPECT_NEAR(energy(open.Unwrap()), energy(lit.Unwrap()), .02F * delta);
        shieldMesh.visible = true;
        const auto closed = ReadProbe();
        ASSERT_TRUE(closed.IsOk()) << FormatError(closed.GetError());
        EXPECT_LE(energy(closed.Unwrap()) - energy(off.Unwrap()), .02F * delta);
        std::printf("[PROBE_SHADOW] %s open=%g blocked=%g\n", mode, energy(open.Unwrap()),
                    energy(closed.Unwrap()));
    }
    ASSERT_TRUE(scene.scene.SetLightmaps(nullptr).IsOk());
    ASSERT_TRUE(scene.resources.Unload(invalidAtlas.Unwrap()).IsOk());
}

TEST_F(ForwardRayLightmaps, ProbeCapturesAOneSidedRectangleWithItsShadowAtlas) {
    using namespace duct;
    ASSERT_TRUE(Sky(0).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.7F), white).IsOk());
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    const scene::Transform front{.position = {.55F, 0, .5F}, .rotation = math::Quat{1, 0, 0, 0}};
    ASSERT_TRUE(scene.scene.SetTransform(lamp, front).IsOk());
    auto& light =
        scene.world
            .AddComponent<scene::RectangleLight>(lamp, scene::RectangleLight{.luminance = 18,
                                                                             .width = .12F,
                                                                             .height = .08F,
                                                                             .range = 2,
                                                                             .castsShadow = true})
            .Unwrap()
            .get();
    const auto lit = ReadProbe();
    ASSERT_TRUE(lit.IsOk()) << FormatError(lit.GetError());
    EXPECT_EQ(lit.Unwrap().clears, 1U);
    EXPECT_GT(lit.Unwrap().shadowFaces, 0U);
    EXPECT_LE(lit.Unwrap().shadowFaces, 5U);
    const auto& face = lit.Unwrap().hdr.faces[5];
    const auto brightest =
        std::ranges::max_element(face, {}, [](const auto& rgb) { return rgb.x; }) - face.begin();
    ASSERT_GT(face[brightest].x, .025F);

    auto back = front;
    back.rotation = {};
    ASSERT_TRUE(scene.scene.SetTransform(lamp, back).IsOk());
    const auto away = ReadProbe();
    ASSERT_TRUE(away.IsOk()) << FormatError(away.GetError());
    light.enabled = false;
    const auto off = ReadProbe();
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    EXPECT_FLOAT_EQ(away.Unwrap().hdr.faces[5][brightest].x,
                    off.Unwrap().hdr.faces[5][brightest].x);
}

TEST_F(ForwardRayLightmaps, ProbeAtlasBatchesLoadAndRetireAtAllCancellationBoundaries) {
    using namespace duct;
    ASSERT_TRUE(Sky(0).IsOk());
    ASSERT_TRUE(AddMesh(1, Box({-2, -2, -2}, {2, 2, 2}), black, {}, false).IsOk());
    const auto probe = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::PointLight>(
                        lamp, scene::PointLight{.intensity = 2, .castsShadow = true})
                    .IsOk());
    auto& gpu = *setup.context.gpuRuntime;
    const auto settle = [&] {
        for (int slot = 0; slot < 2; ++slot) {
            const auto frame = Draw();
            ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        }
        gpu.CollectRetired();
    };
    ASSERT_NO_FATAL_FAILURE(settle());
    const auto refs = scene.resources.GetHeldRefCountTotal();
    std::optional<gpu_runtime::LedgerSnapshot> warmed;
    const auto run = [&](int cancelAt) {
        SCOPED_TRACE(cancelAt);
        auto frozen =
            editor::FrozenLightingScene::Freeze(scene.scene, scene.assets, scene.resources);
        ASSERT_TRUE(frozen.IsOk()) << FormatError(frozen.GetError());
        unsigned faces = 0, draws = 0, clears = 0, loads = 0;
        std::shared_ptr<render::ReflectionShadowCapture> group;
        const std::array probePositions{float3{0, 0, 1}, float3{0, .125F, 1}};
        auto created = render_runtime::HdrCubeCapture::Create(
            gpu, *scene.runtime, frozen.Unwrap()->RenderWorld(),
            std::span{probePositions}.first(cancelAt < 0 ? 2 : 1), 16, {"retire-probe-atlas"}, .05F,
            20,
            {.gpuFace =
                 [&](auto&, auto, auto, auto, auto, auto) {
                     ++faces;
                     return Result<void>::Ok();
                 },
             .strictLocalShadowBudget = true});
        ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
        auto capture = std::move(created).Unwrap();
        rhi::TextureHandle atlas;
        for (unsigned frame = 0; frame < 24 && !capture->IsComplete(); ++frame) {
            auto next = capture->NextViews();
            ASSERT_TRUE(next.IsOk());
            if (!next.Unwrap().empty())
                group = next.Unwrap().front().request.reflectionShadows;
            ASSERT_TRUE(group);
            if (group->probeIndex == 1)
                EXPECT_GE(capture->CompletedCubeCount(), 1U);
            auto rendered = RenderAndReadViewport(
                *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
                *scene.runtime, *scene.lifecycle, camera, {}, Views(), capture.get(), {}, nullptr,
                {}, [&](frame_graph::Graph& graph) -> Result<void> {
                    if (group->atlas.IsValid()) {
                        if (atlas.IsValid())
                            EXPECT_EQ(atlas, group->atlas);
                        atlas = group->atlas;
                    }
                    if (group->recording)
                        draws += group->recording->faces;
                    for (const auto& pass : graph.GetBuilder().GetDeclarations()) {
                        if (!pass.name.starts_with("reflection_shadow_prep/"))
                            continue;
                        for (const auto& use : pass.uses) {
                            clears += use.loadOp == rhi::LoadOp::Clear ? 1U : 0U;
                            loads += use.loadOp == rhi::LoadOp::Load ? 1U : 0U;
                        }
                    }
                    if (cancelAt == 0) {
                        EXPECT_TRUE(atlas.IsValid());
                        capture->Cancel();
                        return Result<void>::Err(ErrorCode::OperationCancelled,
                                                 "Cancel before atlas submission",
                                                 ErrorSubsystem::Rendering);
                    }
                    return Result<void>::Ok();
                });
            if (cancelAt == 0) {
                ASSERT_TRUE(rendered.IsErr());
                EXPECT_EQ(rendered.GetError().Code(), ErrorCode::OperationCancelled);
                EXPECT_EQ(group->submittedFaces, 0U);
                break;
            }
            ASSERT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
            if ((cancelAt == 1 && clears != 0) || (cancelAt == 2 && faces == 3)) {
                capture->Cancel();
                break;
            }
            ASSERT_TRUE(capture->Poll().IsOk());
        }
        if (cancelAt < 0) {
            EXPECT_TRUE(capture->IsComplete());
            EXPECT_EQ(faces, 12U);
            EXPECT_EQ(draws, 12U);
            EXPECT_EQ(clears, 2U);
            EXPECT_GE(loads, 2U);
        } else {
            EXPECT_FALSE(capture->IsComplete());
            EXPECT_EQ(faces, cancelAt == 2 ? 3U : 0U);
        }
        ASSERT_TRUE(capture->Poll().IsOk());
        EXPECT_TRUE(capture->IsRetired());
        ASSERT_TRUE(capture->Shutdown().IsOk());
        gpu.CollectRetired();
        ASSERT_TRUE(atlas.IsValid());
        EXPECT_TRUE(Device().GetTextureInfo(atlas).IsErr());
        frozen.Unwrap().reset();
        EXPECT_EQ(scene.resources.GetHeldRefCountTotal(), refs);
        ASSERT_NO_FATAL_FAILURE(settle());
        const auto ledger = gpu.CaptureLedgerSnapshot();
        if (warmed) {
            EXPECT_EQ(ledger.committedRhiResourceMirrorCount,
                      warmed->committedRhiResourceMirrorCount);
            EXPECT_EQ(ledger.committedRhiMirrorBytes, warmed->committedRhiMirrorBytes);
            EXPECT_EQ(ledger.runtimeAllocationLiveCount, warmed->runtimeAllocationLiveCount);
            EXPECT_EQ(ledger.runtimeAllocationRetiringCount,
                      warmed->runtimeAllocationRetiringCount);
            EXPECT_EQ(ledger.descriptorLiveCount, warmed->descriptorLiveCount);
            EXPECT_EQ(ledger.descriptorRetiredCount, warmed->descriptorRetiredCount);
        } else {
            warmed = ledger;
        }
        std::printf("[PROBE_ATLAS] cancel=%d faces=%u draws=%u clear=%u load=%u\n", cancelAt, faces,
                    draws, clears, loads);
    };
    for (const auto cancellation : {-1, 0, 1, 2})
        ASSERT_NO_FATAL_FAILURE(run(cancellation));
}

TEST_F(ForwardRayLightmaps, DocumentMeshArtifactBindsAtBakeAndBlocksRealtimeLightThroughWall) {
    using namespace duct;
    ASSERT_TRUE(Sky(0).IsOk());
    auto receiver = AddMesh(1, Quad(.16F), white, {-.45F, 0, 0});
    ASSERT_TRUE(receiver.IsOk());
    ASSERT_TRUE(AddMesh(2, Quad(.16F), white, {.45F, 0, 0}).IsOk());
    ASSERT_TRUE(AddMesh(3, Box({-.34F, -.6F, .2495F}, {-.12F, .6F, .2505F}), black).IsOk());
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(lamp, {.position = {0, 0, .5F}}).IsOk());
    ASSERT_TRUE(
        scene.world
            .AddComponent<scene::PointLight>(
                lamp,
                scene::PointLight{.color = {1, 0, 0}, .intensity = 1, .range = 2, .baked = true})
            .IsOk());
    const auto& ref = scene.world.TryGetComponent<scene::MeshRenderer>(receiver.Unwrap())->meshRef;
    const auto resolve = [&] {
        return scene_renderer::FindLoadedSceneMesh(ref, scene.assets, scene.resources, true);
    };
    ASSERT_TRUE(resolve().IsOk());
    EXPECT_TRUE(resolve().Unwrap().artifact.IsNull());
    const auto before = Draw();
    ASSERT_TRUE(before.IsOk()) << FormatError(before.GetError());
    const auto beforeDark = ReadPixel(before.Unwrap(), 35, 64).r;
    ASSERT_GT(beforeDark, 20);

    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->BakeLightmapsOnly();
    bool progressed = false;
    auto percent = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (bake->HasWork() && std::chrono::steady_clock::now() < deadline) {
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk())
            << bake->Status().diagnostic;
        const auto text = bake->StatusText();
        if (text.starts_with("Lightmaps ") && text.ends_with('%')) {
            const auto current = std::stoi(text.substr(10));
            EXPECT_GE(current, percent);
            percent = current;
            progressed |= current > 0;
        }
        ASSERT_TRUE(Draw().IsOk());
    }
    ASSERT_FALSE(bake->HasWork());
    EXPECT_TRUE(progressed);
    const auto* lightmaps = scene.scene.GetLightmaps();
    ASSERT_NE(lightmaps, nullptr);
    ASSERT_TRUE(resolve().IsOk());
    EXPECT_EQ(resolve().Unwrap().artifact,
              scene.assets.GetRegisteredArtifact(ref.assetId).Unwrap());

    scene_renderer::SceneRenderer renderer(scene.world, scene.resources, scene.assets);
    ASSERT_TRUE(renderer.OnUpdate({.hasActiveCamera = true}, {}, nullptr, false, lightmaps).IsOk());
    const auto extracted = renderer.GetRenderItemBatch().GetItems();
    const auto item = std::ranges::find(extracted, *scene.scene.GetSceneId(receiver.Unwrap()),
                                        &scene_renderer::RenderItem::sourceSceneEntity);
    ASSERT_NE(item, extracted.end());
    ASSERT_TRUE(item->lightmap);
    EXPECT_GT(item->lightmap->uvScaleBias.x, 0.0F);

    const auto after = Draw();
    ASSERT_TRUE(after.IsOk()) << FormatError(after.GetError());
    const auto dark = ReadPixel(after.Unwrap(), 35, 64);
    const auto lit = ReadPixel(after.Unwrap(), 93, 64);
    std::printf(
        "[LIGHTMAP_DOCUMENT] uv_scale=%.6f realtime_dark=%u baked_dark=(%u,%u,%u) lit_r=%u\n",
        item->lightmap->uvScaleBias.x, unsigned(beforeDark), unsigned(dark.r), unsigned(dark.g),
        unsigned(dark.b), unsigned(lit.r));
    EXPECT_EQ(dark.r, 0);
    EXPECT_EQ(dark.g, 0);
    EXPECT_EQ(dark.b, 0);
    EXPECT_GT(lit.r, 20);

    const auto oldAtlas = lightmaps->atlas;
    const auto meshHandle = resolve().Unwrap().handle;
    bake->BakeLightmapsOnly();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->HasWork());
    ASSERT_EQ(scene.scene.GetLightmaps(), lightmaps);

    std::size_t refsWithPlay = 0;
    {
        ecs::World playWorld;
        scene::World playScene(playWorld);
        scene::ComputeWorldTransforms playTransforms(playWorld);
        const auto cloned = scene.scene.CloneTo(playScene);
        ASSERT_TRUE(cloned.IsOk()) << FormatError(cloned.GetError());
        ASSERT_EQ(playScene.GetLightmaps(), lightmaps);

        const auto attached =
            scene.runtime->AttachWorld({.world = &playWorld,
                                        .sceneWorld = &playScene,
                                        .computeWorldTransforms = &playTransforms});
        ASSERT_TRUE(attached.IsOk()) << FormatError(attached.GetError());
        const auto play = [&]() -> Result<ViewportReadback> {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
            while (bake->HasWork() && std::chrono::steady_clock::now() < deadline) {
                DUCT_TRY_ASSIGN([[maybe_unused]] const auto viewport, Draw());
                DUCT_TRY(bake->Observe(editorRequest, false, projectAssets));
            }
            return RenderAndReadViewport(
                *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
                *scene.runtime, *scene.lifecycle, camera, {},
                {{.outputId = {"lightmap.play"},
                  .world = render_runtime::ViewAttachedWorld{attached.Unwrap()},
                  .camera = render_runtime::ViewExternalCamera{camera},
                  .extent = {kCaptureWidth, kCaptureHeight}}});
        }();
        ASSERT_TRUE(scene.runtime->DetachWorld(attached.Unwrap()).IsOk());
        ASSERT_FALSE(bake->HasWork()) << bake->Status().diagnostic;
        ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
        const auto newAtlas = scene.scene.GetLightmaps()->atlas;
        ASSERT_NE(newAtlas, oldAtlas);
        EXPECT_TRUE(scene.resources.IsValid(newAtlas));
        ASSERT_EQ(playScene.GetLightmaps()->atlas, oldAtlas);
        EXPECT_TRUE(scene.resources.IsValid(oldAtlas));
        EXPECT_TRUE(scene.resources.IsValid(meshHandle));
        EXPECT_TRUE(play.IsOk()) << FormatError(play.GetError());
        if (play.IsOk()) {
            const auto playDark = ReadPixel(play.Unwrap(), 35, 64);
            const auto playLit = ReadPixel(play.Unwrap(), 93, 64);
            std::printf("[LIGHTMAP_PLAY] dark=(%u,%u,%u) lit_r=%u\n", unsigned(playDark.r),
                        unsigned(playDark.g), unsigned(playDark.b), unsigned(playLit.r));
            EXPECT_EQ(playDark.r, dark.r);
            EXPECT_EQ(playDark.g, dark.g);
            EXPECT_EQ(playDark.b, dark.b);
            EXPECT_NEAR(playLit.r, lit.r, 1);
        }
        refsWithPlay = scene.resources.GetHeldRefCountTotal();
    }
    // Count after detaching so the only change is destruction of Play's baked snapshot.
    const auto refsAfterPlay = scene.resources.GetHeldRefCountTotal();
    EXPECT_EQ(refsWithPlay, refsAfterPlay + 4); // The old atlas and three unique receiver meshes.
    EXPECT_FALSE(scene.resources.IsValid(oldAtlas));
    EXPECT_TRUE(scene.resources.IsValid(scene.scene.GetLightmaps()->atlas));
    EXPECT_TRUE(scene.resources.IsValid(meshHandle));
    std::printf("[LIGHTMAP_PLAY_STOP] refs_before=%zu refs_after=%zu old_atlas_loaded=%d\n",
                refsWithPlay, refsAfterPlay, int(scene.resources.IsValid(oldAtlas)));

    ASSERT_TRUE(bake->Clear().IsOk());
    ASSERT_TRUE(resolve().IsOk());
    EXPECT_TRUE(resolve().Unwrap().artifact.IsNull());
}

TEST_F(ForwardRayLightmaps, PublishedLightmapSurvivesReopenClearUndoAndStandaloneStartup) {
    using namespace duct;
    // Preserve disjoint texels for the thin blocker without the former 32-texel minimum.
    ASSERT_TRUE(scene.scene.SetLightmapBakeSettings({64.F, 64}).IsOk());
    ASSERT_TRUE(Sky(0).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.16F), white, {-.45F, 0, 0}).IsOk());
    ASSERT_TRUE(AddMesh(2, Quad(.16F), white, {.45F, 0, 0}).IsOk());
    ASSERT_TRUE(AddMesh(3, Box({-.34F, -.6F, .2495F}, {-.12F, .6F, .2505F}), black).IsOk());
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(lamp, {.position = {0, 0, .5F}}).IsOk());
    ASSERT_TRUE(
        scene.world
            .AddComponent<scene::PointLight>(
                lamp,
                scene::PointLight{.color = {1, 0, 0}, .intensity = 1, .range = 2, .baked = true})
            .IsOk());
    const auto lampId = *scene.scene.GetSceneId(lamp);
    const auto startupCamera = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(startupCamera, {.position = {0, 0, 2}}).IsOk());
    const auto cameraId = *scene.scene.GetSceneId(startupCamera);
    const auto bakeCamera = camera;
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    camera = bakeCamera;
    editorRequest.quality.lightmapPairs = 8;
    const auto sourceId = *document->Source().sourceAssetId;
    const auto catalog = projectAssets.Snapshot();
    const config::Project project{.id = catalog->projectId,
                                  .projectRoot = catalog->catalog.projectRoot,
                                  .contentRoot = catalog->catalog.contentRoot,
                                  .defaultScene = "Room.ductscene"};
    resourceProject.project = project;

    // Both products use the project artifact locator. No fixture holds an exact mesh lease.
    resource::AssetManifest manifest;
    const auto stage = [&]<typename T>(core::AssetId asset, core::ArtifactId artifact,
                                       std::string name, resource::AssetKindId kind,
                                       std::span<const std::byte> bytes) {
        const std::string relative = ".duct/artifacts/test-room/" + name;
        ASSERT_TRUE(io::WriteBinaryFileAtomic(project.projectRoot / relative, bytes).IsOk());
        ASSERT_TRUE(scene.assets.Unregister(asset).IsOk());
        ASSERT_TRUE(
            scene.assets
                .RegisterAsset(asset,
                               "/project-assets/" + core::FormatGuid(project.id) + "/" + relative,
                               resource::Traits<T>::GetTypeHash(), artifact)
                .IsOk());
        manifest.assets.push_back({asset, artifact, std::string(resource::Traits<T>::GetTypeName()),
                                   relative, kind,
                                   static_cast<std::uint32_t>(manifest.assets.size())});
    };
    ASSERT_TRUE(
        std::filesystem::create_directories(project.projectRoot / ".duct/artifacts/test-room"));
    for (const auto index : {1U, 2U, 3U}) {
        const auto name = std::to_string(index) + ".ductmesh";
        const auto bytes = editor::ReadBinaryFile(fixtures->Subpath(name));
        ASSERT_TRUE(bytes.IsOk());
        ASSERT_NO_FATAL_FAILURE(
            stage.operator()<MeshResource>({0x73c2, index}, {0x73c3, index}, name,
                                           resource::asset_kind_ids::kMesh, bytes.Unwrap()));
    }
    for (const auto [asset, name] :
         {std::pair{white, "white.ductmat"}, std::pair{black, "black.ductmat"}}) {
        const auto handle =
            scene.resources.FindLoaded<MaterialResource>(scene.assets.GetPath(asset).Unwrap())
                .Unwrap();
        const auto bytes =
            resource::WriteMaterialToBytes(scene.resources.Get(handle).Unwrap().get());
        ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
        ASSERT_NO_FATAL_FAILURE(stage.operator()<MaterialResource>(
            asset, {asset.hi + 10, asset.lo}, name, resource::asset_kind_ids::kMaterial,
            bytes.Unwrap()));
    }
    const auto sky = scene.resources.FindLoaded<resource::EnvironmentResource>("/ray/sky").Unwrap();
    const auto skyBytes =
        resource::WriteEnvironmentToBytes(scene.resources.Get(sky).Unwrap().get());
    ASSERT_TRUE(skyBytes.IsOk()) << FormatError(skyBytes.GetError());
    ASSERT_NO_FATAL_FAILURE(stage.operator()<resource::EnvironmentResource>(
        {0x73c5, 1}, {0x73cf, 1}, "sky.ductenv", resource::asset_kind_ids::kEnvironmentMap,
        skyBytes.Unwrap()));
    documentResources.AcquireSceneResources(scene.scene);
    const auto initialSave = document->Save();
    ASSERT_TRUE(initialSave.IsOk()) << FormatError(initialSave.GetError());
    ASSERT_NO_FATAL_FAILURE(SettleAssets());
    ASSERT_FALSE(document->IsDirty());
    const auto initialScene = editor::ReadBinaryFile(document->Source().absolutePath);
    ASSERT_TRUE(initialScene.IsOk());
    const auto before = Draw();
    ASSERT_TRUE(before.IsOk()) << FormatError(before.GetError());
    ASSERT_GT(ReadPixel(before.Unwrap(), 35, 64).r, 20);

    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    const auto began = std::chrono::steady_clock::now();
    bake->BakeLightmapsOnly();
    bool shownBeforePublication = false;
    while (bake->HasWork() && std::chrono::steady_clock::now() - began < std::chrono::seconds(40)) {
        ASSERT_TRUE(projectAssets.Poll().IsOk()) << projectAssets.Diagnostic();
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        ASSERT_NE(bake->Status().phase, editor::LightingBakePhase::Failed)
            << bake->Status().diagnostic;
        shownBeforePublication |=
            scene.scene.GetLightmaps() && scene.scene.GetBakedLightmapAssetId().IsNull();
        ASSERT_TRUE(Draw().IsOk()) << bake->Status().diagnostic;
    }
    ASSERT_FALSE(bake->HasWork()) << bake->Status().diagnostic;
    ASSERT_TRUE(shownBeforePublication);
    const auto id = scene.scene.GetBakedLightmapAssetId();
    ASSERT_FALSE(id.IsNull()) << bake->Status().diagnostic;
    ASSERT_TRUE(document->IsDirty());
    const auto recipes = projectAssets.ReadLightingBakeTargets(sourceId, std::array{id});
    ASSERT_TRUE(recipes.IsOk()) << FormatError(recipes.GetError());
    const auto recipe =
        std::ranges::find(recipes.Unwrap(), id, &asset_database::LightingBakeTarget::assetId);
    ASSERT_NE(recipe, recipes.Unwrap().end());
    EXPECT_EQ(recipe->kind, resource::asset_kind_ids::kSurfaceLightmap);
    EXPECT_FALSE(recipe->inputRevision.empty());
    const auto outputPath = scene.assets.GetPath(id);
    ASSERT_TRUE(outputPath.IsOk());
    const auto output = scene.vfs.Resolve(outputPath.Unwrap());
    ASSERT_TRUE(output.IsOk()) << FormatError(output.GetError());
    ASSERT_TRUE(std::filesystem::exists(output.Unwrap()));
    const auto outputArtifact = scene.assets.GetRegisteredArtifact(id).Unwrap();
    const auto unchangedScene = editor::ReadBinaryFile(document->Source().absolutePath);
    ASSERT_TRUE(unchangedScene.IsOk());
    EXPECT_EQ(unchangedScene.Unwrap(), initialScene.Unwrap());
    const auto save = document->Save();
    ASSERT_TRUE(save.IsOk()) << FormatError(save.GetError());
    ASSERT_NO_FATAL_FAILURE(SettleAssets());

    const auto scenePath = project.contentRoot / project.defaultScene;
    const auto saved = editor::ReadBinaryFile(scenePath);
    ASSERT_TRUE(saved.IsOk());
    ASSERT_GE(saved.Unwrap().size(), 28U);
    EXPECT_EQ(saved.Unwrap()[4], std::byte{9});

    ASSERT_TRUE(bake->Shutdown().IsOk());
    const auto registered = resourceDocuments.Register(std::move(document));
    ASSERT_TRUE(registered.IsOk()) << FormatError(registered.GetError());
    resourceDocuments.SetActiveDocument(registered.Unwrap());
    resourceEdits.SetActiveDocument(resourceDocuments.GetActiveDocument());
    editor::SceneDocumentController controller({
        .documents = &resourceDocuments,
        .sceneWorld = &scene.scene,
        .serializer = &serializer,
        .commandStack = &commands,
        .sceneEdit = &resourceEdits,
        .binding = &resourceBinding,
        .projectSession = &resourceProject,
        .projectAssets = &projectAssets,
    });
    const auto reopen = [&] {
        const auto opened =
            controller.OpenScene(scenePath, editor::OpenSceneDirtyPolicy::ReplaceDirty);
        ASSERT_TRUE(opened.IsOk()) << FormatError(opened.GetError());
        editorRequest.document =
            static_cast<editor::SceneDocument*>(resourceDocuments.GetActiveDocument());
        ++generation;
        documentResources.AcquireSceneResources(scene.scene);
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk())
            << bake->Status().diagnostic;
    };
    ASSERT_NO_FATAL_FAILURE(reopen());
    ASSERT_EQ(scene.scene.GetBakedLightmapAssetId(), id);
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
    EXPECT_FALSE(editorRequest.document->IsDirty());
    const auto assertBaked = [&](const Result<ViewportReadback>& rendered, const char* phase) {
        ASSERT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
        const auto dark = ReadPixel(rendered.Unwrap(), 35, 64);
        const auto lit = ReadPixel(rendered.Unwrap(), 93, 64);
        std::printf("[DLM0_GPU] phase=%s dark=(%u,%u,%u) lit=(%u,%u,%u)\n", phase, unsigned(dark.r),
                    unsigned(dark.g), unsigned(dark.b), unsigned(lit.r), unsigned(lit.g),
                    unsigned(lit.b));
        EXPECT_EQ(dark.r, 0);
        EXPECT_EQ(dark.g, 0);
        EXPECT_EQ(dark.b, 0);
        EXPECT_GT(lit.r, 20);
    };
    const auto leftL0 = SampleLightmap(1);
    const auto rightL0 = SampleLightmap(2);
    const auto mounted = scene.scene.GetLightmaps()->atlas;
    std::printf(
        "[DLM0_GPU] phase=reopen mounted=%u:%u left_L0=(%g,%g,%g,%g) right_L0=(%g,%g,%g,%g)\n",
        mounted.index, mounted.generation, leftL0.x, leftL0.y, leftL0.z, leftL0.w, rightL0.x,
        rightL0.y, rightL0.z, rightL0.w);
    EXPECT_EQ(leftL0, (float4{0, 0, 0, 1}));
    EXPECT_GT(rightL0.x, 0.F);
    EXPECT_EQ(rightL0.w, 1.F);
    ASSERT_NO_FATAL_FAILURE(assertBaked(Draw(), "reopen"));
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_FALSE(bake->BakeStartedNs());
    EXPECT_EQ(bake->StatusText(), "Up to date.");
    EXPECT_FALSE(projectAssets.IsScanning());
    std::printf("[DLM0_GPU] reopen_lightmap_submissions=0 status=%s\n", bake->StatusText().c_str());

    ASSERT_TRUE(bake->Clear().IsOk());
    EXPECT_TRUE(scene.scene.GetBakedLightmapAssetId().IsNull());
    EXPECT_EQ(scene.scene.GetLightmaps(), nullptr);
    const auto cleared = Draw();
    ASSERT_TRUE(cleared.IsOk()) << FormatError(cleared.GetError());
    const auto clearedDark = ReadPixel(cleared.Unwrap(), 35, 64);
    std::printf("[DLM0_GPU] phase=clear dark=(%u,%u,%u)\n", unsigned(clearedDark.r),
                unsigned(clearedDark.g), unsigned(clearedDark.b));
    EXPECT_GT(clearedDark.r, 20);
    ASSERT_TRUE(commands.Undo(editorRequest.document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(scene.scene.GetBakedLightmapAssetId(), id);
    ASSERT_NO_FATAL_FAILURE(assertBaked(Draw(), "undo"));
    ASSERT_TRUE(commands.Redo(editorRequest.document->CommandContext()).IsOk());
    EXPECT_TRUE(scene.scene.GetBakedLightmapAssetId().IsNull());
    EXPECT_EQ(scene.scene.GetLightmaps(), nullptr);
    ASSERT_TRUE(commands.Undo(editorRequest.document->CommandContext()).IsOk());
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr);

    const auto runtimePayload = project.contentRoot / "lightmap.ductlightmap";
    ASSERT_TRUE(std::filesystem::copy_file(output.Unwrap(), runtimePayload));
    manifest.assets.push_back(
        {id, outputArtifact,
         std::string(resource::Traits<resource::LightmapResource>::GetTypeName()),
         "lightmap.ductlightmap", resource::asset_kind_ids::kSurfaceLightmap,
         static_cast<std::uint32_t>(manifest.assets.size())});
    const auto manifestBytes = asset_manifest_io::WriteManifestToJson(manifest);
    ASSERT_TRUE(manifestBytes.IsOk()) << FormatError(manifestBytes.GetError());
    ASSERT_TRUE(io::WriteBinaryFileAtomic(project.contentRoot / "runtime.ductmanifest",
                                          manifestBytes.Unwrap())
                    .IsOk());
    const auto standalone = [&](bool fresh, const char* phase) {
        tests::rendering::ForwardGpuScene runtime;
        ASSERT_TRUE(runtime.vfs.Mount({"/project", project.contentRoot}).IsOk());
        ASSERT_TRUE(runtime.vfs.Mount({"/engine", DUCT_ENGINE_RESOURCE_DIR}).IsOk());
        ASSERT_TRUE(runtime.assets
                        .RegisterAsset(scene_renderer::kBrdfLutAssetId,
                                       scene_renderer::kBrdfLutVfsPath,
                                       resource::Traits<resource::TextureResource>::GetTypeHash())
                        .IsOk());
        scene::ComputeWorldTransforms transforms(runtime.world);
        camera::CameraSystem cameras(runtime.world);
        runtime.world.SetSingleton<scene::Viewport>(1.F);
        app::EngineContext engine{.vfs = &runtime.vfs,
                                  .assetRegistry = &runtime.assets,
                                  .resourceRegistry = &runtime.resources,
                                  .project = &project,
                                  .world = &runtime.world,
                                  .sceneWorld = &runtime.scene,
                                  .computeWorldTransforms = &transforms,
                                  .cameraSystem = &cameras};
        config::EngineConfig config;
        config.runtime = {.startupCamera = cameraId,
                          .assetManifest = "runtime.ductmanifest",
                          .fovYDegrees = 53.1301F,
                          .nearPlane = .05F,
                          .farPlane = 10};
        const auto prepared = duct::runtime::PrepareProjectScene(engine, config);
        ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
        EXPECT_EQ(runtime.scene.GetBakedLightmapAssetId(), id);
        if (fresh) {
            ASSERT_NE(runtime.scene.GetLightmaps(), nullptr);
            EXPECT_EQ(runtime.scene.GetLightmaps()->artifactId, outputArtifact);
        } else {
            EXPECT_EQ(runtime.scene.GetLightmaps(), nullptr);
        }
        render_runtime::CreateOptions options;
        options.output = render_runtime::ViewportOutput::ViewportTexture;
        options.environmentPolicy = render_runtime::EnvironmentPolicy::AllowNoEnvironment;
        ASSERT_TRUE(
            runtime.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner, &cameras).IsOk());
        const auto drawn = RenderAndReadViewport(*setup.context.platform, Device(),
                                                 setup.context.primaryPresentationTarget,
                                                 *runtime.runtime, *runtime.lifecycle, camera, {},
                                                 {{.outputId = {"runtime.lightmap"},
                                                   .camera = render_runtime::ViewEcsCamera{},
                                                   .extent = {kCaptureWidth, kCaptureHeight}}});
        if (fresh) {
            ASSERT_NO_FATAL_FAILURE(assertBaked(drawn, phase));
        } else {
            ASSERT_TRUE(drawn.IsOk()) << FormatError(drawn.GetError());
            const auto dark = ReadPixel(drawn.Unwrap(), 35, 64);
            std::printf("[DLM0_GPU] phase=%s realtime_r=%u\n", phase, unsigned(dark.r));
            EXPECT_GT(dark.r, 20);
        }
        ASSERT_TRUE(runtime.Shutdown().IsOk());
        ASSERT_TRUE(runtime.scene.SetLightmaps(nullptr).IsOk());
        runtime.world = ecs::World{};
        EXPECT_EQ(runtime.resources.GetHeldRefCountTotal(), 0U);
        EXPECT_EQ(runtime.resources.GetLoadedCount(), 0U);
    };

    const auto saveCurrent = [&] {
        const auto output = editorRequest.document->Save();
        ASSERT_TRUE(output.IsOk()) << FormatError(output.GetError());
        ASSERT_NO_FATAL_FAILURE(SettleAssets());
    };
    const auto expectEdited = [&](const char* phase) {
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
        EXPECT_EQ(scene.scene.GetLightmaps()->artifactId, outputArtifact);
        EXPECT_TRUE(bake->LightmapsNeedRebake());
        ASSERT_NO_FATAL_FAILURE(saveCurrent());
        ASSERT_NO_FATAL_FAILURE(standalone(false, phase));
    };

    const core::SceneEntityId receiverId{0x73c4, 2};
    const scene::Transform receiverBefore{.position = {.45F, 0, 0}};
    auto receiverAfter = receiverBefore;
    receiverAfter.position.y += .1F;
    auto& commandContext = editorRequest.document->CommandContext();
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<editor_documents::SetTransformCommand>(
                                 receiverId, receiverBefore, receiverAfter),
                             commandContext)
                    .IsOk());
    ASSERT_NO_FATAL_FAILURE(expectEdited("runtime-moved"));
    ASSERT_TRUE(commands.Undo(commandContext).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
    EXPECT_FALSE(bake->LightmapsNeedRebake());
    ASSERT_NO_FATAL_FAILURE(saveCurrent());
    ASSERT_NO_FATAL_FAILURE(standalone(true, "runtime-transform-undo"));

    auto& editedLamp =
        *scene.world.TryGetComponent<scene::PointLight>(*scene.scene.FindBySceneId(lampId));
    editedLamp.intensity *= 2;
    ASSERT_NO_FATAL_FAILURE(expectEdited("runtime-light-edited"));
    ASSERT_NO_FATAL_FAILURE(reopen());
    EXPECT_EQ(scene.scene.GetBakedLightmapAssetId(), id);
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
    EXPECT_EQ(scene.scene.GetLightmaps()->artifactId, outputArtifact);
    EXPECT_TRUE(bake->LightmapsNeedRebake());
    ASSERT_NO_FATAL_FAILURE(assertBaked(Draw(), "reopen-stale-preview"));

    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, saved.Unwrap()).IsOk());
    ASSERT_NO_FATAL_FAILURE(reopen());
    auto& receiver =
        *scene.world.TryGetComponent<scene::MeshRenderer>(*scene.scene.FindBySceneId(receiverId));
    receiver.materials[0] = {.assetId = black};
    ASSERT_NO_FATAL_FAILURE(expectEdited("runtime-material-edited"));
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, saved.Unwrap()).IsOk());

    ASSERT_TRUE(std::filesystem::remove(output.Unwrap()));
    const auto warningCursor = log::SnapshotRecentEntries().nextSequence;
    ASSERT_NO_FATAL_FAILURE(reopen());
    EXPECT_EQ(scene.scene.GetBakedLightmapAssetId(), id);
    EXPECT_EQ(scene.scene.GetLightmaps(), nullptr);
    EXPECT_TRUE(bake->LightmapsNeedRebake());
    ASSERT_TRUE(bake->Shutdown().IsOk());
    ASSERT_TRUE(scene.Shutdown().IsOk());
    ASSERT_NO_FATAL_FAILURE(standalone(true, "runtime-clean"));
    Device().WaitIdle();
    setup.context.gpuRuntime->CollectRetired();
    const auto ledger = setup.context.gpuRuntime->CaptureLedgerSnapshot();
    std::printf("[DLM0_GPU] exit_allocations=%u retiring=%u descriptors=%u/%u readbacks=%u\n",
                ledger.runtimeAllocationLiveCount, ledger.runtimeAllocationRetiringCount,
                ledger.descriptorLiveCount, ledger.descriptorRetiredCount,
                ledger.readbackTicketCount);
    EXPECT_EQ(ledger.runtimeAllocationLiveCount, 0U);
    EXPECT_EQ(ledger.runtimeAllocationRetiringCount, 0U);
    EXPECT_EQ(ledger.descriptorLiveCount, 0U);
    EXPECT_EQ(ledger.descriptorRetiredCount, 0U);
    EXPECT_EQ(ledger.readbackTicketCount, 0U);
    EXPECT_TRUE(std::ranges::none_of(
        Device().CaptureResourceLeakReport().committedResources,
        [](const auto& record) { return record.handleKind == "AccelerationStructure"; }));
    ASSERT_TRUE(std::filesystem::remove(runtimePayload));
    ASSERT_NO_FATAL_FAILURE(standalone(false, "runtime-missing"));
    const auto warnings = log::ReadRecentDelta(warningCursor - 1);
    for (const auto category : {"EditorDocumentController", "RuntimeProjectScene"}) {
        EXPECT_TRUE(std::ranges::any_of(warnings.entries, [&](const auto& event) {
            return event.entry.level == log::Level::Warn && event.entry.category == category &&
                   event.entry.message.find("Surface lightmap") != std::string::npos;
        })) << category;
    }
}

TEST_F(ForwardRayLightmaps, StandaloneConstantSkyPublishesAndRendersShelfReceivers) {
    using namespace duct;
    editorRequest.quality.lightmapPairs = editor::LightingBakeQuality{}.lightmapPairs;
    ASSERT_TRUE(Sky(.5F).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.29F), white, {-.5F, 0, 0}).IsOk());
    ASSERT_TRUE(AddMesh(2, Quad(.22F), white, {.5F, 0, 0}).IsOk());
    ASSERT_TRUE(AddMesh(3, Quad(.17F), white, {0, .62F, 0}).IsOk());
    ASSERT_FALSE(scene.world.HasEntitiesWith<const scene::IrradianceVolume>());
    const auto before = Draw();
    ASSERT_TRUE(before.IsOk()) << FormatError(before.GetError());
    auto run = Bake();
    ASSERT_TRUE(run.IsOk()) << FormatError(run.GetError());
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
    const auto& set = *scene.scene.GetLightmaps();
    EXPECT_EQ(set.surfaces.size(), 3U);
    EXPECT_EQ(scene.resources.Get(set.atlas).Unwrap().get().GetDesc().pageWidth, 64U);
    for (std::uint64_t id : {1U, 2U, 3U}) {
        // Each 32-wide tile resides in a 64-wide atlas. In particular the last
        // receiver is followed by an empty tile, not by another valid row.
        const auto energy = SampleLightmap(id, {.67F, .8F});
        const auto direction = SampleLightmap(id, {.67F, .8F}, true);
        const float error = std::abs(energy.x - .5F * math::kPi);
        std::printf("[LIGHTMAP_SKY] recv=%llu L0=%.8f absError=%.8f L1=(%.8f,%.8f,%.8f)\n",
                    static_cast<unsigned long long>(id), energy.x, error, direction.x, direction.y,
                    direction.z);
        EXPECT_NEAR(energy.x, .5F * math::kPi, .001F);
        EXPECT_NEAR(energy.y, energy.x, .001F);
        EXPECT_NEAR(energy.z, energy.x, .001F);
        EXPECT_FLOAT_EQ(energy.w, 1.F);
        EXPECT_FLOAT_EQ(direction.x, 0.F);
        EXPECT_FLOAT_EQ(direction.y, 0.F);
        EXPECT_FLOAT_EQ(direction.z, 0.F);
    }
    const auto after = Draw();
    ASSERT_TRUE(after.IsOk()) << FormatError(after.GetError());
    for (auto x : {32U, 96U})
        EXPECT_GT(ReadPixel(after.Unwrap(), x, 64).r, ReadPixel(before.Unwrap(), x, 64).r + 30);
}

TEST_F(ForwardRayLightmaps, ReflectionsWaitForThePublishedAtlasAndStayFreshAcrossReopen) {
    using namespace duct;
    ASSERT_TRUE(Sky(.25F).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.3F), white).IsOk());
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(lamp, {.position = {0, 0, .5F}}).IsOk());
    ASSERT_TRUE(
        scene.world
            .AddComponent<scene::PointLight>(
                lamp,
                scene::PointLight{.intensity = 1, .range = 2, .baked = true, .castsShadow = true})
            .IsOk());
    const auto probe = scene.scene.CreateEntity().Unwrap();
    const auto probeId = *scene.scene.GetSceneId(probe);
    ASSERT_TRUE(scene.scene.SetTransform(probe, {.position = {0, 0, 1}}).IsOk());
    ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    editorRequest.quality.lightmapPairs = 8;
    editorRequest.quality.sampleStages = {4};
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    // Match Bake from an already running editor viewport.
    const auto initialFrame = Draw();
    ASSERT_TRUE(initialFrame.IsOk()) << FormatError(initialFrame.GetError());
    const auto drive = [&](bool expectCapture) {
        bool sawCapture = false;
        // Cold GPU-validation PSO creation is not bake progress. Bound submitted frames, and let
        // the asset worker settle separately so it cannot exhaust the frame budget.
        for (int frame = 0; frame < 80 && bake->HasWork(); ++frame) {
            ASSERT_NO_FATAL_FAILURE(SettleAssets());
            ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
            ASSERT_NE(bake->Status().phase, editor::LightingBakePhase::Failed)
                << bake->Status().diagnostic;
            if (bake->Capture()) {
                ASSERT_TRUE(expectCapture);
                ASSERT_EQ(bake->Status().stage, editor::LightingBakeStage::Reflections);
                EXPECT_EQ(bake->Status().targetSamples, editorRequest.quality.sampleStages.back());
                ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
                EXPECT_FALSE(scene.scene.GetLightmaps()->artifactId.IsNull());
                EXPECT_FALSE(scene.scene.GetBakedLightmapAssetId().IsNull());
                sawCapture = true;
            }
            const auto rendered = Draw();
            ASSERT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
        }
        EXPECT_FALSE(bake->HasWork()) << bake->StatusText() << ": " << bake->Status().diagnostic;
        EXPECT_EQ(sawCapture, expectCapture);
    };
    bake->Bake();
    ASSERT_NO_FATAL_FAILURE(drive(true));
    ASSERT_TRUE(bake->Status().published);
    ASSERT_TRUE(document->Save().IsOk());
    ASSERT_NO_FATAL_FAILURE(SettleAssets());
    const auto savedPath = document->Source().absolutePath;
    const auto expectedAtlas = scene.scene.GetLightmaps()->artifactId;
    const auto getReflection = [&] {
        return scene.world.TryGetComponent<scene::ReflectionProbe>(
            *scene.scene.FindBySceneId(probeId));
    };
    const auto bakedReflection = getReflection()->reflection.assetId;
    ASSERT_FALSE(bakedReflection.IsNull());

    ASSERT_TRUE(bake->Shutdown().IsOk());
    const auto catalog = projectAssets.Snapshot();
    resourceProject.project = config::Project{.id = catalog->projectId,
                                              .projectRoot = catalog->catalog.projectRoot,
                                              .contentRoot = catalog->catalog.contentRoot,
                                              .defaultScene = "Room.ductscene"};
    const auto registered = resourceDocuments.Register(std::move(document));
    ASSERT_TRUE(registered.IsOk()) << FormatError(registered.GetError());
    resourceDocuments.SetActiveDocument(registered.Unwrap());
    resourceEdits.SetActiveDocument(resourceDocuments.GetActiveDocument());
    editor::SceneDocumentController controller({
        .documents = &resourceDocuments,
        .sceneWorld = &scene.scene,
        .serializer = &serializer,
        .commandStack = &commands,
        .sceneEdit = &resourceEdits,
        .binding = &resourceBinding,
        .projectSession = &resourceProject,
        .projectAssets = &projectAssets,
    });
    const auto reopen = controller.OpenScene(savedPath, editor::OpenSceneDirtyPolicy::ReplaceDirty);
    ASSERT_TRUE(reopen.IsOk()) << FormatError(reopen.GetError());
    editorRequest.document =
        static_cast<editor::SceneDocument*>(resourceDocuments.GetActiveDocument());
    documentResources.AcquireSceneResources(scene.scene);
    ++generation;
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
    EXPECT_EQ(scene.scene.GetLightmaps()->artifactId, expectedAtlas);
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->StatusText(), "Up to date.");
    EXPECT_FALSE(bake->HasWork());

    // Unchanged receiver geometry, different energy: replace the atlas, not the probe.
    scene.world.ForEachEntityWith<scene::PointLight>(
        [](auto, auto& light) { light.intensity *= 2; });
    bake->BakeLightmapsOnly();
    ASSERT_NO_FATAL_FAILURE(drive(false));
    EXPECT_NE(scene.scene.GetLightmaps()->artifactId, expectedAtlas);
    EXPECT_EQ(getReflection()->reflection.assetId, bakedReflection);
    EXPECT_EQ(bake->ProbeState(probeId).validity, editor::LightingProbeValidity::OutOfDate);
    bake->Bake();
    ASSERT_NO_FATAL_FAILURE(drive(true));
    EXPECT_EQ(bake->ProbeState(probeId).validity, editor::LightingProbeValidity::Baked);

    const auto reflectionArtifact = scene.assets.GetRegisteredArtifact(bakedReflection).Unwrap();
    const auto lightmapAsset = scene.scene.GetBakedLightmapAssetId();
    const auto lightmapArtifact = scene.assets.GetRegisteredArtifact(lightmapAsset).Unwrap();
    const auto assertPreviousPublication = [&] {
        EXPECT_EQ(bake->Capture(), nullptr);
        EXPECT_EQ(getReflection()->reflection.assetId, bakedReflection);
        EXPECT_EQ(scene.assets.GetRegisteredArtifact(bakedReflection).Unwrap(), reflectionArtifact);
        EXPECT_EQ(scene.scene.GetBakedLightmapAssetId(), lightmapAsset);
        EXPECT_EQ(scene.assets.GetRegisteredArtifact(lightmapAsset).Unwrap(), lightmapArtifact);
    };
    bake->RebuildAll();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(assertPreviousPublication());
    bake->Cancel();
    ASSERT_NO_FATAL_FAILURE(drive(false));
    ASSERT_NO_FATAL_FAILURE(assertPreviousPublication());

    bake->RebuildAll();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    scene.world.ForEachEntityWith<scene::PointLight>(
        [](auto, auto& light) { light.shadowDepthBias = 2; });
    ASSERT_NO_FATAL_FAILURE(drive(false));
    ASSERT_NO_FATAL_FAILURE(assertPreviousPublication());

    // 22 Point lights request 132 faces, above the hard 128-face budget at any tile size.
    std::vector<ecs::EntityHandle> excess;
    for (unsigned i = 0; i < 22; ++i) {
        const auto extra = scene.scene.CreateEntity().Unwrap();
        ASSERT_TRUE(scene.world
                        .AddComponent<scene::PointLight>(
                            extra, scene::PointLight{.intensity = 1, .castsShadow = true})
                        .IsOk());
        excess.push_back(extra);
    }
    auto shadowBudgetRequest = editorRequest;
    shadowBudgetRequest.mode = editor::LightingBakeMode::RebuildAll;
    auto& receiver =
        *scene.world.TryGetComponent<scene::MeshRenderer>(*scene.scene.FindBySceneId({0x73c4, 1}));
    receiver.mobility = scene::MeshMobility::Movable; // Isolate the failing reflection stage.
    ASSERT_TRUE(bake->Request(shadowBudgetRequest).IsOk());
    const auto overBudget = Draw();
    ASSERT_TRUE(overBudget.IsErr());
    EXPECT_EQ(overBudget.GetError().Code(), ErrorCode::PoolExhausted);
    EXPECT_NE(overBudget.GetError().Message().find("local shadow atlas budget"), std::string::npos);
    EXPECT_TRUE(scene.runtime->GetFrameDiagnostics().reflectionShadowBudgetExceeded);
    bake->Fail(overBudget.GetError());
    ASSERT_TRUE(bake->Poll().IsOk());
    ASSERT_NO_FATAL_FAILURE(assertPreviousPublication());
    receiver.mobility = scene::MeshMobility::Static;
    for (const auto extra : excess)
        ASSERT_TRUE(scene.scene.DestroyEntity(extra).IsOk());

    // A static receiver with no UV1 fails during CPU preparation, before any reflection face.
    ASSERT_TRUE(AddMesh(2, MakeQuadMesh(-.1F, .1F, -.1F, .1F), white).IsOk());
    bake->Bake();
    const auto failureDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (bake->HasWork() && std::chrono::steady_clock::now() < failureDeadline) {
        const auto advanced = bake->Observe(editorRequest, false, projectAssets);
        if (advanced.IsErr())
            break;
        ASSERT_NO_FATAL_FAILURE(assertPreviousPublication());
    }
    EXPECT_EQ(bake->Status().phase, editor::LightingBakePhase::Failed);
    EXPECT_NE(bake->Status().diagnostic.find("UV"), std::string::npos);
    ASSERT_NO_FATAL_FAILURE(assertPreviousPublication());
}

TEST_F(ForwardRayLightmaps, LastTraceTileOf1024ReceiverRetainsConstantSky) {
    using namespace duct;
    ASSERT_TRUE(Sky(.5F).IsOk());
    // At 16 texels/metre and a 1% UV1 span, 0.8 m requests 1280 interior
    // texels. The receiver must outgrow a 1024-texel page to test the last tile.
    auto quad = Quad(.4F);
    std::vector<StaticMeshVertex> vertices(quad.GetVertices().begin(), quad.GetVertices().end());
    for (auto& v : vertices)
        v.texCoord1 = float2{.98F, .98F} + v.texCoord0 * .01F;
    ASSERT_TRUE(AddMesh(1, MeshResource{std::move(vertices), {0, 1, 2, 0, 2, 3}}, white).IsOk());
    ASSERT_TRUE(scene.scene.SetLightmapBakeSettings({16.F, 1024}).IsOk());
    // Cancel the CPU job before its first poll can create or submit any GPU work.
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    auto preparing = editorRequest;
    preparing.mode = editor::LightingBakeMode::LightmapsOnly;
    ASSERT_TRUE(bake->Request(std::move(preparing)).IsOk());
    EXPECT_EQ(bake->StatusText(), "Preparing lightmaps\xE2\x80\xA6");
    EXPECT_TRUE(bake->HasWork());
    bake->Cancel();
    ASSERT_TRUE(bake->Shutdown().IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(scene.scene.GetLightmaps(), nullptr);
    const auto run = Bake();
    ASSERT_TRUE(run.IsOk()) << FormatError(run.GetError());
    const auto& atlas =
        scene.resources.Get(scene.scene.GetLightmaps()->atlas).Unwrap().get().GetDesc();
    EXPECT_EQ(atlas.pageWidth, 1024U);
    EXPECT_EQ(atlas.pageHeight, 1024U);
    EXPECT_GT(atlas.pageCount, 1U);
    const auto energy = SampleLightmap(1, {.985F, .985F});
    EXPECT_NEAR(energy.x, .5F * math::kPi, .001F);
    EXPECT_FLOAT_EQ(energy.w, 1.F);
    const auto direction = SampleLightmap(1, {.985F, .985F}, true);
    EXPECT_FLOAT_EQ(direction.x, 0.F);
    EXPECT_FLOAT_EQ(direction.y, 0.F);
    EXPECT_FLOAT_EQ(direction.z, 0.F);
}

TEST_F(ForwardRayLightmaps, CancelBetweenHardwarePreparationStepsAndRetry) {
    using namespace duct;
    ASSERT_TRUE(Device().GetFeatureProfile().supportsInlineRayQuery);
    editorRequest.rayBakeBackend = editor::RayBakeBackendPreference::Hardware;
    editorRequest.quality.lightmapPairs = 1;
    ASSERT_TRUE(Sky(.25F).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.2F), white, {-.5F, -.4F, 0}).IsOk());
    const auto initial = Bake(true);
    ASSERT_TRUE(initial.IsOk()) << FormatError(initial.GetError());
    const auto oldAtlas = scene.scene.GetLightmaps()->atlas;
    for (std::uint64_t i = 0; i < 8; ++i)
        ASSERT_TRUE(AddMesh(i + 2, Quad(.04F), white, {-.7F + float(i) * .2F, .4F, 0}).IsOk());

    auto request = editorRequest;
    request.mode = editor::LightingBakeMode::LightmapsOnly;
    ASSERT_TRUE(bake->Request(request).IsOk());
    const auto countBlas = [&] {
        return std::ranges::count_if(Device().CaptureResourceLeakReport().committedResources,
                                     [](const auto& r) { return r.debugName == "ray_bake_blas"; });
    };
    const auto countTlas = [&] {
        return std::ranges::count_if(Device().CaptureResourceLeakReport().committedResources,
                                     [](const auto& r) { return r.debugName == "ray_bake_tlas"; });
    };
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
    while (countTlas() == 0 && std::chrono::steady_clock::now() < deadline) {
        const auto observed = bake->Observe(request, false, projectAssets);
        ASSERT_TRUE(observed.IsOk()) << FormatError(observed.GetError());
        if (countTlas() == 0) {
            const auto frame = Draw();
            ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        }
    }
    ASSERT_EQ(countTlas(), 1);
    EXPECT_EQ(countBlas(), 0);
    const auto stepped = bake->Poll();
    ASSERT_TRUE(stepped.IsOk()) << FormatError(stepped.GetError());
    EXPECT_EQ(countBlas(), 8); // One preparation step; the ninth BLAS is not allocated.

    bake->Cancel();
    ASSERT_TRUE(bake->Poll().IsOk());
    ASSERT_FALSE(bake->HasWork());
    Device().WaitIdle();
    setup.context.gpuRuntime->CollectRetired();
    EXPECT_EQ(countBlas(), 0);
    EXPECT_EQ(countTlas(), 0);
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
    EXPECT_EQ(scene.scene.GetLightmaps()->atlas, oldAtlas);

    const auto retry = Bake(true);
    ASSERT_TRUE(retry.IsOk()) << FormatError(retry.GetError());
    EXPECT_NE(scene.scene.GetLightmaps()->atlas, oldAtlas);
    EXPECT_NEAR(SampleLightmap(9).x, .25F * math::kPi, .001F);
}

TEST_F(ForwardRayLightmaps, CancellingAtlasUploadKeepsThePreviouslyMountedBake) {
    using namespace duct;
    ASSERT_TRUE(Sky(.25F).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.2F), white).IsOk());
    editorRequest.quality.lightmapPairs = 1;
    const auto initial = Bake(true);
    ASSERT_TRUE(initial.IsOk()) << FormatError(initial.GetError());
    const auto previous = scene.scene.ShareLightmaps();
    const auto& device = Device();
    const auto liveLightmapTextures = [&] {
        return std::ranges::count_if(
            device.CaptureResourceLeakReport().committedResources,
            [](const auto& r) { return r.debugName == "lightmap_atlas_array"; });
    };
    const auto before = liveLightmapTextures();
    ASSERT_TRUE(scene.scene.SetLightmapBakeSettings({16.F, 1024}).IsOk());
    auto request = editorRequest;
    request.mode = editor::LightingBakeMode::LightmapsOnly;
    ASSERT_TRUE(bake->Request(request).IsOk());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(3);
    while (bake->Status().phase != editor::LightingBakePhase::Uploading &&
           std::chrono::steady_clock::now() < deadline) {
        const auto tick = bake->Observe(request, false, projectAssets);
        ASSERT_TRUE(tick.IsOk()) << FormatError(tick.GetError());
        const auto frame = Draw();
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    }
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Uploading)
        << bake->Status().diagnostic;
    const auto upload = bake->Poll();
    ASSERT_TRUE(upload.IsOk()) << FormatError(upload.GetError());
    EXPECT_EQ(bake->Status().phase, editor::LightingBakePhase::Uploading);
    EXPECT_EQ(scene.scene.GetLightmaps(), previous.get());
    const auto beforeUpload = setup.context.gpuRuntime->CaptureUploadSubmissionDiagnostics();
    const auto uploadFrame = Draw();
    ASSERT_TRUE(uploadFrame.IsOk()) << FormatError(uploadFrame.GetError());
    const auto afterUpload = setup.context.gpuRuntime->CaptureUploadSubmissionDiagnostics();
    constexpr std::uint64_t bandBytes = 8ULL * 1024 * 1024;
    EXPECT_EQ(afterUpload.frameCopyBytes - beforeUpload.frameCopyBytes, bandBytes);
    EXPECT_GT(afterUpload.frameUploadSubmissionCount, beforeUpload.frameUploadSubmissionCount);
    EXPECT_EQ(afterUpload.blockingSubmissionCount, beforeUpload.blockingSubmissionCount);
    EXPECT_EQ(afterUpload.blockingWaitNanoseconds, beforeUpload.blockingWaitNanoseconds);
    EXPECT_EQ(scene.scene.GetLightmaps(), previous.get());
    EXPECT_EQ(liveLightmapTextures(), before + 1);

    // Abort only Forward's upload frame, not the separate LightingBake job. The pending
    // atlas is already queued in Residency, and the next frame must replay that band.
    const auto canceledFrame = RenderAndReadViewport(
        *setup.context.platform, Device(), setup.context.primaryPresentationTarget, *scene.runtime,
        *scene.lifecycle, camera, {}, Views(), nullptr, {}, nullptr, {},
        [&](frame_graph::Graph& graph) -> Result<void> {
            auto& builder = graph.GetBuilder();
            const auto& resources = builder.GetResourceDeclarations();
            const auto atlas = std::ranges::find_if(resources, [](const auto& resource) {
                return resource.name == "Forward upload texture" && resource.desc.width == 1024 &&
                       resource.desc.height == 1024 && resource.desc.arrayLayers >= 2;
            });
            if (atlas == resources.end())
                return Result<void>::Err(ErrorCode::InvalidState, "Missing second atlas band",
                                         ErrorSubsystem::Rendering);
            const auto handle = atlas->handle;
            DUCT_TRY(builder.BeginPass(
                "Cancel recorded atlas upload", frame_graph::PassType::Compute,
                [](frame_graph::ExecuteContext&) {
                    return Result<void>::Err(ErrorCode::OperationCancelled,
                                             "Test cut after recording the second atlas band",
                                             ErrorSubsystem::Rendering);
                },
                {.hasSideEffects = true}));
            return builder.Read(handle, rhi::ResourceState::ShaderRead,
                                frame_graph::FrameAccessStage::ComputeShader,
                                frame_graph::FrameQueueIntent::Graphics);
        });
    ASSERT_TRUE(canceledFrame.IsErr());
    EXPECT_NE(
        canceledFrame.GetError().Message().find("Test cut after recording the second atlas band"),
        std::string::npos);
    const auto afterAbort = setup.context.gpuRuntime->CaptureUploadSubmissionDiagnostics();
    EXPECT_EQ(afterAbort.frameCopyBytes, afterUpload.frameCopyBytes);
    EXPECT_EQ(afterAbort.frameUploadSubmissionCount, afterUpload.frameUploadSubmissionCount);
    EXPECT_EQ(bake->Status().phase, editor::LightingBakePhase::Uploading);
    EXPECT_EQ(scene.scene.GetLightmaps(), previous.get());

    const auto retryBand = Draw();
    ASSERT_TRUE(retryBand.IsOk()) << FormatError(retryBand.GetError());
    const auto afterRetry = setup.context.gpuRuntime->CaptureUploadSubmissionDiagnostics();
    EXPECT_EQ(afterRetry.frameCopyBytes - afterAbort.frameCopyBytes, bandBytes);
    EXPECT_EQ(afterRetry.blockingSubmissionCount, beforeUpload.blockingSubmissionCount);
    EXPECT_EQ(afterRetry.blockingWaitNanoseconds, beforeUpload.blockingWaitNanoseconds);
    EXPECT_EQ(scene.scene.GetLightmaps(), previous.get());
    bake->Cancel();
    ASSERT_TRUE(bake->Poll().IsOk());
    const auto frame = Draw(); // Release the now-unloaded candidate through Forward residency.
    ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    Device().WaitIdle();
    setup.context.gpuRuntime->CollectRetired();
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(scene.scene.GetLightmaps(), previous.get());
    EXPECT_EQ(liveLightmapTextures(), before);
}

TEST_F(ForwardRayLightmaps, CancelAndRetryAcrossHardwareBuildTraceAndReadback) {
    using namespace duct;
    if (!Device().GetFeatureProfile().supportsInlineRayQuery)
        GTEST_SKIP() << "Inline ray query unavailable";
    editorRequest.rayBakeBackend = editor::RayBakeBackendPreference::Hardware;
    editorRequest.quality.lightmapPairs = 1;
    ASSERT_TRUE(Sky(.25F).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.2F), white, {-.4F, 0, 0}).IsOk());
    ASSERT_TRUE(AddMesh(2, Quad(.3F), white, {.4F, 0, 0}).IsOk());
    const auto initial = Bake();
    ASSERT_TRUE(initial.IsOk()) << FormatError(initial.GetError());
    auto request = editorRequest;
    request.mode = editor::LightingBakeMode::LightmapsOnly;
    for (const std::string_view cut :
         {"prepare", "blas", "unsubmitted tlas", "trace", "readback"}) {
        SCOPED_TRACE(cut);
        const auto oldAtlas = scene.scene.GetLightmaps()->atlas;
        const auto started = bake->Request(request);
        ASSERT_TRUE(started.IsOk()) << FormatError(started.GetError());
        bool hit = cut == "prepare";
        unsigned submittedBlas = 0;
        for (int frame = 0; !hit && frame < 240; ++frame) {
            ASSERT_TRUE(bake->Observe(request, false, projectAssets).IsOk());
            const auto drawn = RenderAndReadViewport(
                *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
                *scene.runtime, *scene.lifecycle, camera, {}, Views(), nullptr, {}, bake.get(), {},
                [&](frame_graph::Graph& graph) -> Result<void> {
                    const auto& passes = graph.GetBuilder().GetDeclarations();
                    const auto has = [&](std::string_view name) {
                        return std::ranges::any_of(
                            passes, [&](const auto& pass) { return pass.name == name; });
                    };
                    if (has("Ray bake BLAS build")) {
                        EXPECT_FALSE(has("Ray bake TLAS build"));
                        EXPECT_FALSE(has("Lightmap ray bake"));
                        ++submittedBlas;
                    }
                    hit = (cut == "blas" && submittedBlas == 1) ||
                          (cut == "unsubmitted tlas" && has("Ray bake TLAS build")) ||
                          (cut == "trace" && has("Lightmap ray bake")) ||
                          (cut == "readback" && has("Lightmap readback receiver"));
                    if (cut != "unsubmitted tlas" || !hit)
                        return Result<void>::Ok();
                    EXPECT_EQ(submittedBlas, 2U);
                    const auto& resources = graph.GetBuilder().GetResourceDeclarations();
                    const auto tlas = std::ranges::find_if(
                        resources, [](const auto& item) { return item.name == "Ray bake TLAS"; });
                    EXPECT_NE(tlas, resources.end());
                    DUCT_TRY(graph.GetBuilder().BeginPass(
                        "Stop before TLAS submission", frame_graph::PassType::Compute,
                        [](frame_graph::ExecuteContext&) {
                            return Result<void>::Err(ErrorCode::OperationCancelled,
                                                     "Test cut after recording TLAS",
                                                     ErrorSubsystem::Rendering);
                        },
                        {.hasSideEffects = true}));
                    if (tlas == resources.end())
                        return Result<void>::Ok();
                    return graph.GetBuilder().ReadAccelerationStructure(
                        tlas->handle, frame_graph::FrameAccessStage::ComputeShader,
                        frame_graph::FrameQueueIntent::Graphics);
                });
            if (hit && cut == "unsubmitted tlas") {
                ASSERT_TRUE(drawn.IsErr());
                EXPECT_NE(drawn.GetError().Message().find("Test cut after recording TLAS"),
                          std::string::npos);
            } else {
                ASSERT_TRUE(drawn.IsOk()) << FormatError(drawn.GetError());
            }
        }
        ASSERT_TRUE(hit);
        bake->Cancel();
        for (int frame = 0; bake->HasWork() && frame < 240; ++frame) {
            ASSERT_TRUE(bake->Observe(request, false, projectAssets).IsOk());
            ASSERT_TRUE(Draw().IsOk());
        }
        ASSERT_FALSE(bake->HasWork());
        ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
        EXPECT_EQ(scene.scene.GetLightmaps()->atlas, oldAtlas);
        EXPECT_NEAR(SampleLightmap(1).x, .25F * math::kPi, .001F);
        Device().WaitIdle();
        ASSERT_TRUE(Draw().IsOk());
        auto& gpu = *setup.context.gpuRuntime;
        gpu.CollectRetired();
        const auto isBakeAllocation = [](const auto& record) {
            const std::string_view name = record.debugName;
            return name.starts_with("ray_bake_") || name.starts_with("lightmap_receiver_") ||
                   name == "lightmap_bake" || name == "lightmap_trace_batch";
        };
        const auto native = Device().CaptureResourceLeakReport();
        EXPECT_TRUE(std::ranges::none_of(native.committedResources, isBakeAllocation));
        EXPECT_TRUE(std::ranges::none_of(native.backingResources, isBakeAllocation));
        EXPECT_TRUE(std::ranges::none_of(native.committedResources, [](const auto& record) {
            return record.handleKind == "AccelerationStructure";
        }));
        const auto runtime = gpu.CaptureLeakReport();
        EXPECT_TRUE(std::ranges::none_of(runtime.poolAllocations, isBakeAllocation));
        EXPECT_TRUE(std::ranges::none_of(runtime.descriptorAllocations, isBakeAllocation));
        EXPECT_TRUE(std::ranges::none_of(runtime.uploadTickets, isBakeAllocation));
        EXPECT_TRUE(std::ranges::none_of(runtime.readbackTickets, isBakeAllocation));
        const auto restarted = bake->Request(request);
        ASSERT_TRUE(restarted.IsOk()) << FormatError(restarted.GetError());
        for (int frame = 0; bake->HasWork() && frame < 240; ++frame) {
            ASSERT_TRUE(bake->Observe(request, false, projectAssets).IsOk());
            ASSERT_TRUE(Draw().IsOk());
        }
        ASSERT_FALSE(bake->HasWork());
        EXPECT_EQ(bake->Status().phase, editor::LightingBakePhase::Complete);
        EXPECT_NE(scene.scene.GetLightmaps()->atlas, oldAtlas);
    }
}

TEST_F(ForwardRayLightmaps, MaskHolesAndDoubleSidedEmissionReachTheReceiver) {
    using namespace duct;
    ASSERT_TRUE(Sky(.25F).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.4F), white).IsOk());
    constexpr AssetId albedo{0x73c5, 2}, leaf{0x73c1, 3};
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(albedo, "/ray/mask-albedo",
                                   resource::Traits<resource::TextureResource>::GetTypeHash())
                    .IsOk());
    std::vector<std::byte> pixels{std::byte{255}, std::byte{255}, std::byte{255}, {},
                                  std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
    ASSERT_TRUE(
        scene.resources
            .RegisterLoaded("/ray/mask-albedo",
                            resource::TextureResource{2, 1, resource::TextureFormat::R8G8B8A8_SRGB,
                                                      std::move(pixels)})
            .IsOk());
    resource::MaterialTextureSlots slots;
    slots.baseColorMap.texture.assetId = albedo;
    slots.baseColorMap.sampling.texCoord = 1;
    slots.baseColorMap.sampling.sampler.minFilter = resource::TextureMinFilter::Nearest;
    slots.baseColorMap.sampling.sampler.magFilter = resource::TextureFilter::Nearest;
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(leaf, "/ray/mask-leaf",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    ASSERT_TRUE(scene.resources
                    .RegisterLoaded("/ray/mask-leaf", MaterialResource{{0, 0, 0, .5F},
                                                                       0,
                                                                       .5F,
                                                                       1,
                                                                       {2, 0, 0},
                                                                       slots,
                                                                       MaterialAlphaMode::Mask,
                                                                       .25F,
                                                                       true})
                    .IsOk());
    const auto addLeaf = [&](unsigned id, float3 position, bool mirror) {
        auto geometry = Quad(.4F);
        std::vector<StaticMeshVertex> vertices(geometry.GetVertices().begin(),
                                               geometry.GetVertices().end());
        for (auto& vertex : vertices) {
            vertex.color.w = .5F;
            vertex.texCoord0 = {};
        }
        const auto entity =
            AddMesh(id, MeshResource{std::move(vertices), {0, 1, 2, 0, 2, 3}}, leaf, position);
        ASSERT_TRUE(entity.IsOk()) << FormatError(entity.GetError());
        if (mirror) {
            ASSERT_TRUE(
                scene.scene
                    .SetTransform(entity.Unwrap(), {.position = position, .scale = {-1, 1, 1}})
                    .IsOk());
        }
    };
    ASSERT_NO_FATAL_FAILURE(addLeaf(2, {0, 0, .002F}, false));
    ASSERT_TRUE(AddMesh(3, Quad(.4F), white, {1, 0, 0}).IsOk());
    ASSERT_NO_FATAL_FAILURE(addLeaf(4, {1, 0, .002F}, true));
    const auto result = Bake();
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    ASSERT_EQ(scene.scene.GetLightmaps()->surfaces.size(), 2U);
    for (const auto id : {1U, 3U}) {
        const auto left = SampleLightmap(id, {.25F, .5F});
        const auto right = SampleLightmap(id, {.75F, .5F});
        const auto solid = id == 1 ? right : left;
        const auto hole = id == 1 ? left : right;
        EXPECT_GT(solid.x, 4.F);
        EXPECT_LT(solid.y, .2F);
        EXPECT_NEAR(hole.x, .25F * math::kPi, .1F);
        EXPECT_NEAR(hole.y, .25F * math::kPi, .1F);
        std::printf("[MASK_BAKE] receiver=%u solid=%.5f,%.5f hole=%.5f,%.5f\n", id, solid.x,
                    solid.y, hole.x, hole.y);
    }
}

TEST_F(ForwardRayLightmaps, DenoisePreservesAnEqualLuminanceColorEdgeWithinOneChart) {
    using namespace duct;
    constexpr float grayRadiance = .25F;
    constexpr float redRadiance = grayRadiance / .2126F; // Rec.709 red weight
    constexpr float expectedGray = grayRadiance * math::kPi;
    constexpr float expectedRed = redRadiance * math::kPi;
    constexpr float tolerance = .05F;
    ASSERT_TRUE(Sky(0.F).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.5F), white).IsOk());

    const auto addEmitter = [&](unsigned id, const char* path, MeshResource mesh, float3 emission) {
        const AssetId material{0x73c7, id};
        ASSERT_TRUE(
            scene.assets
                .RegisterAsset(material, path, resource::Traits<MaterialResource>::GetTypeHash())
                .IsOk());
        // Fully covered MASK lets these surfaces emit without becoming lightmap receivers.
        ASSERT_TRUE(
            scene.resources
                .RegisterLoaded(
                    path,
                    MaterialResource{
                        {0, 0, 0, 1}, 0, .5F, 1, emission, {}, MaterialAlphaMode::Mask, .5F, true})
                .IsOk());
        ASSERT_TRUE(AddMesh(id, std::move(mesh), material, {0, 0, .002F}).IsOk());
    };
    ASSERT_NO_FATAL_FAILURE(addEmitter(2, "/ray/gray-emitter", MakeQuadMesh(-3, 0, -3, 3),
                                       {grayRadiance, grayRadiance, grayRadiance}));
    ASSERT_NO_FATAL_FAILURE(
        addEmitter(3, "/ray/red-emitter", MakeQuadMesh(0, 3, -3, 3), {redRadiance, 0, 0}));

    const auto result = Bake(true);
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    ASSERT_EQ(scene.scene.GetLightmaps()->surfaces.size(), 1U);
    const auto gray = SampleLightmap(1, {.375F, .5F});
    const auto red = SampleLightmap(1, {.625F, .5F});
    std::printf("[LIGHTMAP_CHROMA_EDGE] gray=(%.6f,%.6f,%.6f) red=(%.6f,%.6f,%.6f)\n", gray.x,
                gray.y, gray.z, red.x, red.y, red.z);
    EXPECT_NEAR(gray.x, expectedGray, tolerance);
    EXPECT_NEAR(gray.y, expectedGray, tolerance);
    EXPECT_NEAR(gray.z, expectedGray, tolerance);
    EXPECT_NEAR(red.x, expectedRed, tolerance);
    EXPECT_LT(red.y, tolerance);
    EXPECT_LT(red.z, tolerance);
}

TEST_F(ForwardRayLightmaps, PublishedBistroFoliageCastsCutoutShadow) {
    using namespace duct;
    const auto manifestRoot =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_RAY_BISTRO_MASK_SOURCE");
    ASSERT_TRUE(manifestRoot.IsOk());
    if (!manifestRoot.Unwrap())
        GTEST_SKIP() << "Set DUCT_RAY_BISTRO_MASK_SOURCE to the copied Bistro manifest directory";
    ASSERT_TRUE(scene.vfs.Mount({.virtualRoot = "/foliage", .physicalRoot = *manifestRoot.Unwrap()})
                    .IsOk());
    const auto manifest = asset_manifest_io::LoadAndMountManifest(
        scene.vfs, scene.assets, "/foliage/BistroExterior_Part1.ductmanifest");
    ASSERT_TRUE(manifest.IsOk()) << FormatError(manifest.GetError());
    const auto loaded = resource::LoadMeshArtifact(manifest.Unwrap().rootMeshAssetId, scene.assets,
                                                   scene.resources);
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    const auto& sourceMesh = scene.resources.Get(loaded.Unwrap()).Unwrap().get();
    constexpr std::size_t foliageSubmesh = 1;
    ASSERT_GT(sourceMesh.GetSubMeshes().size(), foliageSubmesh);
    const auto part = sourceMesh.GetSubMeshes()[foliageSubmesh];
    const auto material = std::ranges::find_if(manifest.Unwrap().assets, [&](const auto& asset) {
        return asset.kind == resource::asset_kind_ids::kMaterial && asset.slot == part.materialSlot;
    });
    ASSERT_NE(material, manifest.Unwrap().assets.end());
    const auto materialHandle = resource::LoadResourceNow<MaterialResource>(
        scene.resources, scene.assets,
        resource::LoadRequest::For<MaterialResource>(material->assetId));
    ASSERT_TRUE(materialHandle.IsOk()) << FormatError(materialHandle.GetError());
    ASSERT_EQ(scene.resources.Get(materialHandle.Unwrap()).Unwrap().get().GetAlphaMode(),
              MaterialAlphaMode::Mask);
    const auto indices = sourceMesh.GetIndices().subspan(part.indexOffset, part.indexCount);
    std::vector<std::uint32_t> remap(sourceMesh.GetVertices().size(), UINT32_MAX), localIndices;
    std::vector<StaticMeshVertex> vertices;
    localIndices.reserve(indices.size());
    for (const auto index : indices) {
        if (remap[index] == UINT32_MAX) {
            remap[index] = static_cast<std::uint32_t>(vertices.size());
            // Translate the published tree over the reference plane and rotate Y up to +Z.
            auto vertex = sourceMesh.GetVertices()[index];
            vertex.position = {vertex.position.x + 9.1F, -vertex.position.z - 20.F,
                               vertex.position.y - 1.9F};
            vertex.normal = {vertex.normal.x, -vertex.normal.z, vertex.normal.y};
            vertex.tangent = {vertex.tangent.x, -vertex.tangent.z, vertex.tangent.y,
                              vertex.tangent.w};
            vertices.push_back(vertex);
        }
        localIndices.push_back(remap[index]);
    }
    ASSERT_TRUE(Sky(.04F).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(2.15F), white).IsOk());
    const auto foliage =
        AddMesh(2, MeshResource{std::move(vertices), std::move(localIndices)}, material->assetId);
    ASSERT_TRUE(foliage.IsOk()) << FormatError(foliage.GetError());
    const auto variant =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_RAY_BISTRO_MASK_DISABLED");
    ASSERT_TRUE(variant.IsOk());
    if (variant.Unwrap())
        scene.world.TryGetComponent<scene::MeshRenderer>(foliage.Unwrap())->visible = false;
    const auto sun = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(sun, {.position = {0, 0, 12}}).IsOk());
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::PointLight>(
                        sun, scene::PointLight{.intensity = 800, .range = 30, .baked = true})
                    .IsOk());
    camera.cameraPosition = {0, 0, 9};
    camera.viewMatrix = float4x4::TryLookAt({0, 0, 9}, {0, 0, 0}, {0, 1, 0}).Unwrap();
    camera.projectionMatrix = float4x4::Ortho(-2.2F, 2.2F, -2.2F, 2.2F, .05F, 20.F);
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    editorRequest.quality.lightmapPairs = 8;
    const auto result = Bake();
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto& set = *scene.scene.GetLightmaps();
    ASSERT_EQ(set.surfaces.size(), 1U);
    const auto& atlas = scene.resources.Get(set.atlas).Unwrap().get().GetDesc();
    const auto output =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_RAY_SCALE_EVIDENCE");
    ASSERT_TRUE(output.IsOk());
    if (output.Unwrap()) {
        const std::filesystem::path folder{*output.Unwrap()};
        const auto dumped = resource::WriteLightmapFile(folder / "atlas.ductlightmap", atlas,
                                                        std::atomic_bool{false});
        ASSERT_TRUE(dumped.IsOk()) << FormatError(dumped.GetError());
        // Show the baked ground rather than occluding the shadow with the live tree.
        scene.world.TryGetComponent<scene::MeshRenderer>(foliage.Unwrap())->visible = false;
        const auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        ASSERT_TRUE(io::WriteBinaryFileAtomic(folder / "view.rgba8", image.Unwrap().pixels).IsOk());
        std::printf("[MASK_BISTRO] faces=%zu atlas=%ux%u view=%ux%u\n", indices.size() / 3,
                    atlas.pageWidth, atlas.pageHeight, image.Unwrap().width, image.Unwrap().height);
    }
}

TEST_F(ForwardRayLightmaps, ClosedMillimetreWallAndPerpendicularWallBlockBakedEmitters) {
    using namespace duct;
    // Bring the rectangle estimator close to its area integral before checking the peak.
    editorRequest.quality.lightmapPairs = 256;
    ASSERT_TRUE(Sky(0).IsOk());
    constexpr AssetId normals{0x73c6, 1}, bumped{0x73c6, 2};
    const std::array texels{math::FloatToHalfBits(.5F),  math::FloatToHalfBits(.5F),
                            math::FloatToHalfBits(1),    math::FloatToHalfBits(1),
                            math::FloatToHalfBits(.01F), math::FloatToHalfBits(.5F),
                            math::FloatToHalfBits(.6F),  math::FloatToHalfBits(1)};
    const auto bytes = std::as_bytes(std::span{texels});
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(normals, "/ray/normal",
                                   resource::Traits<resource::TextureResource>::GetTypeHash())
                    .IsOk());
    ASSERT_TRUE(
        scene.resources
            .RegisterLoaded("/ray/normal",
                            resource::TextureResource{2,
                                                      1,
                                                      resource::TextureFormat::R16G16B16A16_SFloat,
                                                      {bytes.begin(), bytes.end()}})
            .IsOk());
    resource::MaterialTextureSlots slots;
    slots.normalMap.texture.assetId = normals;
    ASSERT_TRUE(
        scene.assets
            .RegisterAsset(bumped, "/ray/bumped", resource::Traits<MaterialResource>::GetTypeHash())
            .IsOk());
    ASSERT_TRUE(
        scene.resources
            .RegisterLoaded("/ray/bumped", MaterialResource{{1, 1, 1, 1}, 0, 1, 1, {}, slots})
            .IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.1F), bumped, {-.4F, 0, .45F}).IsOk());
    ASSERT_TRUE(AddMesh(2, Quad(.1F), white, {-.4F, 0, -.35F}).IsOk());
    ASSERT_TRUE(AddMesh(3, Quad(.1F), white, {.55F, 0, .45F}).IsOk());
    ASSERT_TRUE(AddMesh(4, Box({-.95F, -.7F, -.0005F}, {.95F, .7F, .0005F}), black).IsOk());
    ASSERT_TRUE(AddMesh(5, Box({.2495F, -.7F, .01F}, {.2505F, .7F, .99F}), black).IsOk());
    // Local lights are sorted by persistent scene ID before deterministic light sampling.
    const auto point = scene.scene.CreateEntityWithId({0x73c5, 1}).Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(point, {.position = {-.34F, 0, .85F}}).IsOk());
    ASSERT_TRUE(
        scene.world
            .AddComponent<scene::PointLight>(
                point,
                scene::PointLight{.color = {1, 0, 0}, .intensity = .2F, .range = 2, .baked = true})
            .IsOk());
    const auto rectangle = scene.scene.CreateEntityWithId({0x73c5, 2}).Unwrap();
    ASSERT_TRUE(scene.scene
                    .SetTransform(rectangle, {.position = {-.43F, 0, .85F},
                                              .rotation = math::Quat{1, 0, 0, 0}})
                    .IsOk());
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::RectangleLight>(rectangle,
                                                         scene::RectangleLight{.color = {0, 1, 0},
                                                                               .luminance = 6,
                                                                               .width = .1F,
                                                                               .height = .1F,
                                                                               .range = 2,
                                                                               .baked = true})
                    .IsOk());
    const auto run = Bake();
    ASSERT_TRUE(run.IsOk()) << FormatError(run.GetError());
    const auto lit = SampleLightmap(1);
    const auto thin = SampleLightmap(2);
    const auto perpendicular = SampleLightmap(3);
    const auto directional = SampleLightmap(1, {.5F, .5F}, true);
    std::printf("[LIGHTMAP_WALL] lit=(%.8f,%.8f), thin=(%.8f,%.8f), corner=(%.8f,%.8f), L1z=%.8f\n",
                lit.x, lit.y, thin.x, thin.y, perpendicular.x, perpendicular.y, directional.z);
    EXPECT_GT(lit.x, .5F);
    EXPECT_GT(lit.y, .05F);
    // Unobstructed receiver center: inverse-square point integral and a midpoint
    // area integral over the 0.1 m square, including the authored range windows.
    constexpr float pointReference = 1.20492728F;
    constexpr float rectangleReference = .36225760F;
    EXPECT_NEAR(lit.x, pointReference, .015F * pointReference);
    EXPECT_NEAR(lit.y, rectangleReference, .015F * rectangleReference);
    constexpr bool d3d12 = kBackend == rhi::Backend::D3D12;
    constexpr float expectedRed = d3d12 ? 1.2138671875F : 1.21484375F;
    constexpr float expectedGreen = .35791015625F;
    const auto halfUlps = [](float measured, float expected) {
        return std::abs(int(math::FloatToHalfBits(measured)) -
                        int(math::FloatToHalfBits(expected)));
    };
    EXPECT_LE(halfUlps(lit.x, expectedRed), 2);
    EXPECT_LE(halfUlps(lit.y, expectedGreen), 2);
    EXPECT_GT(directional.z, .1F);
    for (const auto blocked : {thin, perpendicular}) {
        EXPECT_FLOAT_EQ(blocked.x, 0);
        EXPECT_FLOAT_EQ(blocked.y, 0);
        EXPECT_FLOAT_EQ(blocked.w, 1);
    }
    const auto rendered = Draw();
    ASSERT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
    const auto flat = ReadPixel(rendered.Unwrap(), 35, 64);
    const auto tilted = ReadPixel(rendered.Unwrap(), 41, 64);
    std::printf("[LIGHTMAP_NORMALS] flatR=%u tiltedR=%u\n", unsigned(flat.r), unsigned(tilted.r));
    EXPECT_GT(flat.r, tilted.r + 20);
    EXPECT_EQ(flat.r, 123U);
    EXPECT_EQ(tilted.r, 39U);
}

TEST_F(ForwardRayLightmaps, AdjacentUvChartsDoNotMixRedAndGreen) {
    using namespace duct;
    ASSERT_TRUE(Sky(0).IsOk());
    auto quad = Quad(.23F);
    std::vector<StaticMeshVertex> vertices;
    for (int side = 0; side < 2; ++side)
        for (auto v : quad.GetVertices()) {
            v.position.x += side == 0 ? -.48F : .48F;
            v.texCoord1.x = v.texCoord1.x * .39F + (side == 0 ? .05F : .56F);
            vertices.push_back(v);
        }
    ASSERT_TRUE(
        AddMesh(1, MeshResource{std::move(vertices), {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7}}, white)
            .IsOk());
    for (int side = 0; side < 2; ++side) {
        const auto lamp = scene.scene.CreateEntity().Unwrap();
        ASSERT_TRUE(scene.scene.SetTransform(lamp, {.position = {side == 0 ? -.48F : .48F, 0, .3F}})
                        .IsOk());
        ASSERT_TRUE(
            scene.world
                .AddComponent<scene::PointLight>(
                    lamp, scene::PointLight{.color = side == 0 ? float3{1, 0, 0} : float3{0, 1, 0},
                                            .intensity = .6F,
                                            .range = .65F,
                                            .baked = true})
                .IsOk());
    }
    const auto run = Bake();
    ASSERT_TRUE(run.IsOk()) << FormatError(run.GetError());
    const auto left = SampleLightmap(1, {.436F, .5F});
    const auto right = SampleLightmap(1, {.564F, .5F});
    EXPECT_GT(left.x, 0.3F);
    EXPECT_FLOAT_EQ(left.y, 0);
    EXPECT_GT(right.y, 0.3F);
    EXPECT_FLOAT_EQ(right.x, 0);
    const auto after = Draw();
    ASSERT_TRUE(after.IsOk()) << FormatError(after.GetError());
    const auto l = ReadPixel(after.Unwrap(), 47, 64), r = ReadPixel(after.Unwrap(), 80, 64);
    std::printf("[LIGHTMAP_CHARTS] atlas crossed=(%.8f,%.8f), rendered crossed=(%u,%u)\n", left.y,
                right.x, unsigned(l.g), unsigned(r.r));
    EXPECT_GT(l.r, 20);
    EXPECT_GT(r.g, 20);
    EXPECT_EQ(l.g, 0);
    EXPECT_EQ(r.r, 0);
}

TEST_F(ForwardRayLightmaps, EqualChartsStayLitBesideAnUnownedGutter) {
    using namespace duct;
    constexpr float level = .25F;
    ASSERT_TRUE(Sky(level).IsOk());

    const auto quad = Quad(.25F);
    std::vector<StaticMeshVertex> vertices;
    for (int side = 0; side < 2; ++side) {
        for (auto v : quad.GetVertices()) {
            // With 16 texels/metre, each 0.5 m quad spans eight atlas texels.
            // UV x spans [8.5, 16.5] or [17.5, 25.5] on the 32-texel lattice;
            // column 17 has no receiver and is equidistant from both charts.
            v.texCoord1 = (v.texCoord1 * 8.F + float2{side == 0 ? 8.5F : 17.5F, 8.5F}) / 32.F;
            // On the 128px orthographic view, x=47 and x=80 land 1/128
            // of an atlas texel inside the facing edges (coverage is 65/128).
            v.position.x += side == 0 ? -.50732421875F : .50732421875F;
            v.position.y -= .00732421875F;
            vertices.push_back(v);
        }
    }
    ASSERT_TRUE(
        AddMesh(1, MeshResource{std::move(vertices), {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7}}, white)
            .IsOk());

    const auto run = Bake(true);
    ASSERT_TRUE(run.IsOk()) << FormatError(run.GetError());
    constexpr float middleY = 12.F / 32.F;
    for (const float x : {16.F, 18.F}) {
        const auto lit = SampleLightmap(1, {x / 32.F, middleY});
        EXPECT_FLOAT_EQ(lit.w, 1.F);
        EXPECT_NEAR(lit.x, level * math::kPi, .001F);
    }
    const auto gutter = SampleLightmap(1, {17.F / 32.F, middleY});
    EXPECT_EQ(gutter, (float4{0, 0, 0, 0}));
    EXPECT_EQ(SampleLightmap(1, {17.F / 32.F, middleY}, true), (float4{0, 0, 0, 0}));

    const auto rendered = Draw();
    ASSERT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
    const auto& image = rendered.Unwrap();
    for (const auto [insideX, edgeX] : {std::pair{32U, 47U}, std::pair{95U, 80U}}) {
        const auto center = ReadPixel(image, insideX, 64);
        ASSERT_GT(center.r, 40);
        for (const auto y : {64U, 48U}) { // Facing edge and upper corner.
            SCOPED_TRACE(::testing::Message() << "pixel (" << edgeX << ", " << y << ')');
            const auto edge = ReadPixel(image, edgeX, y);
            EXPECT_NEAR(edge.r, center.r, 1);
            EXPECT_NEAR(edge.g, center.g, 1);
            EXPECT_NEAR(edge.b, center.b, 1);
        }
    }
}

TEST_F(ForwardRayLightmaps, LampEditKeepsStaleAtlasAndCancelDrainsSubmittedWork) {
    using namespace duct;
    ASSERT_TRUE(Sky(0).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.2F), white, {-.35F, 0, 0}).IsOk());
    ASSERT_TRUE(AddMesh(2, Quad(.2F), white, {.35F, 0, 0}, false).IsOk());
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(lamp, {.position = {0, 0, .6F}}).IsOk());
    auto& light =
        scene.world
            .AddComponent<scene::PointLight>(
                lamp,
                scene::PointLight{.color = {1, 0, 0}, .intensity = .4F, .range = 2, .baked = true})
            .Unwrap()
            .get();
    const auto run = Bake();
    ASSERT_TRUE(run.IsOk()) << FormatError(run.GetError());
    const auto frame = Draw();
    ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    const auto staticColor = ReadPixel(frame.Unwrap(), 42, 64);
    const auto dynamicColor = ReadPixel(frame.Unwrap(), 86, 64);
    EXPECT_GT(staticColor.r, 15);
    EXPECT_GT(dynamicColor.r, 15);
    EXPECT_NEAR(staticColor.r, dynamicColor.r, 8);

    const auto* retained = scene.scene.GetLightmaps();
    ASSERT_NE(retained, nullptr);
    light.baked = false;
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_EQ(scene.scene.GetLightmaps(), retained);
    EXPECT_TRUE(bake->LightmapsNeedRebake());
    const auto realtime = Draw();
    ASSERT_TRUE(realtime.IsOk()) << FormatError(realtime.GetError());
    EXPECT_EQ(ReadPixel(realtime.Unwrap(), 86, 64).r, dynamicColor.r);
    EXPECT_GT(ReadPixel(realtime.Unwrap(), 42, 64).r, 15);
    const auto fresh = Bake();
    ASSERT_TRUE(fresh.IsOk()) << FormatError(fresh.GetError());
    retained = scene.scene.GetLightmaps();
    ASSERT_NE(retained, nullptr);
    light.intensity *= 2;
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_EQ(scene.scene.GetLightmaps(), retained);
    ASSERT_TRUE(Draw().IsOk());
    auto& gpu = *setup.context.gpuRuntime;
    gpu.CollectRetired();
    const auto ledger = gpu.CaptureLedgerSnapshot();
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (bake->Status().phase != editor::LightingBakePhase::Filtering && bake->HasWork() &&
           std::chrono::steady_clock::now() < deadline) {
        ASSERT_TRUE(Draw().IsOk());
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    }
    ASSERT_EQ(bake->Status().stage, editor::LightingBakeStage::Lightmaps);
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Filtering);
    ASSERT_TRUE(Draw().IsOk()); // One submitted trace batch, no published receiver.
    bake->Cancel();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Cancelled);
    EXPECT_EQ(scene.scene.GetLightmaps(), retained);
    EXPECT_FALSE(bake->HasWork());
    ASSERT_TRUE(bake->Shutdown().IsOk());
    gpu.CollectRetired();
    const auto after = gpu.CaptureLedgerSnapshot();
    EXPECT_LE(after.committedRhiResourceMirrorCount, ledger.committedRhiResourceMirrorCount);
    EXPECT_LE(after.descriptorLiveCount, ledger.descriptorLiveCount);
    EXPECT_EQ(after.readbackQueueInFlightBytes, 0U);
}

} // namespace duct::tests::rendering::forward_fixture
